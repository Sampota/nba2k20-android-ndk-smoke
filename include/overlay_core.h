#ifndef SHOTMETER_OVERLAY_CORE_H
#define SHOTMETER_OVERLAY_CORE_H

#include <GLES3/gl3.h>

struct OverlayModule {
    const char *name;
    bool (*init)(void);
    void (*step)(float dt);
    void (*draw)(int width, int height);
    void (*on_result)(int result);
    int order;
    bool initialized;
    bool attempted;
};

class OverlayRegistrar {
public:
    explicit OverlayRegistrar(OverlayModule *module);
};

GLuint Overlay_MakeProgram(const char *prefix, const char *fragment_source);
void Overlay_BindQuad(void);
bool Overlay_Initialize(void);
bool Overlay_ModuleReady(const char *name);
void Overlay_Step(float dt);
void Overlay_Draw(int width, int height);
void Overlay_NotifyResult(int result);
void Overlay_SetMeterAnchor(float center_x_gl, float center_y_gl);
bool Overlay_GetMeterAnchor(float *center_x_gl, float *center_y_gl);
void Overlay_SetPlayerHeadAnchor(float center_x_gl, float center_y_gl);
bool Overlay_GetPlayerHeadAnchor(float *center_x_gl, float *center_y_gl);

#ifdef __cplusplus
extern "C" {
#endif
int Shot_Release(float progress);
void Shot_ReleaseResult(int result);
#ifdef __cplusplus
}
#endif

#endif
