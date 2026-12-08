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
// Keep the page descriptor and row template from the same native page family.
// Gameplay provides the type-1 toggle row used by POT MOD.
static constexpr uintptr_t kOptionsMenuPageTemplateOffset = 0x273A008ULL;
static constexpr uintptr_t kGameplayToggleRowTemplateOffset = 0x273A9E0ULL;
// MENU_OPTION_ITEM_TOGGLE_INTERFACE constructor (not BOOLRADIOBUTTON).
static constexpr uintptr_t kToggleInterfaceConstructorOffset = 0x0F3F3ACULL;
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
static constexpr uint32_t kFpsUnlockRowNameCrc = 0x3DB64594U;  // CRC32("FPS UNLOCK")
static constexpr uint32_t kFpsDefaultValueCrc = 0xDC1BFEC5U;   // CRC32("DEFAULT")
static constexpr uint32_t kFps60ValueCrc = 0x5E3CFEC3U;        // CRC32("60 FPS")
static constexpr uint32_t kFps90ValueCrc = 0xAF6A4C16U;        // CRC32("90 FPS")

// Native dynamic-localization entries let the stock menu draw our two labels
// through its normal CRC lookup without editing the game's language tables.
static constexpr uintptr_t kDynamicLocalizeConstructorOffset = 0x11001E8ULL;
static constexpr uintptr_t kDynamicLocalizeRegisterOffset = 0x1100220ULL;
static constexpr uintptr_t kDynamicLocalizeAddOffset = 0x110029CULL;
static constexpr size_t kDynamicLocalizeObjectBytes = 0x100U;

struct GAMETEXT;
using NativeToggleCtorFn = void (*)(void *, bool (*)(void), bool (*)(void),
                                    void (*)(GAMETEXT *), uint32_t);
using NativeValueStringFn = uint32_t (*)(int32_t);
using NativeTextDrawFn = void (*)(void *, uint32_t, void *);
using DynamicLocalizeCtorFn = void (*)(void *);
using DynamicLocalizeRegisterFn = void (*)(void *);
using DynamicLocalizeAddFn = bool (*)(void *, uint32_t, const char16_t *);
using NativeSubitemSetupFn = bool (*)(void *, void *);

static uintptr_t g_game_base = 0;
static uint8_t *g_main_menu_descriptor = nullptr;
static std::atomic<uint32_t> g_menu_install_state{0};
static uint8_t *g_pot_mod_page_descriptor = nullptr;
static uint8_t *g_pot_mod_page_rows = nullptr;
static uint8_t *g_pot_mod_toggle_interface = nullptr;
static uint8_t *g_pot_mod_fps_toggle_interface = nullptr;
alignas(16) static uint8_t g_pot_mod_localize_object[kDynamicLocalizeObjectBytes]{};
alignas(16) static uint8_t g_shotmeter_localize_object[kDynamicLocalizeObjectBytes]{};
alignas(16) static uint8_t g_fps_localize_object[kDynamicLocalizeObjectBytes]{};
static_assert(sizeof(char16_t) == 2U, "The game localization API requires 16-bit UTF-16 code units");
static const char16_t g_pot_mod_localize_text[] = u"POT MOD";
static const char16_t g_shotmeter_localize_text[] = u"SHOTMETER";
static const char16_t g_fps_unlock_localize_text[] = u"FPS UNLOCK";
static const char16_t g_fps_default_localize_text[] = u"DEFAULT";
static const char16_t g_fps_60_localize_text[] = u"60 FPS";
static const char16_t g_fps_90_localize_text[] = u"90 FPS";
static std::atomic<uint32_t> g_localization_install_state{0};
// Drawing the menu must be read-only and must never trigger a dlopen/API retry.
static std::atomic<uint32_t> g_shotmeter_enabled_cache{0};
static std::atomic<uint32_t> g_shotmeter_on_requested{0};
static std::atomic<uint32_t> g_shotmeter_open_requested{0};
static std::atomic<uint32_t> g_fps_mode_cache{0};
static std::atomic<uint32_t> g_fps_mode_pending{0};
static std::atomic<uint32_t> g_plugin_ready_worker_started{0};

