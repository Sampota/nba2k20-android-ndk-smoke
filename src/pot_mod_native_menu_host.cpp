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

// All offsets are relative to the clean ARM64 libnba_clean_opt.so build.
static constexpr uintptr_t kSlideOnNavMainMenuDescriptorOffset = 0x2AA6EC0ULL;
static constexpr uintptr_t kMainMenuRowsOffset = 0x2AA2578ULL;
static constexpr uintptr_t kOneRowMenuTemplateOffset = 0x273A008ULL; // OptionsMenu_GamePlay
static constexpr uintptr_t kGameplayToggleRowTemplateOffset = 0x273A9E0ULL;
static constexpr uintptr_t kToggleInterfaceConstructorOffset = 0x0F3F3ACULL; // MENU_OPTION_ITEM_TOGGLE_INTERFACE
static constexpr uintptr_t kNavigationItemTemplateOffset = 0x2AB6120ULL; // type-4 OPTIONS row with no action callback
static constexpr uintptr_t kNavigationInstanceTemplateOffset = 0x1FD9270ULL; // stock 0x38-byte nav-instance template
// Returns the game's localized OFF/ON value string for a boolean setting.
static constexpr uintptr_t kToggleValueStringFunctionOffset = 0x0DFCEA0ULL;
static constexpr uintptr_t kVcTextDrawPltOffset = 0x00BC9040ULL;

static constexpr size_t kMenuDescriptorBytes = 0xE0U;
static constexpr size_t kOptionRowBytes = 0x38U;
static constexpr size_t kMainMenuRowStride = 0xEA8U;
static constexpr uint32_t kMainMenuExpectedRowCount = 5U;
static constexpr size_t kOptionsMainMenuRowIndex = 1U;
static constexpr uint32_t kOptionsMainMenuRowType = 5U;
static constexpr uint32_t kOptionsMainMenuRowNameCrc = 0xDF7B8101U;
static constexpr size_t kNestedSubitemArrayOffset = 0x30U;
static constexpr size_t kNestedSubitemStride = 0x38U;
static constexpr size_t kVideoSettingsSubitemIndex = 4U;
static constexpr size_t kPotModSubitemIndex = 5U;
static constexpr uint32_t kVideoSettingsSubitemNameCrc = 0x3BF5F1CAU;
static constexpr uintptr_t kVideoSettingsSubitemSetupOffset = 0x199FAD0ULL;
static constexpr uint32_t kPotModPageNameCrc = 0x53048095U;  // CRC32("POT MOD")
static constexpr uint32_t kShotmeterRowNameCrc = 0x1D85C637U; // CRC32("SHOTMETER")

// Native dynamic-localization entries let the stock menu draw our two labels
// through its normal CRC lookup without editing the game's language tables.
static constexpr uintptr_t kDynamicLocalizeConstructorOffset = 0x11001E8ULL;
static constexpr uintptr_t kDynamicLocalizeRegisterOffset = 0x1100220ULL;
static constexpr uintptr_t kDynamicLocalizeAddOffset = 0x110029CULL;
static constexpr size_t kDynamicLocalizeObjectBytes = 0x100U;

using NativeToggleCtorFn = void (*)(void *, bool (*)(void), bool (*)(void),
                                    void (*)(void *), uint32_t);
using NativeValueStringFn = uint32_t (*)(int32_t);
using NativeTextDrawFn = void (*)(void *, uint32_t, void *);
using DynamicLocalizeCtorFn = void (*)(void *);
using DynamicLocalizeRegisterFn = void (*)(void *);
using DynamicLocalizeAddFn = bool (*)(void *, uint32_t, const wchar_t *);
using NativeSubitemPreFunctionFn = bool (*)(void *, void *);

static uintptr_t g_game_base = 0;
static uint8_t *g_main_menu_descriptor = nullptr;
static std::atomic<uint32_t> g_menu_install_state{0};
static uint8_t *g_pot_mod_page_descriptor = nullptr;
static uint8_t *g_pot_mod_page_rows = nullptr;
static uint8_t *g_pot_mod_toggle_interface = nullptr;
static uint8_t *g_pot_mod_navigation_descriptor = nullptr;
static uint8_t *g_pot_mod_navigation_instance = nullptr;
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

static bool install_native_pot_mod_subitem(void);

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

static void pot_mod_toggle_draw_value(void *game_text) {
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
    auto *toggle_interface = static_cast<uint8_t *>(calloc(1U, 0x40U));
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
                kShotmeterRowNameCrc);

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
    // MENU's primary title string_crc is the first 32-bit field. +0x0C is
    // a separate descriptor field and must remain copied from GAMEPLAY.
    memcpy(page_descriptor + 0x00, &kPotModPageNameCrc,
           sizeof(kPotModPageNameCrc));

    // These allocations intentionally live for the process lifetime because
    // Process_PushTo stores the MENU pointer on the native process stack.
    g_pot_mod_page_descriptor = page_descriptor;
    g_pot_mod_page_rows = page_rows;
    g_pot_mod_toggle_interface = toggle_interface;
    POT_LOGI("Built native one-row POT MOD page");
    return true;
}

