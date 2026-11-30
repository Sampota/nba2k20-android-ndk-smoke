#include "pot_mod_shotmeter_loader.h"
#include "shotmeter_plugin_api_v1.h"

#include <android/log.h>
#include <dlfcn.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <atomic>
#include <pthread.h>
#include <time.h>

#define POT_LOG_TAG "PotModMainHost"
#define POT_LOGI(...) __android_log_print(ANDROID_LOG_INFO, POT_LOG_TAG, __VA_ARGS__)
#define POT_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, POT_LOG_TAG, __VA_ARGS__)

// These offsets are relative to the clean ARM64 libnba_clean_opt.so build.
static constexpr uintptr_t kSlideOptionsDescriptorOffset = 0x2AB3288ULL;
static constexpr uintptr_t kOneRowMenuTemplateOffset = 0x295CE18ULL;
static constexpr uintptr_t kGameplayToggleRowTemplateOffset = 0x273A9E0ULL;
static constexpr uintptr_t kToggleInterfaceConstructorOffset = 0x0F3F904ULL;
// Returns the game's localized OFF/ON value string for a boolean setting.
static constexpr uintptr_t kToggleValueStringFunctionOffset = 0x0DFCEA0ULL;
static constexpr uintptr_t kVcTextDrawPltOffset = 0x00BC9040ULL;

static constexpr size_t kMenuDescriptorBytes = 0xE0U;
static constexpr size_t kOptionRowBytes = 0x38U;
static constexpr size_t kSlideOptionRowStride = 0xEA8U;
static constexpr uint32_t kPotModPageNameCrc = 0x53048095U;  // CRC32("POT MOD")
static constexpr uint32_t kShotmeterRowNameCrc = 0x1D85C637U; // CRC32("SHOTMETER")

// Native dynamic-localization entries let the stock menu draw our two labels
// through its normal CRC lookup without editing the game's language tables.
static constexpr uintptr_t kDynamicLocalizeConstructorOffset = 0x11001E8ULL;
static constexpr uintptr_t kDynamicLocalizeRegisterOffset = 0x1100220ULL;
static constexpr uintptr_t kDynamicLocalizeAddOffset = 0x110029CULL;
static constexpr size_t kDynamicLocalizeObjectBytes = 0x100U;

using NativeToggleCtorFn = void (*)(void *, bool (*)(void), bool (*)(void),
                                    void (*)(void *, int32_t), bool (*)(void));
using NativeValueStringFn = uint32_t (*)(int32_t);
using NativeTextDrawFn = void (*)(void *, uint32_t, void *);
using DynamicLocalizeCtorFn = void (*)(void *);
using DynamicLocalizeRegisterFn = void (*)(void *);
using DynamicLocalizeAddFn = bool (*)(void *, uint32_t, const wchar_t *);

static uintptr_t g_game_base = 0;
static void *g_original_game_handle = nullptr;
static std::atomic<uint32_t> g_menu_install_state{0};
alignas(16) static uint8_t g_pot_mod_localize_object[kDynamicLocalizeObjectBytes]{};
alignas(16) static uint8_t g_shotmeter_localize_object[kDynamicLocalizeObjectBytes]{};
static const wchar_t g_pot_mod_localize_text[] = L"POT MOD";
static const wchar_t g_shotmeter_localize_text[] = L"SHOTMETER";
static std::atomic<uint32_t> g_localization_install_state{0};

