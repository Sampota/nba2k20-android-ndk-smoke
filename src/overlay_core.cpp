#include "overlay_core.h"
#include "horn_common.h"

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <android/log.h>
#include <string.h>
#include <cmath>
#include <string>

#define OVERLAY_LOG_TAG "ShotmeterOverlayCore"
#define OLOGE(...) __android_log_print(ANDROID_LOG_ERROR, OVERLAY_LOG_TAG, __VA_ARGS__)

namespace {
constexpr unsigned kMaxModules = 12;
OverlayModule *g_modules[kMaxModules]{};
unsigned g_module_count = 0;
EGLContext g_context = EGL_NO_CONTEXT;
GLuint g_quad_vbo = 0;
GLuint g_quad_vao = 0;
bool g_quad_ready = false;
float g_meter_anchor_x = 0.0f;
float g_meter_anchor_y = 0.0f;
bool g_meter_anchor_valid = false;
float g_player_head_x = 0.0f;
float g_player_head_y = 0.0f;
bool g_player_head_valid = false;

const char *kVertexSource =
    "attribute vec2 aPos;\n"
    "void main() { gl_Position = vec4(aPos, 0.0, 1.0); }\n";

GLuint compile_shader(GLenum type, const char *prefix, const char *source) {
    const GLuint shader = glCreateShader(type);
    if (!shader) return 0;
    if (type == GL_FRAGMENT_SHADER && prefix && prefix[0]) {
        const GLchar *parts[] = {prefix, source};
        glShaderSource(shader, 2, parts, nullptr);
    } else {
        const GLchar *part = source;
        glShaderSource(shader, 1, &part, nullptr);
    }
    glCompileShader(shader);
    GLint ok = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (ok == GL_TRUE) return shader;
    GLint length = 0;
    glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
    if (length > 1) {
        char log[2048]{};
        glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
        OLOGE("Shader compile failed: %s", log);
    } else {
        OLOGE("Shader compile failed (no log)");
    }
    glDeleteShader(shader);
    return 0;
}

void replace_all(std::string &value, const char *from, const char *to) {
    if (!from || !to || !from[0]) return;
    const std::string needle(from);
    const std::string replacement(to);
    size_t position = 0;
    while ((position = value.find(needle, position)) != std::string::npos) {
        value.replace(position, needle.size(), replacement);
        position += replacement.size();
    }
}

void register_module(OverlayModule *module) {
    if (!module || !module->name || !module->init || !module->step || !module->draw)
        return;
    for (unsigned i = 0; i < g_module_count; ++i)
        if (g_modules[i] == module) return;
    if (g_module_count >= kMaxModules) {
        OLOGE("Module registry full; skipping %s", module->name);
        return;
    }
    g_modules[g_module_count++] = module;
}

bool create_quad(void) {
    if (g_quad_ready) return true;
    GLint old_vao = 0, old_buffer = 0;
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &old_vao);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &old_buffer);
    const GLfloat vertices[] = {-1.0f,-1.0f, 1.0f,-1.0f, -1.0f,1.0f, 1.0f,1.0f};
    glGenVertexArrays(1, &g_quad_vao);
    glGenBuffers(1, &g_quad_vbo);
    if (!g_quad_vao || !g_quad_vbo) {
        glBindVertexArray(static_cast<GLuint>(old_vao));
        glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(old_buffer));
        return false;
    }
    glBindVertexArray(g_quad_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_quad_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(GLfloat), nullptr);
    glBindVertexArray(static_cast<GLuint>(old_vao));
    glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(old_buffer));
    g_quad_ready = glGetError() == GL_NO_ERROR;
    return g_quad_ready;
}

void sort_modules(void) {
    for (unsigned i = 1; i < g_module_count; ++i) {
        OverlayModule *value = g_modules[i];
        unsigned j = i;
        while (j > 0 && g_modules[j - 1]->order > value->order) {
            g_modules[j] = g_modules[j - 1];
            --j;
        }
        g_modules[j] = value;
    }
}
} // namespace

OverlayRegistrar::OverlayRegistrar(OverlayModule *module) {
    register_module(module);
}