// A nested submenu selection does not take a MENU pointer directly. The
// runtime child stores MENU_NAVIGATION_INSTANCE_ITEM*, whose first field
// points to a type-4 MENU_NAVIGATION_ITEM descriptor; that descriptor's
// +0x28 field is the target MENU. This is the same object chain consumed by
// NavigationMenu_SlideOn_Select and NavigationMenu_Cascade_Push.
static bool build_native_pot_mod_navigation_item(void) {
    if (g_pot_mod_navigation_descriptor && g_pot_mod_navigation_instance)
        return true;
    if (!g_game_base || !g_pot_mod_page_descriptor) return false;

    const auto *navigation_template = reinterpret_cast<const uint8_t *>(
        g_game_base + kNavigationItemTemplateOffset);
    const auto *instance_template = reinterpret_cast<const uint8_t *>(
        g_game_base + kNavigationInstanceTemplateOffset);

    auto *navigation_descriptor = static_cast<uint8_t *>(
        calloc(1U, kMainMenuRowStride));
    auto *navigation_instance = static_cast<uint8_t *>(
        calloc(1U, kNestedSubitemStride));
    if (!navigation_descriptor || !navigation_instance) {
        free(navigation_descriptor);
        free(navigation_instance);
        POT_LOGE("Cannot allocate POT MOD navigation objects");
        return false;
    }

    memcpy(navigation_descriptor, navigation_template, kMainMenuRowStride);
    memcpy(navigation_instance, instance_template, kNestedSubitemStride);

    const uint32_t navigation_type = 4U;
    const uint32_t zero_crc = 0U;
    memcpy(navigation_descriptor + 0x00, &navigation_type,
           sizeof(navigation_type));
    memcpy(navigation_descriptor + 0x08, &kPotModPageNameCrc,
           sizeof(kPotModPageNameCrc));
    memcpy(navigation_descriptor + 0x10, &zero_crc, sizeof(zero_crc));
    memcpy(navigation_descriptor + 0x28, &g_pot_mod_page_descriptor,
           sizeof(g_pot_mod_page_descriptor));

    memcpy(navigation_instance + 0x00, &navigation_descriptor,
           sizeof(navigation_descriptor));
    const uint64_t no_custom_draw = 0U;
    const uint64_t item_name_crc = kPotModPageNameCrc;
    memcpy(navigation_instance + 0x08, &no_custom_draw,
           sizeof(no_custom_draw));
    memcpy(navigation_instance + 0x10, &item_name_crc,
           sizeof(item_name_crc));

    g_pot_mod_navigation_descriptor = navigation_descriptor;
    g_pot_mod_navigation_instance = navigation_instance;
    POT_LOGI("Built stock POT MOD navigation item wrapper=%p descriptor=%p menu=%p",
             static_cast<void *>(navigation_instance),
             static_cast<void *>(navigation_descriptor),
             static_cast<void *>(g_pot_mod_page_descriptor));
    return true;
}

// This is the stock nested-subitem setup callback stored at static
// child-record +0x18. NavigationMenu_SetupItems calls it while preparing the
// parent row, passing the corresponding runtime child instance as argument 2.
// Populate that runtime child's MENU pointer before the user can select it.
static bool pot_mod_prepare_subitem(void *process_instance, void *subitem) {
    if (!process_instance || !subitem || !g_game_base)
        return false;

    if (!g_pot_mod_page_descriptor && !build_native_pot_mod_page()) {
        POT_LOGE("Cannot build native POT MOD page on submenu selection");
        return false;
    }
    if (!build_native_pot_mod_navigation_item()) {
        POT_LOGE("Cannot build native POT MOD navigation wrapper");
        return false;
    }

    auto *subitem_bytes = static_cast<uint8_t *>(subitem);
    memcpy(subitem_bytes + 0x08, &g_pot_mod_navigation_instance,
           sizeof(g_pot_mod_navigation_instance));
    POT_LOGI("Prepared native POT MOD submenu wrapper=%p target_page=%p",
             static_cast<void *>(g_pot_mod_navigation_instance),
             static_cast<void *>(g_pot_mod_page_descriptor));
    return true;
}