static bool install_native_dynamic_localization(void) {
    uint32_t expected = 0;
    if (!g_localization_install_state.compare_exchange_strong(
            expected, 1U, std::memory_order_acq_rel))
        return expected == 2U;

    if (!g_game_base) {
        g_localization_install_state.store(3U, std::memory_order_release);
        return false;
    }

    const auto construct = reinterpret_cast<DynamicLocalizeCtorFn>(
        g_game_base + kDynamicLocalizeConstructorOffset);
    const auto register_object = reinterpret_cast<DynamicLocalizeRegisterFn>(
        g_game_base + kDynamicLocalizeRegisterOffset);
    const auto add_text = reinterpret_cast<DynamicLocalizeAddFn>(
        g_game_base + kDynamicLocalizeAddOffset);

    construct(g_pot_mod_localize_object);
    register_object(g_pot_mod_localize_object);
    if (!add_text(g_pot_mod_localize_object, kPotModPageNameCrc,
                  g_pot_mod_localize_text)) {
        g_localization_install_state.store(3U, std::memory_order_release);
        return false;
    }

    construct(g_shotmeter_localize_object);
    register_object(g_shotmeter_localize_object);
    if (!add_text(g_shotmeter_localize_object, kShotmeterRowNameCrc,
                  g_shotmeter_localize_text)) {
        g_localization_install_state.store(3U, std::memory_order_release);
        return false;
    }

    g_localization_install_state.store(2U, std::memory_order_release);
    POT_LOGI("Registered native POT MOD and SHOTMETER localization strings");
    return true;
}

static void *pot_mod_localization_worker(void *) {
    // VCLOCALIZE's dynamic-list sentinel is initialized by the game's module
    // startup, not by the ELF constructor. Wait for the stock VCUI dynamic
    // entry to be linked before adding our own entries, avoiding an early
    // write through an uninitialized list tail or racing VCUI::Init.
    // VCLocalize() returns ELF VA 0x32CF2D8; its list sentinel is +0x20.
    // VCUI::Init() registers the stock VCUILOCALIZE_DYNAMIC at ELF VA 0x35FF700
    // (verified from 0x10F1960: ADRP 0x35FF000; ADD #0x700).
    static constexpr uintptr_t kMappedImageEndOffset = 0x0447DE90ULL;
    const uintptr_t list_sentinel = g_game_base + 0x32CF2F8ULL;
    const uintptr_t vcui_localize_node = g_game_base + 0x35FF700ULL;
    const uintptr_t mapped_end = g_game_base + kMappedImageEndOffset;
    if (list_sentinel + 2U * sizeof(uintptr_t) > mapped_end ||
        vcui_localize_node + 2U * sizeof(uintptr_t) > mapped_end) {
        POT_LOGE("Localization node is outside the main ELF mapping; worker disabled");
        g_localization_install_state.store(3U, std::memory_order_release);
        return nullptr;
    }
    const struct timespec pause{0, 100000000};  // 100 ms
    for (uint32_t attempt = 0; attempt < 1200U; ++attempt) {
        const uintptr_t head_next = __atomic_load_n(
            reinterpret_cast<const uintptr_t *>(list_sentinel), __ATOMIC_ACQUIRE);
        const uintptr_t head_prev = __atomic_load_n(
            reinterpret_cast<const uintptr_t *>(list_sentinel + sizeof(uintptr_t)),
            __ATOMIC_ACQUIRE);
        const uintptr_t vcui_prev = __atomic_load_n(
            reinterpret_cast<const uintptr_t *>(vcui_localize_node), __ATOMIC_ACQUIRE);
        const uintptr_t vcui_next = __atomic_load_n(
            reinterpret_cast<const uintptr_t *>(vcui_localize_node + sizeof(uintptr_t)),
            __ATOMIC_ACQUIRE);
        if (head_next != 0U && head_prev != 0U &&
            vcui_prev != 0U && vcui_next != 0U &&
            vcui_prev != vcui_localize_node && vcui_next != vcui_localize_node) {
            (void)install_native_dynamic_localization();
            return nullptr;
        }
        nanosleep(&pause, nullptr);
    }
    POT_LOGE("Timed out waiting for the game's native localization registry");
    return nullptr;
}

static void start_native_dynamic_localization_worker(void) {
    pthread_t worker{};
    const int status = pthread_create(
        &worker, nullptr, &pot_mod_localization_worker, nullptr);
    if (status == 0) {
        (void)pthread_detach(worker);
    } else {
        POT_LOGE("Cannot start localization worker: pthread_create=%d", status);
    }
}