GLuint Overlay_MakeProgram(const char *prefix, const char *fragment_source) {
    if (!fragment_source) return 0;

    const GLubyte *version_bytes = glGetString(GL_VERSION);
    const char *version = reinterpret_cast<const char *>(version_bytes);
    const bool es3 = version && strstr(version, "OpenGL ES 3") != nullptr;

    std::string vertex_source = kVertexSource;
    std::string fragment_source_compat(fragment_source);
    if (prefix && prefix[0]) fragment_source_compat.insert(0, prefix);

    if (es3) {
        vertex_source =
            "#version 300 es\n"
            "precision highp float;\n"
            "in vec2 aPos;\n"
            "void main() { gl_Position = vec4(aPos, 0.0, 1.0); }\n";

        fragment_source_compat.insert(0, "#version 300 es\n");
        replace_all(fragment_source_compat, "texture2D(", "texture(");
        replace_all(fragment_source_compat, "gl_FragColor", "fragColor");
        const size_t precision_end = fragment_source_compat.find("\n#endif\n");
        if (precision_end == std::string::npos) {
            OLOGE("GLES3 fragment shader lacks the expected precision block");
            return 0;
        }
        fragment_source_compat.insert(precision_end + 8U, "\nout vec4 fragColor;\n");
    }

    const GLuint vs = compile_shader(GL_VERTEX_SHADER, nullptr, vertex_source.c_str());
    if (!vs) return 0;
    const GLuint fs = compile_shader(GL_FRAGMENT_SHADER, nullptr, fragment_source_compat.c_str());
    if (!fs) {
        glDeleteShader(vs);
        return 0;
    }
    const GLuint program = glCreateProgram();
    if (!program) {
        glDeleteShader(vs);
        glDeleteShader(fs);
        return 0;
    }
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    glBindAttribLocation(program, 0, "aPos");
    glLinkProgram(program);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint linked = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (linked == GL_TRUE) return program;
    GLint length = 0;
    glGetProgramiv(program, GL_INFO_LOG_LENGTH, &length);
    if (length > 1) {
        char log[2048]{};
        glGetProgramInfoLog(program, sizeof(log), nullptr, log);
        OLOGE("Program link failed: %s", log);
    } else {
        OLOGE("Program link failed (no log)");
    }
    glDeleteProgram(program);
    return 0;
}

void Overlay_BindQuad(void) {
    if (!g_quad_ready) return;
    glBindVertexArray(g_quad_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_quad_vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(GLfloat), nullptr);
}

bool Overlay_Initialize(void) {
    const EGLContext current = eglGetCurrentContext();
    if (current == EGL_NO_CONTEXT) return false;
    if (current != g_context) {
        g_context = current;
        g_quad_vbo = 0;
        g_quad_vao = 0;
        g_quad_ready = false;
        for (unsigned i = 0; i < g_module_count; ++i) {
            g_modules[i]->initialized = false;
            g_modules[i]->attempted = false;
        }
    }
    if (!create_quad()) return false;
    sort_modules();
    for (unsigned i = 0; i < g_module_count; ++i) {
        OverlayModule *module = g_modules[i];
        if (!module->attempted) {
            module->attempted = true;
            module->initialized = module->init();
            if (!module->initialized)
                OLOGE("Overlay module initialization failed: %s", module->name);
        }
    }
    return true;
}

bool Overlay_ModuleReady(const char *name) {
    if (!name) return false;
    for (unsigned i = 0; i < g_module_count; ++i)
        if (strcmp(g_modules[i]->name, name) == 0)
            return g_modules[i]->initialized;
    return false;
}

void Overlay_Step(float dt) {
    for (unsigned i = 0; i < g_module_count; ++i) {
        OverlayModule *module = g_modules[i];
        if (module->initialized) module->step(dt);
    }
}

