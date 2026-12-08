#ifndef POT_MOD_SHOTMETER_LOADER_H
#define POT_MOD_SHOTMETER_LOADER_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
int32_t PotMod_Shotmeter_Initialize(void);
int32_t PotMod_Shotmeter_GetEnabled(uint32_t *out_enabled);
int32_t PotMod_Shotmeter_SetEnabled(uint32_t enabled);
int32_t PotMod_Shotmeter_OpenCustomization(void);
int32_t PotMod_Shotmeter_SetFPSMode(uint32_t mode);
int32_t PotMod_Shotmeter_GetFPSMode(uint32_t *out_mode);
#ifdef __cplusplus
}
#endif
#endif
