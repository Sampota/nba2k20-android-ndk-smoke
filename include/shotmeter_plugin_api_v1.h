#ifndef SHOTMETER_PLUGIN_API_V1_H
#define SHOTMETER_PLUGIN_API_V1_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SHOTMETER_PLUGIN_ABI_V1 0x00010000u

#ifndef SHOTMETER_PLUGIN_OK
#define SHOTMETER_PLUGIN_OK 0
#endif
#define SHOTMETER_PLUGIN_NOT_READY          1
#define SHOTMETER_PLUGIN_INVALID_ARGUMENT  -1
#define SHOTMETER_PLUGIN_UNSUPPORTED_ABI   -2
#define SHOTMETER_PLUGIN_INTERNAL_ERROR    -3

/* Stable C ABI. The main library owns menu presentation and navigation.
 * The plugin owns shotmeter rendering, settings, and customization UI. */
typedef struct ShotmeterPluginApiV1 {
    uint32_t abi_version;
    uint32_t struct_size;
    int32_t (*initialize)(void);
    int32_t (*set_enabled)(uint32_t enabled);
    int32_t (*get_enabled)(uint32_t *out_enabled);
    int32_t (*open_customization)(void);
    int32_t (*close_customization)(void);
    int32_t (*get_customization_open)(uint32_t *out_open);
} ShotmeterPluginApiV1;

int32_t Shotmeter_GetApi(uint32_t requested_abi,
                         ShotmeterPluginApiV1 *out_api,
                         uint32_t out_api_size);

#ifdef __cplusplus
}
#endif

#endif