static void *pot_mod_plugin_ready_worker(void *) {
    const struct timespec pause{0, 100000000L};
    for (uint32_t attempt = 1; attempt <= 1200U; ++attempt) {
        const int32_t status = PotMod_Shotmeter_Initialize();
        if (status == SHOTMETER_PLUGIN_OK) {
            if (g_shotmeter_on_requested.exchange(0U, std::memory_order_acq_rel) != 0U) {
                const int32_t enable_status = PotMod_Shotmeter_SetEnabled(1U);
                if (enable_status == SHOTMETER_PLUGIN_OK) {
                    g_shotmeter_enabled_cache.store(1U, std::memory_order_release);
                    POT_LOGI("Deferred SHOTMETER ON request completed after plugin bootstrap");
                } else {
                    POT_LOGE("Deferred SHOTMETER ON request failed after bootstrap: %d",
                             enable_status);
                }
            }
            uint32_t enabled = 0;
            if (PotMod_Shotmeter_GetEnabled(&enabled) == SHOTMETER_PLUGIN_OK)
                g_shotmeter_enabled_cache.store(enabled != 0U ? 1U : 0U,
                                                std::memory_order_release);
            uint32_t persistedFpsMode = 0U;
            if (PotMod_Shotmeter_GetFPSMode(&persistedFpsMode) == SHOTMETER_PLUGIN_OK &&
                persistedFpsMode <= 2U &&
                g_fps_mode_pending.load(std::memory_order_acquire) == 0U) {
                g_fps_mode_cache.store(persistedFpsMode, std::memory_order_release);
            }
            if (g_shotmeter_open_requested.exchange(0U, std::memory_order_acq_rel) != 0U) {
                if (g_shotmeter_enabled_cache.load(std::memory_order_acquire) != 0U) {
                    const int32_t open_status = PotMod_Shotmeter_OpenCustomization();
                    if (open_status != SHOTMETER_PLUGIN_OK) {
                        POT_LOGE("Deferred SHOTMETER customization open failed after bootstrap: %d",
                                 open_status);
                    } else {
                        POT_LOGI("Deferred SHOTMETER customization screen opened after bootstrap");
                    }
                } else {
                    POT_LOGI("Deferred SHOTMETER customization open skipped because the meter is OFF");
                }
            }
            if (g_fps_mode_pending.exchange(0U, std::memory_order_acq_rel) != 0U) {
                const uint32_t requestedMode =
                    g_fps_mode_cache.load(std::memory_order_acquire);
                const int32_t fpsStatus = PotMod_Shotmeter_SetFPSMode(requestedMode);
                if (fpsStatus != SHOTMETER_PLUGIN_OK) {
                    g_fps_mode_pending.store(1U, std::memory_order_release);
                    POT_LOGE("Deferred FPS mode %u failed after plugin bootstrap: %d",
                             requestedMode, fpsStatus);
                } else {
                    POT_LOGI("Deferred FPS mode %u applied after plugin bootstrap",
                             requestedMode);
                }
            }
            POT_LOGI("Shotmeter plugin ready after %u checks; enabled=%u", attempt,
                     g_shotmeter_enabled_cache.load(std::memory_order_acquire));
            return nullptr;
        }
        if (attempt == 1U || (attempt % 100U) == 0U)
            POT_LOGI("Shotmeter plugin is not ready yet; retry=%u status=%d", attempt, status);
        nanosleep(&pause, nullptr);
    }
    g_shotmeter_on_requested.store(0U, std::memory_order_release);
    POT_LOGE("Shotmeter plugin did not become ready within 120 seconds");
    return nullptr;
}

static void start_plugin_ready_worker(void) {
    uint32_t expected = 0U;
    if (!g_plugin_ready_worker_started.compare_exchange_strong(
            expected, 1U, std::memory_order_acq_rel))
        return;
    pthread_t worker{};
    const int status = pthread_create(&worker, nullptr, &pot_mod_plugin_ready_worker, nullptr);
    if (status == 0) {
        (void)pthread_detach(worker);
    } else {
        g_plugin_ready_worker_started.store(0U, std::memory_order_release);
        POT_LOGE("Cannot start shotmeter readiness worker: pthread_create=%d", status);
    }
}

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

    construct(g_fps_localize_object);
    register_object(g_fps_localize_object);
    if (!add_text(g_fps_localize_object, kFpsUnlockRowNameCrc, g_fps_unlock_localize_text) ||
        !add_text(g_fps_localize_object, kFpsDefaultValueCrc, g_fps_default_localize_text) ||
        !add_text(g_fps_localize_object, kFps60ValueCrc, g_fps_60_localize_text) ||
        !add_text(g_fps_localize_object, kFps90ValueCrc, g_fps_90_localize_text)) {
        g_localization_install_state.store(3U, std::memory_order_release);
        return false;
    }

    g_localization_install_state.store(2U, std::memory_order_release);
    POT_LOGI("Registered native POT MOD, SHOTMETER, and FPS UNLOCK localization strings");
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
                const bool installed = install_native_pot_mod_subitem();
                POT_LOGI("POT MOD native cascade installation result=%u",
                         installed ? 1U : 0U);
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
    if (PotMod_Shotmeter_GetEnabled(&enabled) == SHOTMETER_PLUGIN_OK) {
        g_shotmeter_enabled_cache.store(enabled != 0U ? 1U : 0U,
                                        std::memory_order_release);
    }
    return g_shotmeter_enabled_cache.load(std::memory_order_acquire) != 0U;
}

