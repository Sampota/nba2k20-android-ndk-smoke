#include "pot_mod_shotmeter_loader.h"
#include "shotmeter_plugin_api_v1.h"

#include <dlfcn.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

namespace {
using GetApiFn = int32_t (*)(uint32_t, ShotmeterPluginApiV1 *, uint32_t);

pthread_mutex_t g_plugin_mutex = PTHREAD_MUTEX_INITIALIZER;
void *g_plugin_handle = nullptr;  // Keep loaded for process lifetime.
ShotmeterPluginApiV1 g_plugin_api = {};
bool g_plugin_ready = false;

int32_t EnsureShotmeterPluginLocked() {
    if (g_plugin_ready) return SHOTMETER_PLUGIN_OK;

    if (g_plugin_handle == nullptr) {
        g_plugin_handle = dlopen("libshotmeter.so", RTLD_NOW | RTLD_LOCAL);
        if (g_plugin_handle == nullptr) return SHOTMETER_PLUGIN_NOT_READY;
    }

    dlerror();
    void *symbol = dlsym(g_plugin_handle, "Shotmeter_GetApi");
    const char *error = dlerror();
    if (error != nullptr || symbol == nullptr)
        return SHOTMETER_PLUGIN_UNSUPPORTED_ABI;

    const GetApiFn get_api = reinterpret_cast<GetApiFn>(symbol);
    ShotmeterPluginApiV1 candidate = {};
    const int32_t api_status = get_api(
        SHOTMETER_PLUGIN_ABI_V1, &candidate,
        static_cast<uint32_t>(sizeof(candidate)));
    if (api_status != SHOTMETER_PLUGIN_OK ||
        candidate.abi_version != SHOTMETER_PLUGIN_ABI_V1 ||
        candidate.struct_size < sizeof(ShotmeterPluginApiV1) ||
        candidate.initialize == nullptr ||
        candidate.set_enabled == nullptr ||
        candidate.get_enabled == nullptr ||
        candidate.open_customization == nullptr ||
        candidate.close_customization == nullptr ||
        candidate.get_customization_open == nullptr)
        return SHOTMETER_PLUGIN_UNSUPPORTED_ABI;

    // Plugin bootstrap is asynchronous. NOT_READY is retryable; do not cache it.
    const int32_t init_status = candidate.initialize();
    if (init_status != SHOTMETER_PLUGIN_OK) return init_status;

    g_plugin_api = candidate;
    g_plugin_ready = true;
    return SHOTMETER_PLUGIN_OK;
}

int32_t EnsureShotmeterPlugin() {
    pthread_mutex_lock(&g_plugin_mutex);
    const int32_t status = EnsureShotmeterPluginLocked();
    pthread_mutex_unlock(&g_plugin_mutex);
    return status;
}
}  // namespace

extern "C" int32_t PotMod_Shotmeter_Initialize(void) {
    return EnsureShotmeterPlugin();
}

extern "C" int32_t PotMod_Shotmeter_GetEnabled(uint32_t *out_enabled) {
    if (out_enabled == nullptr) return SHOTMETER_PLUGIN_INVALID_ARGUMENT;
    const int32_t status = EnsureShotmeterPlugin();
    if (status != SHOTMETER_PLUGIN_OK) return status;
    return g_plugin_api.get_enabled(out_enabled);
}

extern "C" int32_t PotMod_Shotmeter_SetEnabled(uint32_t enabled) {
    if (enabled > 1U) return SHOTMETER_PLUGIN_INVALID_ARGUMENT;
    const int32_t status = EnsureShotmeterPlugin();
    if (status != SHOTMETER_PLUGIN_OK) return status;

    if (enabled == 0U) {
        const int32_t close_status = g_plugin_api.close_customization();
        const int32_t disable_status = g_plugin_api.set_enabled(0U);
        return disable_status != SHOTMETER_PLUGIN_OK
            ? disable_status : close_status;
    }

    const int32_t enable_status = g_plugin_api.set_enabled(1U);
    if (enable_status != SHOTMETER_PLUGIN_OK) return enable_status;

    const int32_t open_status = g_plugin_api.open_customization();
    if (open_status != SHOTMETER_PLUGIN_OK) {
        (void)g_plugin_api.set_enabled(0U);
        return open_status;
    }
    return SHOTMETER_PLUGIN_OK;
}

extern "C" int32_t PotMod_Shotmeter_OpenCustomization(void) {
    const int32_t status = EnsureShotmeterPlugin();
    if (status != SHOTMETER_PLUGIN_OK) return status;
    return g_plugin_api.open_customization();
}

using SetFpsModeFn = int32_t (*)(uint32_t);
using GetFpsModeFn = int32_t (*)(uint32_t *);

extern "C" int32_t PotMod_Shotmeter_SetFPSMode(uint32_t mode) {
    if (mode > 2U) return SHOTMETER_PLUGIN_INVALID_ARGUMENT;
    const int32_t status = EnsureShotmeterPlugin();
    if (status != SHOTMETER_PLUGIN_OK) return status;
    dlerror();
    void *symbol = dlsym(g_plugin_handle, "shotmeter_plugin_set_fps_mode");
    const char *error = dlerror();
    if (error != nullptr || symbol == nullptr)
        return SHOTMETER_PLUGIN_UNSUPPORTED_ABI;
    return reinterpret_cast<SetFpsModeFn>(symbol)(mode);
}

extern "C" int32_t PotMod_Shotmeter_GetFPSMode(uint32_t *out_mode) {
    if (out_mode == nullptr) return SHOTMETER_PLUGIN_INVALID_ARGUMENT;
    const int32_t status = EnsureShotmeterPlugin();
    if (status != SHOTMETER_PLUGIN_OK) return status;
    dlerror();
    void *symbol = dlsym(g_plugin_handle, "shotmeter_plugin_get_fps_mode");
    const char *error = dlerror();
    if (error != nullptr || symbol == nullptr)
        return SHOTMETER_PLUGIN_UNSUPPORTED_ABI;
    return reinterpret_cast<GetFpsModeFn>(symbol)(out_mode);
}
