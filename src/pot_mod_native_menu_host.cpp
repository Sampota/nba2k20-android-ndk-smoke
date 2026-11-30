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
static constexpr uintptr_t kSlideOnNavOptionsMenuDescriptorOffset = 0x2AB3288ULL;
static constexpr uintptr_t kOneRowMenuTemplateOffset = 0x295CE18ULL;
static constexpr uintptr_t kGameplayToggleRowTemplateOffset = 0x273A9E0ULL;
static constexpr uintptr_t kToggleInterfaceConstructorOffset = 0x0F3F904ULL;
static constexpr uintptr_t kProcessPushToOffset = 0x0F47384ULL;
// Returns the game's localized OFF/ON value string for a boolean setting.
static constexpr uintptr_t kToggleValueStringFunctionOffset = 0x0DFCEA0ULL;
static constexpr uintptr_t kVcTextDrawPltOffset = 0x00BC9040ULL;

static constexpr size_t kMenuDescriptorBytes = 0xE0U;
static constexpr size_t kOptionRowBytes = 0x38U;
// SlideOnNav_OptionsMenu is the visible OPTIONS list. Its first five rows
// match the five visible entries; VIDEO SETTINGS is row 4.
static constexpr size_t kOptionsMenuRowStride = 0xEA8U;
static constexpr uint32_t kOptionsMenuExpectedRowCount = 8U;
static constexpr size_t kVideoSettingsRowIndex = 4U;
static constexpr size_t kActionRowTemplateIndex = 5U;
static constexpr uint32_t kVideoSettingsRowType = 3U;
static constexpr uint32_t kVideoSettingsRowNameCrc = 0x8E0F42B3U;
static constexpr uintptr_t kVideoSettingsRowGateOffset = 0x19A0FCCULL;
static constexpr uintptr_t kVideoSettingsActionOffset = 0x19A108CULL;
static constexpr uintptr_t kVideoSettingsPreFunctionOffset = 0x19A0F6CULL;
static constexpr uint32_t kPotModActionRowType = 5U;
static constexpr size_t kOptionsActivateCallbackOffset = 0xE58U;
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
using ProcessPushToFn = void (*)(void *, const void *);
using NativeOptionsItemActivateFn = bool (*)(void *, void *);

static uintptr_t g_game_base = 0;
static uint8_t *g_options_menu_descriptor = nullptr;
static uint8_t *g_options_menu_rows_copy = nullptr;
static std::atomic<uint32_t> g_menu_install_state{0};
static uint8_t *g_pot_mod_page_descriptor = nullptr;
static uint8_t *g_pot_mod_page_rows = nullptr;
static uint8_t *g_pot_mod_toggle_interface = nullptr;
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

static bool install_native_pot_mod_menu(void);

static void *pot_mod_menu_install_worker(void *) {
    const struct timespec pause{1, 0};
    for (uint32_t attempt = 0; attempt < 180U; ++attempt) {
        if (install_native_pot_mod_menu()) {
            POT_LOGI("Native POT MOD menu installed by retry worker at attempt=%u",
                     attempt + 1U);
            return nullptr;
        }
        if ((attempt % 15U) == 14U) {
            POT_LOGI("POT MOD menu still waiting for OPTIONS descriptor (attempt=%u)",
                     attempt + 1U);
        }
        nanosleep(&pause, nullptr);
    }
    POT_LOGE("POT MOD menu retry worker timed out after 180 attempts");
    return nullptr;
}