static bool pot_mod_toggle_increment(void) {
    // The stock toggle's primary activation dispatches through its increment
    // callback. Enable the meter if needed, then open its plugin-owned GUI.
    // Left/decrement remains the independent OFF control.
    if (!pot_mod_toggle_get_enabled()) {
        const int32_t enable_status = PotMod_Shotmeter_SetEnabled(1U);
        if (enable_status == SHOTMETER_PLUGIN_OK) {
            g_shotmeter_enabled_cache.store(1U, std::memory_order_release);
        } else if (enable_status == SHOTMETER_PLUGIN_NOT_READY) {
            g_shotmeter_on_requested.store(1U, std::memory_order_release);
            g_shotmeter_open_requested.store(1U, std::memory_order_release);
            POT_LOGI("SHOTMETER ON and GUI open queued until plugin bootstrap completes");
            return true;
        } else {
            POT_LOGE("SHOTMETER ON request failed: %d", enable_status);
            return false;
        }
    }

    const int32_t open_status = PotMod_Shotmeter_OpenCustomization();
    if (open_status == SHOTMETER_PLUGIN_OK) {
        POT_LOGI("SHOTMETER customization screen opened from native toggle activation");
        return true;
    }
    if (open_status == SHOTMETER_PLUGIN_NOT_READY) {
        g_shotmeter_open_requested.store(1U, std::memory_order_release);
        POT_LOGI("SHOTMETER GUI open queued until plugin bootstrap completes");
        return true;
    }
    POT_LOGE("SHOTMETER GUI open request failed: %d", open_status);
    return false;
}

static bool pot_mod_toggle_decrement(void) {
    if (!pot_mod_toggle_get_enabled()) {
        g_shotmeter_on_requested.store(0U, std::memory_order_release);
        g_shotmeter_open_requested.store(0U, std::memory_order_release);
        return true;
    }
    g_shotmeter_on_requested.store(0U, std::memory_order_release);
    g_shotmeter_open_requested.store(0U, std::memory_order_release);
    const int32_t status = PotMod_Shotmeter_SetEnabled(0U);
    if (status == SHOTMETER_PLUGIN_OK)
        g_shotmeter_enabled_cache.store(0U, std::memory_order_release);
    POT_LOGI("SHOTMETER OFF request status=%d", status);
    return status == SHOTMETER_PLUGIN_OK;
}

static void pot_mod_toggle_draw_value(GAMETEXT *game_text) {
    if (!game_text || g_game_base == 0) return;

    // Use a host-side cache; GetEnabled may dlopen/retry plugin initialization,
    // which is not safe to do from a frame-time UI draw callback.
    const uint32_t enabled = g_shotmeter_enabled_cache.load(std::memory_order_acquire);
    const auto get_value_string = reinterpret_cast<NativeValueStringFn>(
        g_game_base + kToggleValueStringFunctionOffset);
    const auto draw_text = reinterpret_cast<NativeTextDrawFn>(
        g_game_base + kVcTextDrawPltOffset);
    const uint32_t string_crc = get_value_string(enabled ? 1 : 0);
    uint64_t empty_args = 0;
    draw_text(game_text, string_crc, &empty_args);
}