static bool pot_mod_toggle_get_enabled(void) {
    uint32_t enabled = 0;
    return PotMod_Shotmeter_GetEnabled(&enabled) == SHOTMETER_PLUGIN_OK &&
           enabled != 0U;
}

static bool pot_mod_toggle_increment(void) {
    if (pot_mod_toggle_get_enabled()) return true;
    const int32_t status = PotMod_Shotmeter_SetEnabled(1U);
    POT_LOGI("SHOTMETER ON request status=%d", status);
    return status == SHOTMETER_PLUGIN_OK;
}

static bool pot_mod_toggle_decrement(void) {
    if (!pot_mod_toggle_get_enabled()) return true;
    const int32_t status = PotMod_Shotmeter_SetEnabled(0U);
    POT_LOGI("SHOTMETER OFF request status=%d", status);
    return status == SHOTMETER_PLUGIN_OK;
}

static void pot_mod_toggle_draw_value(void *game_text, int32_t option_index) {
    (void)option_index;
    if (!game_text || g_game_base == 0) return;

    uint32_t enabled = 0;
    (void)PotMod_Shotmeter_GetEnabled(&enabled);
    const auto get_value_string = reinterpret_cast<NativeValueStringFn>(
        g_game_base + kToggleValueStringFunctionOffset);
    const auto draw_text = reinterpret_cast<NativeTextDrawFn>(
        g_game_base + kVcTextDrawPltOffset);
    const uint32_t string_crc = get_value_string(enabled ? 1 : 0);
    uint64_t empty_args = 0;
    draw_text(game_text, string_crc, &empty_args);
}

static bool install_native_pot_mod_menu(void) {
    uint32_t expected = 0;
    if (!g_menu_install_state.compare_exchange_strong(
            expected, 1U, std::memory_order_acq_rel))
        return expected == 2U;

    if (!g_game_base) {
        g_menu_install_state.store(3U, std::memory_order_release);
        return false;
    }

    auto *options_descriptor = reinterpret_cast<uint8_t *>(
        g_game_base + kSlideOptionsDescriptorOffset);
    auto *page_template = reinterpret_cast<const uint8_t *>(
        g_game_base + kOneRowMenuTemplateOffset);
    auto *row_template = reinterpret_cast<const uint8_t *>(
        g_game_base + kGameplayToggleRowTemplateOffset);

    uintptr_t old_rows_address = 0;
    uint32_t old_count = 0;
    memcpy(&old_rows_address, options_descriptor + 0x58,
           sizeof(old_rows_address));
    memcpy(&old_count, options_descriptor + 0xB0, sizeof(old_count));
    if (!old_rows_address || old_count != 8U) {
        POT_LOGE("OPTIONS descriptor layout mismatch: rows=%p count=%u",
                 reinterpret_cast<void *>(old_rows_address), old_count);
        g_menu_install_state.store(3U, std::memory_order_release);
        return false;
    }

    auto *new_options_rows = static_cast<uint8_t *>(
        calloc(9U, kSlideOptionRowStride));
    auto *new_page_descriptor = static_cast<uint8_t *>(
        calloc(1U, kMenuDescriptorBytes));
    auto *new_page_rows = static_cast<uint8_t *>(
        calloc(1U, kOptionRowBytes));
    auto *new_toggle_interface = static_cast<uint8_t *>(calloc(1U, 0x48U));
    if (!new_options_rows || !new_page_descriptor ||
        !new_page_rows || !new_toggle_interface) {
        free(new_options_rows);
        free(new_page_descriptor);
        free(new_page_rows);
        free(new_toggle_interface);
        g_menu_install_state.store(3U, std::memory_order_release);
        return false;
    }

    memcpy(new_options_rows, reinterpret_cast<const void *>(old_rows_address),
           8U * kSlideOptionRowStride);
    memcpy(new_page_descriptor, page_template, kMenuDescriptorBytes);
    memcpy(new_page_rows, row_template, kOptionRowBytes);

    const auto toggle_ctor = reinterpret_cast<NativeToggleCtorFn>(
        g_game_base + kToggleInterfaceConstructorOffset);
    toggle_ctor(new_toggle_interface,
                &pot_mod_toggle_increment,
                &pot_mod_toggle_decrement,
                &pot_mod_toggle_draw_value,
                &pot_mod_toggle_get_enabled);

    const uint32_t row_type = 1U;
    const uint32_t zero_crc = 0U;
    memcpy(new_page_rows + 0x00, &row_type, sizeof(row_type));
    memcpy(new_page_rows + 0x04, &kShotmeterRowNameCrc,
           sizeof(kShotmeterRowNameCrc));
    memcpy(new_page_rows + 0x08, &zero_crc, sizeof(zero_crc));
    memcpy(new_page_rows + 0x10, &new_toggle_interface,
           sizeof(new_toggle_interface));

    memcpy(new_page_descriptor + 0x60, &new_page_rows,
           sizeof(new_page_rows));
    const uint32_t one_row = 1U;
    memcpy(new_page_descriptor + 0xB4, &one_row, sizeof(one_row));
    memcpy(new_page_descriptor + 0x0C, &kPotModPageNameCrc,
           sizeof(kPotModPageNameCrc));

    uint8_t *pot_row = new_options_rows + 8U * kSlideOptionRowStride;
    memcpy(pot_row, new_options_rows + 7U * kSlideOptionRowStride,
           kSlideOptionRowStride);
    memcpy(pot_row + 0x08, &kPotModPageNameCrc, sizeof(kPotModPageNameCrc));
    memcpy(pot_row + 0x10, &kPotModPageNameCrc, sizeof(kPotModPageNameCrc));
    memcpy(pot_row + 0x28, &new_page_descriptor,
           sizeof(new_page_descriptor));

    // Publish the row pointer first and raise the record count last.
    memcpy(options_descriptor + 0x58, &new_options_rows,
           sizeof(new_options_rows));
    const uint32_t nine_rows = 9U;
    __atomic_store_n(reinterpret_cast<uint32_t *>(options_descriptor + 0xB0),
                     nine_rows, __ATOMIC_RELEASE);

    g_menu_install_state.store(2U, std::memory_order_release);
    POT_LOGI("Native POT MOD host installed; OPTIONS rows 8->9");
    return true;
}