void Overlay_Draw(int width, int height) {
    if (!Overlay_Initialize() || width <= 0 || height <= 0) return;
    GLint old_program = 0, old_viewport[4]{}, old_array_buffer = 0, old_vao = 0;
    GLint old_src_rgb = GL_ONE, old_dst_rgb = GL_ZERO, old_src_alpha = GL_ONE, old_dst_alpha = GL_ZERO;
    GLint old_eq_rgb = GL_FUNC_ADD, old_eq_alpha = GL_FUNC_ADD;
    glGetIntegerv(GL_CURRENT_PROGRAM, &old_program);
    glGetIntegerv(GL_VIEWPORT, old_viewport);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &old_array_buffer);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &old_vao);
    glGetIntegerv(GL_BLEND_SRC_RGB, &old_src_rgb);
    glGetIntegerv(GL_BLEND_DST_RGB, &old_dst_rgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &old_src_alpha);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &old_dst_alpha);
    glGetIntegerv(GL_BLEND_EQUATION_RGB, &old_eq_rgb);
    glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &old_eq_alpha);
    const GLboolean was_blend = glIsEnabled(GL_BLEND);
    const GLboolean was_depth = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean was_scissor = glIsEnabled(GL_SCISSOR_TEST);
    const GLboolean was_cull = glIsEnabled(GL_CULL_FACE);
    const GLboolean was_stencil = glIsEnabled(GL_STENCIL_TEST);

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_STENCIL_TEST);
    glEnable(GL_BLEND);
    glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    for (unsigned i = 0; i < g_module_count; ++i) {
        OverlayModule *module = g_modules[i];
        if (module->initialized) module->draw(width, height);
    }

    glBindVertexArray(static_cast<GLuint>(old_vao));
    glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(old_array_buffer));
    glUseProgram(static_cast<GLuint>(old_program));
    glViewport(old_viewport[0], old_viewport[1], old_viewport[2], old_viewport[3]);
    glBlendEquationSeparate(static_cast<GLenum>(old_eq_rgb), static_cast<GLenum>(old_eq_alpha));
    glBlendFuncSeparate(static_cast<GLenum>(old_src_rgb), static_cast<GLenum>(old_dst_rgb),
                        static_cast<GLenum>(old_src_alpha), static_cast<GLenum>(old_dst_alpha));
    if (was_blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
    if (was_depth) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    if (was_scissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
    if (was_cull) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
    if (was_stencil) glEnable(GL_STENCIL_TEST); else glDisable(GL_STENCIL_TEST);
}

void Overlay_NotifyResult(int result) {
    if (result < HORN_VERY_EARLY || result > HORN_VERY_LATE) return;
    for (unsigned i = 0; i < g_module_count; ++i) {
        OverlayModule *module = g_modules[i];
        if (module->initialized && module->on_result) module->on_result(result);
    }
}

extern "C" int Shot_Release(float progress) {
    const int result = classify(progress);
    Overlay_NotifyResult(result);
    return result;
}

extern "C" void Shot_ReleaseResult(int result) {
    Overlay_NotifyResult(result);
}

void Overlay_SetMeterAnchor(float center_x_gl, float center_y_gl) {
    if (!std::isfinite(center_x_gl) || !std::isfinite(center_y_gl)) {
        g_meter_anchor_valid = false;
        return;
    }
    g_meter_anchor_x = center_x_gl;
    g_meter_anchor_y = center_y_gl;
    g_meter_anchor_valid = true;
}

bool Overlay_GetMeterAnchor(float *center_x_gl, float *center_y_gl) {
    if (!g_meter_anchor_valid || !center_x_gl || !center_y_gl) return false;
    *center_x_gl = g_meter_anchor_x;
    *center_y_gl = g_meter_anchor_y;
    return true;
}

void Overlay_SetPlayerHeadAnchor(float center_x_gl, float center_y_gl) {
    if (!std::isfinite(center_x_gl) || !std::isfinite(center_y_gl)) {
        g_player_head_valid = false;
        return;
    }
    g_player_head_x = center_x_gl;
    g_player_head_y = center_y_gl;
    g_player_head_valid = true;
}

bool Overlay_GetPlayerHeadAnchor(float *center_x_gl, float *center_y_gl) {
    if (!g_player_head_valid || !center_x_gl || !center_y_gl) return false;
    *center_x_gl = g_player_head_x;
    *center_y_gl = g_player_head_y;
    return true;
}