static bool pot_mod_fps_set_mode(uint32_t mode) {
    if (mode > 2U) return false;
    g_fps_mode_cache.store(mode, std::memory_order_release);
    const int32_t status = PotMod_Shotmeter_SetFPSMode(mode);
    if (status == SHOTMETER_PLUGIN_OK) {
        g_fps_mode_pending.store(0U, std::memory_order_release);
        POT_LOGI("FPS UNLOCK mode selected: %u", mode);
        return true;
    }
    if (status == SHOTMETER_PLUGIN_NOT_READY) {
        g_fps_mode_pending.store(1U, std::memory_order_release);
        POT_LOGI("FPS UNLOCK mode %u queued until plugin bootstrap completes", mode);
        return true;
    }
    POT_LOGE("FPS UNLOCK mode %u request failed: %d", mode, status);
    return false;
}

static uint32_t pot_mod_fps_current_mode(void) {
    uint32_t current = g_fps_mode_cache.load(std::memory_order_acquire);
    uint32_t pluginMode = current;
    if (PotMod_Shotmeter_GetFPSMode(&pluginMode) == SHOTMETER_PLUGIN_OK &&
        pluginMode <= 2U && g_fps_mode_pending.load(std::memory_order_acquire) == 0U) {
        current = pluginMode;
        g_fps_mode_cache.store(current, std::memory_order_release);
    }
    return current <= 2U ? current : 0U;
}

static bool pot_mod_fps_increment(void) {
    const uint32_t next = (pot_mod_fps_current_mode() + 1U) % 3U;
    return pot_mod_fps_set_mode(next);
}

static bool pot_mod_fps_decrement(void) {
    const uint32_t current = pot_mod_fps_current_mode();
    return pot_mod_fps_set_mode(current == 0U ? 2U : current - 1U);
}

static void pot_mod_fps_draw_value(GAMETEXT *game_text) {
    if (!game_text || g_game_base == 0) return;
    const uint32_t mode = g_fps_mode_cache.load(std::memory_order_acquire);
    const uint32_t string_crc = mode == 1U ? kFps60ValueCrc :
                                mode == 2U ? kFps90ValueCrc : kFpsDefaultValueCrc;
    const auto draw_text = reinterpret_cast<NativeTextDrawFn>(
        g_game_base + kVcTextDrawPltOffset);
    uint64_t empty_args = 0;
    draw_text(game_text, string_crc, &empty_args);
}

static bool build_native_pot_mod_page(void) {
    if (g_pot_mod_page_descriptor && g_pot_mod_page_rows &&
        g_pot_mod_toggle_interface && g_pot_mod_fps_toggle_interface)
        return true;
    if (!g_game_base) return false;

    auto *page_template = reinterpret_cast<const uint8_t *>(
        g_game_base + kOptionsMenuPageTemplateOffset);
    auto *row_template = reinterpret_cast<const uint8_t *>(
        g_game_base + kGameplayToggleRowTemplateOffset);

    auto *page_descriptor = static_cast<uint8_t *>(
        calloc(1U, kMenuDescriptorBytes));
    auto *page_rows = static_cast<uint8_t *>(
        calloc(1U, 2U * kOptionRowBytes));
    auto *toggle_interface = static_cast<uint8_t *>(calloc(1U, 0x48U));
    auto *fps_toggle_interface = static_cast<uint8_t *>(calloc(1U, 0x48U));
    if (!page_descriptor || !page_rows || !toggle_interface || !fps_toggle_interface) {
        free(page_descriptor);
        free(page_rows);
        free(toggle_interface);
        free(fps_toggle_interface);
        POT_LOGE("Cannot allocate POT MOD page objects");
        return false;
    }

    // Keep the native Options page header fields intact. The current visible
    // "Gameplay Settings" title is inherited from this descriptor template;
    // v91 deliberately does not alter it until the exact title field is verified.
    memcpy(page_descriptor, page_template, kMenuDescriptorBytes);
    memcpy(page_rows, row_template, kOptionRowBytes);
    memcpy(page_rows + kOptionRowBytes, row_template, kOptionRowBytes);

    const auto toggle_ctor = reinterpret_cast<NativeToggleCtorFn>(
        g_game_base + kToggleInterfaceConstructorOffset);
    // The native ToggleInterface constructor stores draw(GAMETEXT*) and a
    // value string CRC. The custom draw callback renders the live ON/OFF value,
    // so its stored fallback CRC is zero. State is queried inside the callback.
    toggle_ctor(toggle_interface,
                &pot_mod_toggle_increment,
                &pot_mod_toggle_decrement,
                &pot_mod_toggle_draw_value,
                0U);
    toggle_ctor(fps_toggle_interface,
                &pot_mod_fps_increment,
                &pot_mod_fps_decrement,
                &pot_mod_fps_draw_value,
                0U);

    const uint32_t row_type = 1U;
    const uint32_t zero_crc = 0U;
    uint8_t *fps_row = page_rows + kOptionRowBytes;
    memcpy(page_rows + 0x00, &row_type, sizeof(row_type));
    memcpy(page_rows + 0x04, &kShotmeterRowNameCrc,
           sizeof(kShotmeterRowNameCrc));
    memcpy(page_rows + 0x08, &zero_crc, sizeof(zero_crc));
    memcpy(page_rows + 0x10, &toggle_interface, sizeof(toggle_interface));

    memcpy(fps_row + 0x00, &row_type, sizeof(row_type));
    memcpy(fps_row + 0x04, &kFpsUnlockRowNameCrc, sizeof(kFpsUnlockRowNameCrc));
    memcpy(fps_row + 0x08, &zero_crc, sizeof(zero_crc));
    memcpy(fps_row + 0x10, &fps_toggle_interface, sizeof(fps_toggle_interface));

    memcpy(page_descriptor + 0x60, &page_rows, sizeof(page_rows));
    const uint32_t two_rows = 2U;
    memcpy(page_descriptor + 0xB4, &two_rows, sizeof(two_rows));

    // Preserve the copied page identity/header fields. The native submenu
    // selector obtains the visible next-page name from the child record and
    // runtime child metadata; this descriptor's +0x0C identity is not changed.
    //
    // The page, row, and toggle interface remain valid for process lifetime.
    // The native OptionsMenu code owns only its temporary OPTIONS_ROW cells.
    g_pot_mod_page_descriptor = page_descriptor;
    g_pot_mod_page_rows = page_rows;
    g_pot_mod_toggle_interface = toggle_interface;
    g_pot_mod_fps_toggle_interface = fps_toggle_interface;
    POT_LOGI("Built two-row POT MOD page: SHOTMETER and FPS UNLOCK");
    return true;
}