__attribute__((constructor))
static void pot_mod_main_library_constructor(void) {
    // This host is injected into the original full-size game library.
    // Resolve the already-loaded main ELF by SONAME, with its APK filename as
    // fallback, then derive the ASLR base from the native menu descriptor.
    g_original_game_handle = dlopen("libnba_clean_opt.so", RTLD_NOW | RTLD_NOLOAD);
    if (!g_original_game_handle)
        g_original_game_handle = dlopen("libnba2k20_clean_opt.so", RTLD_NOW | RTLD_NOLOAD);
    if (!g_original_game_handle) {
        POT_LOGE("Original main game library is not loaded");
        return;
    }

    dlerror();
    void *menu_descriptor = dlsym(g_original_game_handle, "SlideOnNav_OptionsMenu");
    const char *symbol_error = dlerror();
    if (symbol_error || !menu_descriptor) {
        POT_LOGE("Cannot resolve SlideOnNav_OptionsMenu from main game: %s",
                 symbol_error ? symbol_error : "null symbol");
        return;
    }

    Dl_info info{};
    if (dladdr(menu_descriptor, &info) == 0 || !info.dli_fbase) {
        POT_LOGE("Cannot resolve original game ELF base from menu descriptor");
        return;
    }

    g_game_base = reinterpret_cast<uintptr_t>(info.dli_fbase);
    POT_LOGI("Resolved original game core at base=%p",
             reinterpret_cast<void *>(g_game_base));
    start_native_dynamic_localization_worker();
    (void)PotMod_Shotmeter_Initialize();  // Retryable; plugin bootstrap may still be running.
    (void)install_native_pot_mod_menu();
}