static bool install_native_pot_mod_subitem(void) {
    uint32_t expected = 0;
    if (!g_menu_install_state.compare_exchange_strong(
            expected, 1U, std::memory_order_acq_rel))
        return expected == 2U;

    if (!g_game_base || !g_main_menu_descriptor) {
        POT_LOGE("Cannot access main ELF base or SlideOnNav_MainMenu descriptor");
        g_menu_install_state.store(0U, std::memory_order_release);
        return false;
    }

    uintptr_t rows_address = 0;
    uint32_t row_count = 0;
    memcpy(&rows_address, g_main_menu_descriptor + 0x58, sizeof(rows_address));
    memcpy(&row_count, g_main_menu_descriptor + 0xB0, sizeof(row_count));
    if (rows_address != g_game_base + kMainMenuRowsOffset ||
        row_count != kMainMenuExpectedRowCount) {
        POT_LOGE("Main menu fingerprint mismatch: rows=%p expected=%p count=%u",
                 reinterpret_cast<void *>(rows_address),
                 reinterpret_cast<void *>(g_game_base + kMainMenuRowsOffset),
                 row_count);
        g_menu_install_state.store(0U, std::memory_order_release);
        return false;
    }

    auto *main_rows = reinterpret_cast<uint8_t *>(rows_address);
    auto *options_row = main_rows +
        kOptionsMainMenuRowIndex * kMainMenuRowStride;
    uint32_t options_type = 0;
    uint32_t options_name_crc = 0;
    memcpy(&options_type, options_row, sizeof(options_type));
    memcpy(&options_name_crc, options_row + 0x08, sizeof(options_name_crc));
    if (options_type != kOptionsMainMenuRowType ||
        options_name_crc != kOptionsMainMenuRowNameCrc) {
        POT_LOGE("OPTIONS parent-row fingerprint mismatch: type=%u name_crc=%08x",
                 options_type, options_name_crc);
        g_menu_install_state.store(0U, std::memory_order_release);
        return false;
    }

    // The child list is embedded in the OPTIONS parent row. VIDEO SETTINGS
    // is child slot 4; slot 5 is the next unused native subitem record.
    auto *video_subitem = options_row + kNestedSubitemArrayOffset +
        kVideoSettingsSubitemIndex * kNestedSubitemStride;
    uint32_t video_name_crc = 0;
    uintptr_t video_setup = 0;
    memcpy(&video_name_crc, video_subitem, sizeof(video_name_crc));
    memcpy(&video_setup, video_subitem + 0x18, sizeof(video_setup));
    if (video_name_crc != kVideoSettingsSubitemNameCrc ||
        video_setup != g_game_base + kVideoSettingsSubitemSetupOffset) {
        POT_LOGE("VIDEO SETTINGS child anchor mismatch: name_crc=%08x setup=%p",
                 video_name_crc, reinterpret_cast<void *>(video_setup));
        g_menu_install_state.store(0U, std::memory_order_release);
        return false;
    }

    auto *pot_mod_subitem = options_row + kNestedSubitemArrayOffset +
        kPotModSubitemIndex * kNestedSubitemStride;
    for (size_t i = 0; i < kNestedSubitemStride; ++i) {
        if (pot_mod_subitem[i] != 0U) {
            POT_LOGE("OPTIONS child slot 5 is not empty; refusing to overwrite");
            g_menu_install_state.store(0U, std::memory_order_release);
            return false;
        }
    }

    const uint32_t pot_mod_name_crc = kPotModPageNameCrc;
    const NativeSubitemPreFunctionFn prepare = &pot_mod_prepare_subitem;
    memset(pot_mod_subitem, 0, kNestedSubitemStride);
    memcpy(pot_mod_subitem + 0x00, &pot_mod_name_crc, sizeof(pot_mod_name_crc));
    // The engine reads this setup callback from child-record +0x18
    // (parent-row +0x48 + slot*0x38), then calls it with the runtime
    // child instance. It fills that runtime child's +0x08 MENU pointer.
    memcpy(pot_mod_subitem + 0x18, &prepare, sizeof(prepare));

    g_menu_install_state.store(2U, std::memory_order_release);
    POT_LOGI("Installed POT MOD as OPTIONS nested child slot 5 after VIDEO SETTINGS; parent=%p child=%p",
             static_cast<void *>(options_row),
             static_cast<void *>(pot_mod_subitem));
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
    g_main_menu_descriptor = reinterpret_cast<uint8_t *>(
        g_game_base + kSlideOnNavMainMenuDescriptorOffset);
    POT_LOGI("POT MOD host running inside full main ELF at base=%p; SlideOnNav_MainMenu=%p",
             reinterpret_cast<void *>(g_game_base),
             reinterpret_cast<void *>(g_main_menu_descriptor));

    POT_LOGI("POT MOD startup reached; attaching to OPTIONS nested subitem slot 5");
    const bool installed = install_native_pot_mod_subitem();
    POT_LOGI("POT MOD nested subitem installation result=%u", installed ? 1U : 0U);

    start_native_dynamic_localization_worker();
    const int32_t plugin_status = PotMod_Shotmeter_Initialize();
    POT_LOGI("Shotmeter plugin initialization request status=%d", plugin_status);
}