// Static submenu setup callback at child-record +0x18. The game invokes it
// while preparing the OPTIONS navigation row, passing the runtime child as
// argument 2. The selector's runtime +0x20 field is an optional function
// pointer, while +0x28 is the next-page title CRC. Keep the callback null and
// supply only the destination MENU and title, letting the stock cascade run.
static bool pot_mod_prepare_subitem(void *process_instance, void *subitem) {
    if (!process_instance || !subitem || !g_game_base)
        return false;

    if (!g_pot_mod_page_descriptor && !build_native_pot_mod_page()) {
        POT_LOGE("Cannot build native POT MOD page during submenu setup");
        return false;
    }

    auto *subitem_bytes = static_cast<uint8_t *>(subitem);
    const uintptr_t no_preselect_callback = 0U;
    const uint32_t next_menu_crc = kPotModPageNameCrc;
    memcpy(subitem_bytes + 0x08, &g_pot_mod_page_descriptor,
           sizeof(g_pot_mod_page_descriptor));
    memcpy(subitem_bytes + 0x20, &no_preselect_callback,
           sizeof(no_preselect_callback));
    memcpy(subitem_bytes + 0x28, &next_menu_crc, sizeof(next_menu_crc));
    POT_LOGI("Prepared native POT MOD destination page=%p callback=%p title_crc=%08x",
             static_cast<void *>(g_pot_mod_page_descriptor),
             reinterpret_cast<void *>(no_preselect_callback), next_menu_crc);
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
    const NativeSubitemSetupFn setup = &pot_mod_prepare_subitem;
    memset(pot_mod_subitem, 0, kNestedSubitemStride);
    memcpy(pot_mod_subitem + 0x00, &pot_mod_name_crc, sizeof(pot_mod_name_crc));
    // Static child +0x18 is the setup callback. Static +0x20 must remain
    // zero: the selector treats the corresponding runtime +0x20 field as
    // an optional pre-selection function pointer and calls it when non-null.
    // The setup callback supplies runtime MENU (+0x08), null callback (+0x20),
    // and title CRC (+0x28).
    memcpy(pot_mod_subitem + 0x18, &setup, sizeof(setup));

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

    POT_LOGI("POT MOD startup reached; waiting for native localization before menu installation");
    start_native_dynamic_localization_worker();
    const int32_t plugin_status = PotMod_Shotmeter_Initialize();
    POT_LOGI("Shotmeter plugin initialization request status=%d", plugin_status);
    start_plugin_ready_worker();
}