static void start_native_menu_install_worker(void) {
    pthread_t worker{};
    const int status = pthread_create(
        &worker, nullptr, &pot_mod_menu_install_worker, nullptr);
    if (status == 0) {
        (void)pthread_detach(worker);
    } else {
        POT_LOGE("Cannot start POT MOD menu retry worker: pthread_create=%d", status);
    }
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
            if (install_native_dynamic_localization()) {
                POT_LOGI("Native localization is ready");
                (void)install_native_pot_mod_menu();
            }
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

static bool build_native_pot_mod_page(void) {
    if (g_pot_mod_page_descriptor && g_pot_mod_page_rows &&
        g_pot_mod_toggle_interface)
        return true;
    if (!g_game_base) return false;

    auto *page_template = reinterpret_cast<const uint8_t *>(
        g_game_base + kOneRowMenuTemplateOffset);
    auto *row_template = reinterpret_cast<const uint8_t *>(
        g_game_base + kGameplayToggleRowTemplateOffset);

    auto *page_descriptor = static_cast<uint8_t *>(
        calloc(1U, kMenuDescriptorBytes));
    auto *page_rows = static_cast<uint8_t *>(
        calloc(1U, kOptionRowBytes));
    auto *toggle_interface = static_cast<uint8_t *>(calloc(1U, 0x48U));
    if (!page_descriptor || !page_rows || !toggle_interface) {
        free(page_descriptor);
        free(page_rows);
        free(toggle_interface);
        POT_LOGE("Cannot allocate POT MOD page objects");
        return false;
    }

    memcpy(page_descriptor, page_template, kMenuDescriptorBytes);
    memcpy(page_rows, row_template, kOptionRowBytes);

    const auto toggle_ctor = reinterpret_cast<NativeToggleCtorFn>(
        g_game_base + kToggleInterfaceConstructorOffset);
    toggle_ctor(toggle_interface,
                &pot_mod_toggle_increment,
                &pot_mod_toggle_decrement,
                &pot_mod_toggle_draw_value,
                &pot_mod_toggle_get_enabled);

    const uint32_t row_type = 1U;
    const uint32_t zero_crc = 0U;
    memcpy(page_rows + 0x00, &row_type, sizeof(row_type));
    memcpy(page_rows + 0x04, &kShotmeterRowNameCrc,
           sizeof(kShotmeterRowNameCrc));
    memcpy(page_rows + 0x08, &zero_crc, sizeof(zero_crc));
    memcpy(page_rows + 0x10, &toggle_interface, sizeof(toggle_interface));

    memcpy(page_descriptor + 0x60, &page_rows, sizeof(page_rows));
    const uint32_t one_row = 1U;
    memcpy(page_descriptor + 0xB4, &one_row, sizeof(one_row));
    memcpy(page_descriptor + 0x0C, &kPotModPageNameCrc,
           sizeof(kPotModPageNameCrc));

    // These allocations intentionally live for the process lifetime because
    // Process_PushTo stores the MENU pointer on the native process stack.
    g_pot_mod_page_descriptor = page_descriptor;
    g_pot_mod_page_rows = page_rows;
    g_pot_mod_toggle_interface = toggle_interface;
    POT_LOGI("Built native one-row POT MOD page");
    return true;
}

static bool pot_mod_open_page(void *process_instance, void *subitem) {
    (void)subitem;
    if (!process_instance || !g_game_base)
        return false;

    // Build the native toggle page only on user entry, after the game UI
    // runtime is active. Menu registration itself stays safe at ELF startup.
    if (!g_pot_mod_page_descriptor && !build_native_pot_mod_page()) {
        POT_LOGE("Cannot build native POT MOD page when selected");
        return false;
    }

    const auto push_to = reinterpret_cast<ProcessPushToFn>(
        g_game_base + kProcessPushToOffset);
    push_to(process_instance, g_pot_mod_page_descriptor);
    POT_LOGI("POT MOD page pushed through native Process_PushTo");
    // The page has already been pushed. Return false so the navigation
    // selector does not continue processing the original subitem.
    return false;
}

static bool install_native_pot_mod_menu(void) {
    uint32_t expected = 0;
    if (!g_menu_install_state.compare_exchange_strong(
            expected, 1U, std::memory_order_acq_rel))
        return expected == 2U;

    if (!g_game_base || !g_options_menu_descriptor) {
        POT_LOGE("Cannot access main ELF base or OPTIONS descriptor");
        g_menu_install_state.store(0U, std::memory_order_release);
        return false;
    }

    uintptr_t original_rows_address = 0;
    uint32_t original_row_count = 0;
    memcpy(&original_rows_address, g_options_menu_descriptor + 0x58,
           sizeof(original_rows_address));
    memcpy(&original_row_count, g_options_menu_descriptor + 0xB0,
           sizeof(original_row_count));
    if (!original_rows_address ||
        original_row_count != kOptionsMenuExpectedRowCount) {
        POT_LOGE("OPTIONS descriptor mismatch: rows=%p count=%u",
                 reinterpret_cast<void *>(original_rows_address),
                 original_row_count);
        g_menu_install_state.store(0U, std::memory_order_release);
        return false;
    }

    auto *original_rows = reinterpret_cast<uint8_t *>(original_rows_address);
    auto *video_row = original_rows +
        kVideoSettingsRowIndex * kOptionsMenuRowStride;
    uint32_t video_row_type = 0;
    uint32_t video_row_name_crc = 0;
    uintptr_t video_row_gate = 0;
    memcpy(&video_row_type, video_row, sizeof(video_row_type));
    memcpy(&video_row_name_crc, video_row + 0x08,
           sizeof(video_row_name_crc));
    memcpy(&video_row_gate, video_row + 0xE38, sizeof(video_row_gate));

    // Strict build fingerprint: visible VIDEO SETTINGS must be row 4 and
    // its native setup, gate, and activation callbacks must match the clean ELF.
    uintptr_t video_row_action = 0;
    uintptr_t video_row_pre_function = 0;
    memcpy(&video_row_action, video_row + 0xE58, sizeof(video_row_action));
    memcpy(&video_row_pre_function, video_row + 0xE30, sizeof(video_row_pre_function));
    if (video_row_type != kVideoSettingsRowType ||
        video_row_name_crc != kVideoSettingsRowNameCrc ||
        video_row_gate != g_game_base + kVideoSettingsRowGateOffset ||
        video_row_action != g_game_base + kVideoSettingsActionOffset ||
        video_row_pre_function != g_game_base + kVideoSettingsPreFunctionOffset) {
        POT_LOGE("VIDEO SETTINGS row-4 anchor mismatch: type=%u name_crc=%08x gate=%p action=%p pre=%p",
                 video_row_type, video_row_name_crc,
                 reinterpret_cast<void *>(video_row_gate),
                 reinterpret_cast<void *>(video_row_action),
                 reinterpret_cast<void *>(video_row_pre_function));
        g_menu_install_state.store(0U, std::memory_order_release);
        return false;
    }

    auto *action_template = original_rows +
        kActionRowTemplateIndex * kOptionsMenuRowStride;
    uint32_t action_template_type = 0;
    memcpy(&action_template_type, action_template, sizeof(action_template_type));
    if (action_template_type != kPotModActionRowType) {
        POT_LOGE("POT MOD action-row template mismatch: type=%u",
                 action_template_type);
        g_menu_install_state.store(0U, std::memory_order_release);
        return false;
    }

    const uint32_t new_row_count = original_row_count + 1U;
    auto *new_rows = static_cast<uint8_t *>(
        calloc(new_row_count, kOptionsMenuRowStride));
    if (!new_rows) {
        POT_LOGE("Cannot allocate expanded OPTIONS row table");
        g_menu_install_state.store(0U, std::memory_order_release);
        return false;
    }

    // Preserve all five visible OPTIONS rows, insert POT MOD immediately
    // after VIDEO SETTINGS, then retain the remaining stock rows unchanged.
    memcpy(new_rows, original_rows,
           (kVideoSettingsRowIndex + 1U) * kOptionsMenuRowStride);
    auto *pot_mod_row = new_rows +
        (kVideoSettingsRowIndex + 1U) * kOptionsMenuRowStride;
    memcpy(pot_mod_row, action_template, kOptionsMenuRowStride);

    const uint32_t pot_mod_type = kPotModActionRowType;
    // In the large SlideOn OPTIONS row record, +0x04 is the description
    // CRC and +0x08 is the item-name CRC (confirmed against the clean ELF).
    const uint32_t blank_description_crc = 0U;
    const uint32_t pot_mod_name_crc = kPotModPageNameCrc;
    const NativeOptionsItemActivateFn activate = &pot_mod_open_page;
    memcpy(pot_mod_row + 0x00, &pot_mod_type, sizeof(pot_mod_type));
    memcpy(pot_mod_row + 0x04, &blank_description_crc,
           sizeof(blank_description_crc));
    memcpy(pot_mod_row + 0x08, &pot_mod_name_crc, sizeof(pot_mod_name_crc));
    memcpy(pot_mod_row + kOptionsActivateCallbackOffset,
           &activate, sizeof(activate));

    // Do not inherit any per-process MENU_NAVIGATION_INSTANCE_ITEM fields.
    memset(pot_mod_row + 0xE70, 0, 0x18);

    const size_t rows_after_video =
        original_row_count - (kVideoSettingsRowIndex + 1U);
    if (rows_after_video != 0U) {
        memcpy(pot_mod_row + kOptionsMenuRowStride,
               original_rows +
                   (kVideoSettingsRowIndex + 1U) * kOptionsMenuRowStride,
               rows_after_video * kOptionsMenuRowStride);
    }

    // Publish only after the replacement table has been fully initialized.
    g_options_menu_rows_copy = new_rows;
    memcpy(g_options_menu_descriptor + 0x58, &new_rows, sizeof(new_rows));
    memcpy(g_options_menu_descriptor + 0xB0, &new_row_count,
           sizeof(new_row_count));

    g_menu_install_state.store(2U, std::memory_order_release);
    POT_LOGI("Installed POT MOD in OPTIONS immediately after VIDEO SETTINGS row 4; count=%u",
             new_row_count);
    return true;
}

extern "C" __attribute__((visibility("hidden")))
void PotMod_MainLibraryStartup(void) {
    // This host is linked into the full-size original main ELF. Resolve its
    // own ASLR base directly; there is no libnba_orig.so or forwarding wrapper.
    Dl_info info{};
    if (dladdr(reinterpret_cast<void *>(&PotMod_MainLibraryStartup), &info) == 0 ||
        !info.dli_fbase) {
        POT_LOGE("Cannot resolve this main ELF base with dladdr");
        return;
    }

    g_game_base = reinterpret_cast<uintptr_t>(info.dli_fbase);
    g_options_menu_descriptor = reinterpret_cast<uint8_t *>(
        g_game_base + kSlideOnNavOptionsMenuDescriptorOffset);
    POT_LOGI("POT MOD host running inside full main ELF at base=%p; OPTIONS=%p",
             reinterpret_cast<void *>(g_game_base),
             reinterpret_cast<void *>(g_options_menu_descriptor));

    POT_LOGI("POT MOD main-library startup reached; attempting menu before UI creation");
    const bool installed_immediately = install_native_pot_mod_menu();
    POT_LOGI("POT MOD immediate menu installation result=%u",
             installed_immediately ? 1U : 0U);
    if (!installed_immediately)
        start_native_menu_install_worker();

    start_native_dynamic_localization_worker();
    const int32_t plugin_status = PotMod_Shotmeter_Initialize();
    POT_LOGI("Shotmeter plugin initialization request status=%d", plugin_status);
}
