/*
 * =====================================================================================
 *  shotmeter_gui.cpp : SHOTMETER GUI overlay
 * =====================================================================================
 *
 *  Renders the supplied SHOTMETER panel through the plugin's existing EGL
 *  render hook and handles taps through its existing native touch hook.
 *  This file deliberately installs no independent EGL or Android input hooks.
 *
 *  METER DESIGN choices: CLASSIC and SWORD (third slot reserved).
 *  GREEN FX choices: FLAME / GLOW, CROWN, BOTH.
 *    - Tab 1 (GREEN SFX):    3 selectable rows
 *    - Tab 2 (GREEN FX):     3 squares, slot 1 = green flame animation + "Green Flame" label
 *
 *  Tapping slot 1 in tab 0 or tab 2 always restarts the animation.
 *
 *  Build as part of libshotmeter.so; the plugin owns all hooks and visibility.
 * =====================================================================================
 */

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <android/log.h>
#include <math.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <pthread.h>
#include <stdio.h>
#include <string>
#include <atomic>
#include <vector>
#include "shotmeter_plugin_api.h"
#include "overlay_core.h"
#include "arimo_font_atlas.h"
extern "C" void Shotmeter_RequestAudioPreview(void);
extern "C" void Shotmeter_PrepareGUIRenderers(void);
extern "C" void Shotmeter_DrawHornPreview(int,int,int,int);
extern "C" void Shotmeter_DrawFlamePreview(int,int,int,int);
extern "C" void SwordMeter_DrawPreview(int,int,int,int);
extern "C" void CrownAnimation_DrawPreview(int,int,int,int);

// =====================================================================================
//  CONFIG
// =====================================================================================

static const float PANEL_W   = 440.0f;
static const float PANEL_H   = 260.0f;
static const float PANEL_MAX_W_FRAC = 0.85f;

static const float TITLE_H   = 28.0f;
static const float TABS_H    = 32.0f;
static const float STATUS_H  = 24.0f;
static const float CONTENT_H = PANEL_H - TITLE_H - TABS_H - STATUS_H;

static const float TAB_AREA_PAD_X = 8.0f;
static const float TAB_PAD_TOP    = 6.0f;
static const float TAB_HEIGHT     = 26.0f;
static const float TAB_GAP        = 2.0f;

static const float SQ_GAP   = 8.0f;
static const float SQ_SIZE  = 132.0f;
static const float SQ_PAD_X = 84.0f;
static const float SQ_PAD_Y = 22.0f;

static const float CLOSE_W   = 50.0f;
static const float CLOSE_H   = 20.0f;
static const float CLOSE_PAD = 4.0f;

struct Color { float r, g, b, a; };
#define C(R,G,B,A) Color{R,G,B,A}

static const Color C_PANEL      = C(0.045f, 0.055f, 0.067f, 1.0f);
static const Color C_TITLEBAR   = C(0.075f, 0.090f, 0.105f, 1.0f);
static const Color C_CONTENT    = C(0.035f, 0.045f, 0.055f, 1.0f);
static const Color C_TAB        = C(0.075f, 0.090f, 0.105f, 1.0f);
static const Color C_TAB_ACT    = C(0.075f, 0.145f, 0.095f, 1.0f);
static const Color C_SQUARE     = C(0.065f, 0.080f, 0.095f, 1.0f);
static const Color C_SQUARE_SEL = C(0.075f, 0.175f, 0.105f, 1.0f);
static const Color C_BORDER     = C(0.180f, 0.215f, 0.230f, 1.0f);
static const Color C_SEL_BORDER = C(0.250f, 0.950f, 0.450f, 1.0f);
static const Color C_TEXT       = C(0.930f, 0.955f, 0.940f, 1.0f);
static const Color C_TEXT_TAG   = C(0.640f, 0.710f, 0.670f, 1.0f);
static const Color C_TEXT_DIM   = C(0.510f, 0.590f, 0.550f, 1.0f);
static const Color C_GREEN      = C(0.250f, 0.950f, 0.450f, 1.0f);
static const Color C_CLOSE_H    = C(0.753f, 0.271f, 0.243f, 1.0f);
static const Color C_SHADOW     = C(0.0f, 0.0f, 0.0f, 0.55f);

// =====================================================================================
//  FONT (5x7 bitmap, each char = 7 rows, bits 4..0 = cols 0..4)
// =====================================================================================

static const uint8_t FONT_5x7[38][7] = {
    {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, // A
    {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}, // B
    {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, // C
    {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}, // D
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, // E
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}, // F
    {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}, // G
    {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}, // H
    {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}, // I
    {0x07,0x02,0x02,0x02,0x02,0x12,0x0C}, // J
    {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, // K
    {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}, // L
    {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}, // M
    {0x11,0x19,0x15,0x13,0x11,0x11,0x11}, // N
    {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, // O
    {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}, // P
    {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}, // Q
    {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}, // R
    {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, // S
    {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}, // T
    {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}, // U
    {0x11,0x11,0x11,0x11,0x11,0x0A,0x04}, // V
    {0x11,0x11,0x11,0x15,0x15,0x1B,0x11}, // W
    {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}, // X
    {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}, // Y
    {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}, // Z
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, // 0
    {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, // 1
    {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}, // 2
    {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E}, // 3
    {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, // 4
    {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}, // 5
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, // 6
    {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, // 7
    {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, // 8
    {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}, // 9
    {0,0,0,0,0,0,0},                       // space
    {0,0,0,0,0,0x0C,0x0C},                 // .
};

static constexpr float FONT_CAP_DESIGN_UNITS = 7.0f;
static constexpr int FONT_TEX_W = static_cast<int>(kArimoBoldAtlasWidth);
static constexpr int FONT_TEX_H = static_cast<int>(kArimoBoldAtlasHeight);

static const ArimoBoldGlyph* findFontGlyph(char value) {
    if (value >= 'a' && value <= 'z') value = static_cast<char>(value - 'a' + 'A');
    for (uint32_t i = 0; i < kArimoBoldGlyphCount; ++i) {
        if (kArimoBoldGlyphs[i].character == value) return &kArimoBoldGlyphs[i];
    }
    for (uint32_t i = 0; i < kArimoBoldGlyphCount; ++i) {
        if (kArimoBoldGlyphs[i].character == ' ') return &kArimoBoldGlyphs[i];
    }
    return nullptr;
}

static float measureTextDesignWidth(const char* text, float charScale) {
    if (!text) return 0.0f;
    const float glyphScale = charScale * FONT_CAP_DESIGN_UNITS /
                             static_cast<float>(kArimoBoldCapHeight);
    float width = 0.0f;
    for (const char* p = text; *p; ++p) {
        const ArimoBoldGlyph* glyph = findFontGlyph(*p);
        if (glyph) width += glyph->advance * glyphScale;
    }
    return width;
}

// =====================================================================================
//  SHADERS
// =====================================================================================

static const char* VS_QUAD = R"(
attribute vec2 aPos;
void main() { gl_Position = vec4(aPos, 0.0, 1.0); }
)";

// --- SDF rounded rect (UI elements) ---
static const char* FS_RECT = R"(
#ifdef GL_FRAGMENT_PRECISION_HIGH
precision highp float;
#else
precision mediump float;
#endif
uniform vec2  uCenter;
uniform vec2  uHalfSize;
uniform vec2  uRadiusTB;    // (top, bottom) radius in pixels
uniform vec4  uFill;
uniform vec4  uBorder;
uniform float uBorderW;
uniform vec2  uShadowOffset;
uniform float uShadowBlur;
uniform vec4  uShadowColor;

float sdRoundRect(vec2 p, vec2 hs, vec2 r) {
    float rad = p.y > 0.0 ? r.y : r.x;
    vec2 q = abs(p) - hs + rad;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - rad;
}

void main() {
    vec2 p = gl_FragCoord.xy - uCenter;
    float d = sdRoundRect(p, uHalfSize, uRadiusTB);
    float aa = 1.5;

    float sh = 0.0;
    if (uShadowBlur > 0.001) {
        float dS = sdRoundRect(p - uShadowOffset, uHalfSize, uRadiusTB);
        sh = (1.0 - smoothstep(-uShadowBlur, uShadowBlur, dS)) * uShadowColor.a;
    }

    float inside = 1.0 - smoothstep(-aa, aa, d);
    float inner  = 1.0 - smoothstep(-aa, aa, d + uBorderW);
    vec4 fillP = vec4(uFill.rgb * uFill.a, uFill.a) * inner;
    vec4 bordP = vec4(uBorder.rgb * uBorder.a, uBorder.a) * (inside - inner);
    vec4 panel = fillP + bordP;

    float shOut = sh * (1.0 - panel.a);
    vec3 outRgb = uShadowColor.rgb * shOut + panel.rgb;
    float outA  = shOut + panel.a;
    gl_FragColor = vec4(outRgb, outA);
}
)";

// --- text (5x7 font atlas) ---
static const char* FS_TEXT = R"(
#ifdef GL_FRAGMENT_PRECISION_HIGH
precision highp float;
#else
precision mediump float;
#endif
varying vec2 vUV;
varying vec4 vColor;
uniform sampler2D uFont;
void main() {
    float a = texture2D(uFont, vUV).a;
    gl_FragColor = vec4(vColor.rgb * vColor.a, vColor.a) * a;
}
)";
static const char* VS_TEXT = R"(
attribute vec2 aPos;
attribute vec2 aUV;
attribute vec4 aColor;
varying vec2 vUV;
varying vec4 vColor;
uniform vec2 uScreenSize;
void main() {
    // Text vertices are generated in surface pixels, not clip coordinates.
    // Convert the pixel-space position to OpenGL's [-1, +1] clip-space range.
    vec2 safeSize = max(uScreenSize, vec2(1.0, 1.0));
    vec2 clipPos = (aPos / safeSize) * 2.0 - 1.0;
    gl_Position = vec4(clipPos, 0.0, 1.0);
    vUV = aUV;
    vColor = aColor;
}
)";

// =====================================================================================
//  STATE// =====================================================================================
//  STATE
// =====================================================================================

struct TextVertex { float x, y, u, v, r, g, b, a; };

struct {
    EGLContext ctx = EGL_NO_CONTEXT;
    bool ok = false, es3 = false;
    GLuint vboQuad = 0, vaoQuad = 0;

    // SDF rect
    GLuint progRect = 0;
    GLint rCenter = -1, rHalfSize = -1, rRadius = -1, rFill = -1, rBorder = -1,
          rBorderW = -1, rShadowOff = -1, rShadowBlur = -1, rShadowColor = -1;

    // text
    GLuint progText = 0, texFont = 0, vboText = 0, vaoText = 0;
    GLint tFont = -1, tScreenSize = -1;
    std::vector<TextVertex> textVerts;

    // frame state
    int W = 0, H = 0;
    float panelPx = 0, panelPy = 0, panelPw = 0, panelPh = 0, scale = 1.0f;
} G;

// UI state
static struct {
    int tab = 0;                    // 0, 1, 2
    int square[3] = {-1, -1, -1};   // selected slot per tab
    int sfx = -1;                   // 0=Impact, 1=Riser, 2=Laser
    bool visible = false;
    int hoverClose = 0;
} UI;

static std::atomic<bool> g_fpsDiagnosticEnabled{false};
static std::atomic<uint32_t> g_fpsDiagnosticValue{0};
static std::atomic<int32_t> g_diagRowHitHook{-999};
static std::atomic<int32_t> g_diagCellPrimaryHook{-999};
static std::atomic<uint32_t> g_diagForcedRowHits{0};
static std::atomic<uint32_t> g_diagMiddleTaps{0};
static std::atomic<int32_t> g_diagLastOpenStatus{-999};
static std::atomic<uint32_t> g_diagGuiOpen{0};
static std::atomic<int32_t> g_diagGuiRenderStatus{0};
static pthread_mutex_t g_shotgui_mutex = PTHREAD_MUTEX_INITIALIZER;
static std::atomic<uint32_t> g_shotgui_render_count{0};
static std::atomic<int32_t> g_shotgui_render_status{0};
// Required rectangle-shader initialization failure code:
// 0=none, 1=vertex create, 2=vertex compile, 3=fragment create,
// 4=fragment compile, 5=program create, 6=program link,
// 7=ES3 source adaptation, 8=no GL_VERSION string.
static std::atomic<int32_t> g_shotgui_init_error{0};
// Render status: 0=never called, 1=hidden, 2=no EGL context,
// 3=invalid EGL display/surface, 4=surface query failed,
// 5=GL initialization failed, 6=GUI drew successfully.
#define SHOTGUI_LOG_TAG "ShotmeterGUIv92"

// Touch events are forwarded by the plugin's existing native input hook.// Touch events are forwarded by the plugin's existing native input hook.

static int base64Value(unsigned char c) {
    if (c >= 'A' && c <= 'Z') return static_cast<int>(c - 'A');
    if (c >= 'a' && c <= 'z') return static_cast<int>(c - 'a') + 26;
    if (c >= '0' && c <= '9') return static_cast<int>(c - '0') + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static bool decodeArimoAtlas(uint8_t* out, size_t capacity) {
    uint32_t accumulator = 0;
    int bits = -8;
    size_t written = 0;
    for (const unsigned char* p =
             reinterpret_cast<const unsigned char*>(kArimoBoldAtlasBase64); *p; ++p) {
        if (*p == '=') break;
        const int value = base64Value(*p);
        if (value < 0) continue;
        accumulator = (accumulator << 6U) | static_cast<uint32_t>(value);
        bits += 6;
        if (bits >= 0) {
            if (written >= capacity) return false;
            out[written++] = static_cast<uint8_t>((accumulator >> bits) & 0xffU);
            bits -= 8;
        }
    }
    return written == capacity;
}

static bool makeFontBytes(uint8_t* out) {
    const size_t pixelCount = static_cast<size_t>(FONT_TEX_W) *
                              static_cast<size_t>(FONT_TEX_H);
    std::vector<uint8_t> alpha(pixelCount, 0U);
    if (!decodeArimoAtlas(alpha.data(), alpha.size())) return false;
    for (size_t i = 0; i < pixelCount; ++i) {
        const size_t p = i * 4U;
        out[p + 0U] = 255U;
        out[p + 1U] = 255U;
        out[p + 2U] = 255U;
        out[p + 3U] = alpha[i];
    }
    return true;
}

// =====================================================================================
//  GL HELPERS
// =====================================================================================

static void replaceShaderToken(std::string &value, const char *from, const char *to) {
    const std::string needle(from), replacement(to);
    size_t position = 0;
    while ((position = value.find(needle, position)) != std::string::npos) {
        value.replace(position, needle.size(), replacement);
        position += replacement.size();
    }
}

static bool makeShaderSources(const char *vs, const char *fs, const char *prefix,
                              std::string &vertexSource, std::string &fragmentSource,
                              int *failureCode) {
    vertexSource = vs ? vs : "";
    fragmentSource.clear();
    if (prefix && prefix[0]) fragmentSource += prefix;
    fragmentSource += fs ? fs : "";
    if (G.es3) {
        std::string vertexCompat = "#version 300 es\nprecision highp float;\n";
        vertexCompat += vertexSource;
        replaceShaderToken(vertexCompat, "attribute ", "in ");
        replaceShaderToken(vertexCompat, "varying ", "out ");

        std::string fragmentCompat = "#version 300 es\n";
        fragmentCompat += fragmentSource;
        replaceShaderToken(fragmentCompat, "varying ", "in ");
        replaceShaderToken(fragmentCompat, "texture2D(", "texture(");
        replaceShaderToken(fragmentCompat, "gl_FragColor", "fragColor");
        const size_t precisionEnd = fragmentCompat.find("\n#endif\n");
        if (precisionEnd == std::string::npos) {
            if (failureCode) *failureCode = 7;
            __android_log_print(ANDROID_LOG_ERROR, SHOTGUI_LOG_TAG,
                                "GLES3 fragment shader has no precision block");
            return false;
        }
        fragmentCompat.insert(precisionEnd + 8U, "\nout vec4 fragColor;\n");
        vertexSource.swap(vertexCompat);
        fragmentSource.swap(fragmentCompat);
    }
    return true;
}

static GLuint compileShader(GLenum type, const char* const* src, int n,
                            int *failureCode = nullptr) {
    GLuint s = glCreateShader(type);
    const int createCode = type == GL_VERTEX_SHADER ? 1 : 3;
    const int compileCode = type == GL_VERTEX_SHADER ? 2 : 4;
    if (!s) {
        if (failureCode) *failureCode = createCode;
        __android_log_print(ANDROID_LOG_ERROR, SHOTGUI_LOG_TAG,
                            "glCreateShader failed type=%u", type);
        return 0;
    }
    glShaderSource(s, n, src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[768] = {};
        GLsizei written = 0;
        glGetShaderInfoLog(s, static_cast<GLsizei>(sizeof(log)), &written, log);
        if (failureCode) *failureCode = compileCode;
        __android_log_print(ANDROID_LOG_ERROR, SHOTGUI_LOG_TAG,
                            "shader compile failed type=%u: %s", type, log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

static GLuint linkProgram(const char* vs, const char* fs, const char* prefix = "",
                          int *failureCode = nullptr) {
    std::string vertexSource, fragmentSource;
    if (!makeShaderSources(vs, fs, prefix, vertexSource, fragmentSource, failureCode))
        return 0;
    const char *vsrc[1] = { vertexSource.c_str() };
    const char *fsrc[1] = { fragmentSource.c_str() };
    GLuint v = compileShader(GL_VERTEX_SHADER, vsrc, 1, failureCode);
    if (!v) return 0;
    GLuint f = compileShader(GL_FRAGMENT_SHADER, fsrc, 1, failureCode);
    if (!f) {
        glDeleteShader(v);
        return 0;
    }
    GLuint p = glCreateProgram();
    if (!p) {
        if (failureCode) *failureCode = 5;
        glDeleteShader(v);
        glDeleteShader(f);
        __android_log_print(ANDROID_LOG_ERROR, SHOTGUI_LOG_TAG,
                            "glCreateProgram failed");
        return 0;
    }
    glAttachShader(p, v);
    glAttachShader(p, f);
    glBindAttribLocation(p, 0, "aPos");
    glLinkProgram(p);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[768] = {};
        GLsizei written = 0;
        glGetProgramInfoLog(p, static_cast<GLsizei>(sizeof(log)), &written, log);
        if (failureCode) *failureCode = 6;
        __android_log_print(ANDROID_LOG_ERROR, SHOTGUI_LOG_TAG,
                            "program link failed: %s", log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

static GLuint linkTextProgramVariant(bool adaptForEs3) {
    std::string vertexSource, fragmentSource;
    if (adaptForEs3) {
        if (!makeShaderSources(VS_TEXT, FS_TEXT, "", vertexSource, fragmentSource, nullptr))
            return 0;
    } else {
        // GLES 3 drivers are also required to accept the GLSL ES 1.00 shader
        // language. Retry the exact same bitmap-font shader without the
        // source-rewrite step if a driver rejects the generated ES 3 variant.
        vertexSource = VS_TEXT;
        fragmentSource = FS_TEXT;
    }

    const char *vsrc[1] = { vertexSource.c_str() };
    const char *fsrc[1] = { fragmentSource.c_str() };
    GLuint v = compileShader(GL_VERTEX_SHADER, vsrc, 1);
    GLuint f = compileShader(GL_FRAGMENT_SHADER, fsrc, 1);
    if (!v || !f) {
        if (v) glDeleteShader(v);
        if (f) glDeleteShader(f);
        return 0;
    }

    GLuint p = glCreateProgram();
    if (!p) {
        glDeleteShader(v);
        glDeleteShader(f);
        __android_log_print(ANDROID_LOG_ERROR, SHOTGUI_LOG_TAG,
                            "glCreateProgram failed for text program");
        return 0;
    }
    glAttachShader(p, v);
    glAttachShader(p, f);
    glBindAttribLocation(p, 0, "aPos");
    glBindAttribLocation(p, 1, "aUV");
    glBindAttribLocation(p, 2, "aColor");
    glLinkProgram(p);
    glDeleteShader(v);
    glDeleteShader(f);

    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[768] = {};
        GLsizei written = 0;
        glGetProgramInfoLog(p, static_cast<GLsizei>(sizeof(log)), &written, log);
        __android_log_print(ANDROID_LOG_ERROR, SHOTGUI_LOG_TAG,
                            "text program link failed: %s", log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

static GLuint linkTextProgram() {
    GLuint program = linkTextProgramVariant(true);
    if (!program && G.es3) {
        __android_log_print(ANDROID_LOG_WARN, SHOTGUI_LOG_TAG,
                            "GLES3 text shader retrying with GLSL ES 1.00 bitmap-font source");
        program = linkTextProgramVariant(false);
    }
    return program;
}

static bool initGL() {
    const char* ver = (const char*)glGetString(GL_VERSION);
    if (!ver) {
        g_shotgui_init_error.store(8, std::memory_order_release);
        __android_log_print(ANDROID_LOG_ERROR, SHOTGUI_LOG_TAG,
                            "initGL failed: GL_VERSION is null");
        return false;
    }
    G.es3 = strstr(ver, "OpenGL ES 3") != nullptr;
    __android_log_print(ANDROID_LOG_INFO, SHOTGUI_LOG_TAG,
                        "initGL context version=%s es3=%d",
                        ver ? ver : "(null)", G.es3 ? 1 : 0);

    int rectFailure = 0;
    G.progRect = linkProgram(VS_QUAD, FS_RECT, "", &rectFailure);
    if (!G.progRect) {
        g_shotgui_init_error.store(rectFailure ? rectFailure : 7,
                                  std::memory_order_release);
        return false;
    }
    g_shotgui_init_error.store(0, std::memory_order_release);
    G.rCenter     = glGetUniformLocation(G.progRect, "uCenter");
    G.rHalfSize   = glGetUniformLocation(G.progRect, "uHalfSize");
    G.rRadius     = glGetUniformLocation(G.progRect, "uRadiusTB");
    G.rFill       = glGetUniformLocation(G.progRect, "uFill");
    G.rBorder     = glGetUniformLocation(G.progRect, "uBorder");
    G.rBorderW    = glGetUniformLocation(G.progRect, "uBorderW");
    G.rShadowOff  = glGetUniformLocation(G.progRect, "uShadowOffset");
    G.rShadowBlur = glGetUniformLocation(G.progRect, "uShadowBlur");
    G.rShadowColor= glGetUniformLocation(G.progRect, "uShadowColor");

    // The panel itself only requires the rectangle shader. Optional text and
    // animation shader failures must not hide the entire customization panel.
    G.progText = linkTextProgram();
    if (G.progText) {
        G.tFont = glGetUniformLocation(G.progText, "uFont");
        G.tScreenSize = glGetUniformLocation(G.progText, "uScreenSize");
        if (G.tFont < 0 || G.tScreenSize < 0) {
            __android_log_print(ANDROID_LOG_ERROR, SHOTGUI_LOG_TAG,
                                "Text shader missing required uniforms font=%d screen=%d",
                                G.tFont, G.tScreenSize);
            glDeleteProgram(G.progText);
            G.progText = 0;
        }
    }
    if (!G.progText) {
        __android_log_print(ANDROID_LOG_WARN, SHOTGUI_LOG_TAG,
                            "Text shader unavailable; panel draws without labels");
    }
    // shared quad
    static const float quad[8] = {-1,-1, 1,-1, -1,1, 1,1};
    glGenBuffers(1, &G.vboQuad);
    glBindBuffer(GL_ARRAY_BUFFER, G.vboQuad);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
    if (G.es3) {
        glGenVertexArrays(1, &G.vaoQuad);
        glBindVertexArray(G.vaoQuad);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
        glBindVertexArray(0);
    }

    // font texture
    uint8_t* fbytes = new uint8_t[static_cast<size_t>(FONT_TEX_W) *
                                   static_cast<size_t>(FONT_TEX_H) * 4U];
    if (!makeFontBytes(fbytes)) {
        memset(fbytes, 0, static_cast<size_t>(FONT_TEX_W) *
                           static_cast<size_t>(FONT_TEX_H) * 4U);
        __android_log_print(ANDROID_LOG_ERROR, SHOTGUI_LOG_TAG,
                            "Arimo Bold atlas decode failed");
    }
    glGenTextures(1, &G.texFont);
    glBindTexture(GL_TEXTURE_2D, G.texFont);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    // Use an explicit RGBA atlas instead of relying on RED/ALPHA swizzles;
    // this keeps glyph coverage consistent across GLES 2 and GLES 3 drivers.
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, FONT_TEX_W, FONT_TEX_H, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, fbytes);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    delete[] fbytes;

    // text VBO
    glGenBuffers(1, &G.vboText);
    if (G.es3) {
        glGenVertexArrays(1, &G.vaoText);
        glBindVertexArray(G.vaoText);
        glBindBuffer(GL_ARRAY_BUFFER, G.vboText);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(TextVertex), (void*)0);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(TextVertex), (void*)8);
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(TextVertex), (void*)16);
        glBindVertexArray(0);
    }

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    __android_log_print(ANDROID_LOG_INFO, SHOTGUI_LOG_TAG,
                        "initGL ready rect=%u text=%u",
                        G.progRect, G.progText);
    return true;
}

// =====================================================================================
//  LAYOUT & DRAW HELPERS
// =====================================================================================

static void computePanel(int W, int H) {
    float scale = (W * PANEL_MAX_W_FRAC) / PANEL_W;
    float pw = PANEL_W * scale;
    float ph = PANEL_H * scale;
    // cap by height too
    float maxByH = H * 0.85f;
    if (ph > maxByH) {
        scale *= maxByH / ph;
        pw = PANEL_W * scale;
        ph = PANEL_H * scale;
    }
    G.scale = scale;
    G.panelPw = pw; G.panelPh = ph;
    G.panelPx = (W - pw) * 0.5f;
    G.panelPy = (H - ph) * 0.5f;
}

// Design units -> pixels (top-left origin).
static void designToPx(float dx, float dy, float& px, float& py) {
    px = G.panelPx + dx * G.scale;
    py = G.panelPy + dy * G.scale;
}

// Convert a design rect to a GL pixel rect (bottom-left origin for viewport).
static void designRectToViewport(float dx, float dy, float dw, float dh,
                                 int& vx, int& vy, int& vw, int& vh) {
    float px, py;
    designToPx(dx, dy, px, py);
    // py is top-left in screen-down. GL viewport is bottom-left.
    float top = G.H - py;
    float bottom = top - dh * G.scale;
    vx = (int)floorf(px);
    vy = (int)floorf(bottom);
    vw = (int)ceilf(dw * G.scale) + 1;
    vh = (int)ceilf(dh * G.scale) + 1;
    if (vx < 0) { vw += vx; vx = 0; }
    if (vy < 0) { vh += vy; vy = 0; }
    if (vx + vw > G.W) vw = G.W - vx;
    if (vy + vh > G.H) vh = G.H - vy;
    if (vw < 1) vw = 1; if (vh < 1) vh = 1;
}

// Draw a rounded rect in design space.
static void drawRoundRect(float dx, float dy, float dw, float dh,
                          float radTop, float radBot,
                          Color fill, Color border, float borderW,
                          Color shadowColor, float shadowOffX, float shadowOffY, float shadowBlur) {
    // Center in screen pixels
    float cx, cy;
    designToPx(dx + dw * 0.5f, dy + dh * 0.5f, cx, cy);
    // Convert to GL (y up)
    float cxGL = cx;
    float cyGL = G.H - cy;
    float hw = dw * G.scale * 0.5f;
    float hh = dh * G.scale * 0.5f;
    float rt = radTop * G.scale;
    float rb = radBot * G.scale;
    float bw = borderW * G.scale;

    float margin = 2.0f + shadowBlur * G.scale;
    if (shadowBlur > 0) margin += fabsf(shadowOffX) * G.scale + fabsf(shadowOffY) * G.scale;
    int vx = (int)floorf(cxGL - hw - margin);
    int vy = (int)floorf(cyGL - hh - margin);
    int vw = (int)ceilf((hw + margin) * 2.0f) + 1;
    int vh = (int)ceilf((hh + margin) * 2.0f) + 1;
    if (vx < 0) { vw += vx; vx = 0; }
    if (vy < 0) { vh += vy; vy = 0; }
    if (vx + vw > G.W) vw = G.W - vx;
    if (vy + vh > G.H) vh = G.H - vy;
    if (vw < 1) vw = 1; if (vh < 1) vh = 1;

    glViewport(vx, vy, vw, vh);
    glUseProgram(G.progRect);
    glUniform2f(G.rCenter, cxGL, cyGL);
    glUniform2f(G.rHalfSize, hw, hh);
    glUniform2f(G.rRadius, rt, rb);
    glUniform4f(G.rFill, fill.r, fill.g, fill.b, fill.a);
    glUniform4f(G.rBorder, border.r, border.g, border.b, border.a);
    glUniform1f(G.rBorderW, bw);
    // Shadow offset in GL pixels (y up, so negate design y-down offset)
    glUniform2f(G.rShadowOff, shadowOffX * G.scale, -shadowOffY * G.scale);
    glUniform1f(G.rShadowBlur, shadowBlur * G.scale);
    glUniform4f(G.rShadowColor, shadowColor.r, shadowColor.g, shadowColor.b, shadowColor.a);

    if (G.es3) glBindVertexArray(G.vaoQuad);
    else {
        glBindBuffer(GL_ARRAY_BUFFER, G.vboQuad);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    }
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

// Add proportional Arimo Bold text to the batch. dx/dy are design-space top-left.
static void addText(float dx, float dy, float charScale, Color c, const char* str) {
    if (!str || !str[0]) return;
    float px, py;
    designToPx(dx, dy, px, py);
    const float glyphScale = charScale * G.scale * FONT_CAP_DESIGN_UNITS /
                             static_cast<float>(kArimoBoldCapHeight);
    const float capTopGL = G.H - py;
    float cursor = 0.0f;

    for (const char* current = str; *current; ++current) {
        const ArimoBoldGlyph* glyph = findFontGlyph(*current);
        if (!glyph) continue;
        if (glyph->width > 0U && glyph->height > 0U) {
            const float x0 = px + cursor + glyph->bearing_x * glyphScale;
            const float x1 = x0 + static_cast<float>(glyph->width) * glyphScale;
            const float y0 = capTopGL - glyph->top_offset * glyphScale;
            const float y1 = y0 - static_cast<float>(glyph->height) * glyphScale;
            const float u0 = static_cast<float>(glyph->x) / FONT_TEX_W;
            const float u1 = static_cast<float>(glyph->x + glyph->width) / FONT_TEX_W;
            const float v0 = static_cast<float>(glyph->y) / FONT_TEX_H;
            const float v1 = static_cast<float>(glyph->y + glyph->height) / FONT_TEX_H;

            // Two independent triangles per glyph avoid strip-joining adjacent letters.
            G.textVerts.push_back({x0, y0, u0, v0, c.r, c.g, c.b, c.a});
            G.textVerts.push_back({x1, y0, u1, v0, c.r, c.g, c.b, c.a});
            G.textVerts.push_back({x0, y1, u0, v1, c.r, c.g, c.b, c.a});
            G.textVerts.push_back({x0, y1, u0, v1, c.r, c.g, c.b, c.a});
            G.textVerts.push_back({x1, y0, u1, v0, c.r, c.g, c.b, c.a});
            G.textVerts.push_back({x1, y1, u1, v1, c.r, c.g, c.b, c.a});
        }
        cursor += glyph->advance * glyphScale;
    }
}

// Add text horizontally centered at design x using proportional glyph advances.
static void addTextCentered(float dcx, float dy, float charScale, Color c, const char* str) {
    const float totalW = measureTextDesignWidth(str, charScale);
    addText(dcx - totalW * 0.5f, dy, charScale, c, str);
}

// Add text with its center on design y (top-left y computed).
static void addTextCenteredY(float dx, float dcy, float charScale, Color c, const char* str) {
    const float totalH = FONT_CAP_DESIGN_UNITS * charScale;
    addText(dx, dcy - totalH * 0.5f, charScale, c, str);
}
static void addTextCenteredXY(float dcx, float dcy, float charScale, Color c, const char* str) {
    const float totalW = measureTextDesignWidth(str, charScale);
    const float totalH = FONT_CAP_DESIGN_UNITS * charScale;
    addText(dcx - totalW * 0.5f, dcy - totalH * 0.5f, charScale, c, str);
}

static void flushText() {
    if (!G.progText || G.tFont < 0 || G.tScreenSize < 0 ||
        G.W <= 0 || G.H <= 0 || G.textVerts.empty()) return;
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(G.progText);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, G.texFont);
    glUniform1i(G.tFont, 0);
    glUniform2f(G.tScreenSize, static_cast<GLfloat>(G.W), static_cast<GLfloat>(G.H));

    glViewport(0, 0, G.W, G.H);
    glBindBuffer(GL_ARRAY_BUFFER, G.vboText);
    glBufferData(GL_ARRAY_BUFFER, G.textVerts.size() * sizeof(TextVertex),
                 G.textVerts.data(), GL_STREAM_DRAW);

    if (G.es3) {
        glBindVertexArray(G.vaoText);
    } else {
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(TextVertex), (void*)0);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(TextVertex), (void*)8);
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(TextVertex), (void*)16);
    }
    const GLsizei vertexCount = static_cast<GLsizei>(G.textVerts.size());
    glDrawArrays(GL_TRIANGLES, 0, vertexCount);
    static std::atomic<bool> loggedFirstTextDraw{false};
    if (!loggedFirstTextDraw.exchange(true, std::memory_order_acq_rel)) {
        __android_log_print(ANDROID_LOG_INFO, SHOTGUI_LOG_TAG,
                            "Text draw submitted vertices=%d surface=%dx%d fontTex=%u",
                            vertexCount, G.W, G.H, G.texFont);
    }
    G.textVerts.clear();
}

// =====================================================================================
//  DRAW GUI// =====================================================================================
//  DRAW GUI
// =====================================================================================

static void drawGUI() {
    int W = G.W, H = G.H;
    computePanel(W, H);

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_STENCIL_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

    // Panel body (with shadow)
    drawRoundRect(0, 0, PANEL_W, PANEL_H, 4, 4,
                  C_PANEL, C_PANEL, 0,
                  C_SHADOW, 0, 14, 17);

    // Title bar
    drawRoundRect(0, 0, PANEL_W, TITLE_H, 4, 0, C_TITLEBAR, C_TITLEBAR, 0, C(0,0,0,0), 0, 0, 0);

    // Close button
    bool hoverClose = (UI.hoverClose != 0);
    Color closeFill = hoverClose ? C_CLOSE_H : C(0,0,0,0);
    drawRoundRect(PANEL_W - CLOSE_PAD - CLOSE_W, CLOSE_PAD, CLOSE_W, CLOSE_H, 3, 3,
                  closeFill, closeFill, 0, C(0,0,0,0), 0, 0, 0);

    // Tabs
    float tabCellW = (PANEL_W - 2 * TAB_AREA_PAD_X - 2 * TAB_GAP) / 3.0f;
    for (int i = 0; i < 3; i++) {
        float tx = TAB_AREA_PAD_X + i * (tabCellW + TAB_GAP);
        float ty = TITLE_H + TAB_PAD_TOP;
        bool active = (i == UI.tab);
        Color bg = active ? C_TAB_ACT : C_TAB;
        // Active tab's bottom border merges with content: draw radius 3 top, 0 bottom
        drawRoundRect(tx, ty, tabCellW, TAB_HEIGHT, 3, 0, bg, bg, 0, C(0,0,0,0), 0, 0, 0);
    }

    // Content
    drawRoundRect(0, TITLE_H + TABS_H, PANEL_W, CONTENT_H, 0, 0, C_CONTENT, C_CONTENT, 0, C(0,0,0,0), 0, 0, 0);

    // Status bar
    drawRoundRect(0, PANEL_H - STATUS_H, PANEL_W, STATUS_H, 0, 4, C_TITLEBAR, C_TITLEBAR, 0, C(0,0,0,0), 0, 0, 0);

    // Existing option boxes are the only frames. Each contains live game artwork.
    bool showSquares = (UI.tab == 0 || UI.tab == 2);
    if (showSquares) {
        for (int i = 0; i < 2; ++i) {
            const float sx = SQ_PAD_X + i * (SQ_SIZE + SQ_GAP);
            const float sy = TITLE_H + TABS_H + SQ_PAD_Y;
            const bool selected = (UI.square[UI.tab] == i);
            drawRoundRect(sx, sy, SQ_SIZE, SQ_SIZE, 3, 3,
                          selected ? C_SQUARE_SEL : C_SQUARE,
                          selected ? C_SEL_BORDER : C_BORDER, 1.0f,
                          C(0,0,0,0), 0, 0, 0);
        }
        for (int i = 0; i < 2; ++i) {
            const float sx = SQ_PAD_X + i * (SQ_SIZE + SQ_GAP);
            const float sy = TITLE_H + TABS_H + SQ_PAD_Y;
            int vx = 0, vy = 0, vw = 0, vh = 0;
            designRectToViewport(sx + 10.0f, sy + 5.0f,
                                 SQ_SIZE - 20.0f, SQ_SIZE - 31.0f,
                                 vx, vy, vw, vh);
            if (UI.tab == 0) {
                if (i == 0) Shotmeter_DrawHornPreview(vx, vy, vw, vh);
                else        SwordMeter_DrawPreview(vx, vy, vw, vh);
            } else {
                if (i == 0) Shotmeter_DrawFlamePreview(vx, vy, vw, vh);
                else        CrownAnimation_DrawPreview(vx, vy, vw, vh);
            }
        }
    }

    // ========================== TEXT ==========================
    G.textVerts.clear();

    // Title
    addTextCenteredXY(PANEL_W * 0.5f, TITLE_H * 0.5f, 2.5f, C_TEXT, "SHOTMETER");

    // Clearly labeled close control.
    addTextCenteredXY(PANEL_W - CLOSE_PAD - CLOSE_W * 0.5f,
                      CLOSE_PAD + CLOSE_H * 0.5f, 1.4f, C_TEXT, "CLOSE");

    // Tabs
    const char* tabLabels[3] = {"METER DESIGN", "GREEN SFX", "GREEN FX"};
    for (int i = 0; i < 3; i++) {
        float tx = TAB_AREA_PAD_X + i * (tabCellW + TAB_GAP);
        bool active = (i == UI.tab);
        Color col = active ? C_TEXT : C_TEXT_DIM;
        addTextCenteredXY(tx + tabCellW * 0.5f, TITLE_H + TAB_PAD_TOP + TAB_HEIGHT * 0.5f,
                          1.5f, col, tabLabels[i]);
    }

    // Labels use this GUI's original 5x7 bitmap font.
    if (showSquares) {
        const char* meterLabels[2] = {"HORN", "SWORD"};
        const char* fxLabels[2] = {"GREEN FLAME", "CROWN"};
        for (int i = 0; i < 2; ++i) {
            const float sx = SQ_PAD_X + i * (SQ_SIZE + SQ_GAP);
            const float sy = TITLE_H + TABS_H + SQ_PAD_Y;
            const float cx = sx + SQ_SIZE * 0.5f;
            const char* label = (UI.tab == 0) ? meterLabels[i] : fxLabels[i];
            const bool selected = (UI.square[UI.tab] == i);
            addTextCenteredXY(cx, sy + SQ_SIZE - 13.0f, 1.8f,
                              selected ? C_GREEN : C_TEXT_TAG, label);
        }
    }

    // SFX options (tab 1)
    if (UI.tab == 1) {
        const char* sfxLabels[3] = {"GREEN GIANT", "COMING SOON", "COMING SOON"};
        float optW = PANEL_W - 2 * 14.0f;
        float optH = 30.0f;
        float optGap = 6.0f;
        float oy = TITLE_H + TABS_H + 14.0f;
        for (int i = 0; i < 3; i++) {
            float oy_i = oy + i * (optH + optGap);
            bool sel = (UI.sfx == i);
            Color bg = sel ? C(0.149f, 0.188f, 0.165f, 1.0f) : C_SQUARE;
            Color border = sel ? C(0.278f, 0.420f, 0.337f, 1.0f) : C_BORDER;
            drawRoundRect(14.0f, oy_i, optW, optH, 3, 3, bg, border, 1.0f, C(0,0,0,0), 0, 0, 0);
            // dot indicator
            Color dotC = sel ? C_GREEN : C(0.333f, 0.333f, 0.365f, 1.0f);
            drawRoundRect(14.0f + 10.0f, oy_i + (optH - 12.0f) * 0.5f, 12, 12, 6, 6,
                          sel ? C_GREEN : C(0.09f, 0.09f, 0.10f, 1.0f), dotC, 1.0f,
                          C(0,0,0,0), 0, 0, 0);
            addText(14.0f + 30.0f, oy_i + (optH - FONT_CAP_DESIGN_UNITS * 2.0f) * 0.5f,
                    2.0f, sel ? C(0.878f, 0.910f, 0.886f, 1.0f) : C(0.784f, 0.784f, 0.808f, 1.0f),
                    sfxLabels[i]);
        }
    }

    // Status bar text
    const char* statusTexts[3] = {"METER DESIGN", "GREEN SFX", "GREEN FX"};
    const char* st = statusTexts[UI.tab];
    if (UI.tab == 1) st = "AUDIO OPTIONS";
    addTextCenteredY(10.0f, PANEL_H - STATUS_H * 0.5f, 1.5f, C_TEXT_DIM, st);
    // Version right-aligned
    float versionX = PANEL_W - 10.0f - measureTextDesignWidth("V1.0", 1.5f);
    addTextCenteredY(versionX, PANEL_H - STATUS_H * 0.5f, 1.5f, C_TEXT_DIM, "V1.0");

    flushText();
}

// =====================================================================================
//  TOUCH / API
// =====================================================================================

static void shotgui_sync_selections_locked() {
    const int32_t design = shotmeter_plugin_get_selection(SHOTMETER_PLUGIN_CATEGORY_DESIGN);
    const int32_t audio = shotmeter_plugin_get_selection(SHOTMETER_PLUGIN_CATEGORY_AUDIO);
    const int32_t green = shotmeter_plugin_get_selection(SHOTMETER_PLUGIN_CATEGORY_GREEN_ANIMATION);
    UI.square[0] = (design >= 0 && design <= 1) ? design : 0;
    UI.square[1] = -1;
    UI.square[2] = (green >= 0 && green <= 1) ? green : 0;
    UI.sfx = (audio >= 0 && audio <= 2) ? audio : 0;
}

static bool hitDesign(float dx, float dy, float rx, float ry, float rw, float rh) {
    return dx >= rx && dx <= rx + rw && dy >= ry && dy <= ry + rh;
}

static void shotgui_on_tap_locked(float screenX, float screenY) {
    if (!UI.visible) return;
    if (G.scale <= 0) return;
    float dx = (screenX - G.panelPx) / G.scale;
    float dy = (screenY - G.panelPy) / G.scale;
    if (dx < 0 || dx > PANEL_W || dy < 0 || dy > PANEL_H) return;

    // Close button
    if (hitDesign(dx, dy, PANEL_W - CLOSE_PAD - CLOSE_W, CLOSE_PAD, CLOSE_W, CLOSE_H)) {
        UI.visible = false;
        return;
    }

    // Tabs
    if (dy >= TITLE_H + TAB_PAD_TOP && dy <= TITLE_H + TAB_PAD_TOP + TAB_HEIGHT) {
        float tabCellW = (PANEL_W - 2 * TAB_AREA_PAD_X - 2 * TAB_GAP) / 3.0f;
        for (int i = 0; i < 3; i++) {
            float tx = TAB_AREA_PAD_X + i * (tabCellW + TAB_GAP);
            if (dx >= tx && dx <= tx + tabCellW) {
                UI.tab = i;
                return;
            }
        }
    }

    // Design and green-effect choices are persisted by the plugin API.
    if (UI.tab == 0 || UI.tab == 2) {
        float sy = TITLE_H + TABS_H + SQ_PAD_Y;
        for (int i = 0; i < 2; i++) {
            float sx = SQ_PAD_X + i * (SQ_SIZE + SQ_GAP);
            if (!hitDesign(dx, dy, sx, sy, SQ_SIZE, SQ_SIZE)) continue;
            if (UI.tab == 0) {
                if (shotmeter_plugin_set_selection(SHOTMETER_PLUGIN_CATEGORY_DESIGN,
                                                   static_cast<uint32_t>(i)) != SHOTMETER_PLUGIN_OK)
                    return;
                UI.square[0] = i;
            } else {
                if (shotmeter_plugin_set_selection(SHOTMETER_PLUGIN_CATEGORY_GREEN_ANIMATION,
                                                   static_cast<uint32_t>(i)) != SHOTMETER_PLUGIN_OK)
                    return;
                UI.square[2] = i;
            }
            return;
        }
    }

    // SFX options
    if (UI.tab == 1) {
        float optW = PANEL_W - 2 * 14.0f;
        float optH = 30.0f, optGap = 6.0f;
        float oy = TITLE_H + TABS_H + 14.0f;
        for (int i = 0; i < 3; i++) {
            float oy_i = oy + i * (optH + optGap);
            if (hitDesign(dx, dy, 14.0f, oy_i, optW, optH)) {
                if (i == 0 &&
                    shotmeter_plugin_set_selection(SHOTMETER_PLUGIN_CATEGORY_AUDIO, 0U) == SHOTMETER_PLUGIN_OK)
                    UI.sfx = 0;
                return;
            }
        }
    }
}

extern "C" void ShotGUI_OnTap(float screenX, float screenY) {
    pthread_mutex_lock(&g_shotgui_mutex);
    shotgui_on_tap_locked(screenX, screenY);
    pthread_mutex_unlock(&g_shotgui_mutex);
}

extern "C" void ShotGUI_SetVisible(bool v) {
    pthread_mutex_lock(&g_shotgui_mutex);
    if (v) shotgui_sync_selections_locked();
    UI.visible = v;
    pthread_mutex_unlock(&g_shotgui_mutex);
}
extern "C" void ShotGUI_SelectTab(int i) {
    if (i < 0 || i >= 3) return;
    pthread_mutex_lock(&g_shotgui_mutex);
    UI.tab = i;
    pthread_mutex_unlock(&g_shotgui_mutex);
}
extern "C" void ShotGUI_PlayHorn() {
    pthread_mutex_lock(&g_shotgui_mutex);
    UI.tab = 0; UI.square[0] = 0;
    pthread_mutex_unlock(&g_shotgui_mutex);
}
extern "C" void ShotGUI_PlayFlame() {
    pthread_mutex_lock(&g_shotgui_mutex);
    UI.tab = 2; UI.square[2] = 0;
    pthread_mutex_unlock(&g_shotgui_mutex);
}
extern "C" bool ShotGUI_IsVisible() {
    pthread_mutex_lock(&g_shotgui_mutex);
    const bool visible = UI.visible;
    pthread_mutex_unlock(&g_shotgui_mutex);
    return visible;
}

extern "C" bool ShotGUI_ContainsPoint(float screenX, float screenY,
                                       int32_t surfaceWidth, int32_t surfaceHeight) {
    pthread_mutex_lock(&g_shotgui_mutex);
    if (!UI.visible || !G.ok || surfaceWidth <= 0 || surfaceHeight <= 0 ||
        G.W != surfaceWidth || G.H != surfaceHeight) {
        pthread_mutex_unlock(&g_shotgui_mutex);
        return false;
    }

    float scale = (static_cast<float>(surfaceWidth) * PANEL_MAX_W_FRAC) / PANEL_W;
    float panelHeight = PANEL_H * scale;
    const float maxByHeight = static_cast<float>(surfaceHeight) * 0.85f;
    if (panelHeight > maxByHeight)
        scale *= maxByHeight / panelHeight;
    const float panelWidth = PANEL_W * scale;
    panelHeight = PANEL_H * scale;
    const float left = (static_cast<float>(surfaceWidth) - panelWidth) * 0.5f;
    const float top = (static_cast<float>(surfaceHeight) - panelHeight) * 0.5f;
    const bool inside = screenX >= left && screenX <= left + panelWidth &&
                        screenY >= top && screenY <= top + panelHeight;
    pthread_mutex_unlock(&g_shotgui_mutex);
    return inside;
}

extern "C" int32_t ShotGUI_GetRenderStatus(void) {
    return g_shotgui_render_status.load(std::memory_order_acquire);
}

extern "C" int32_t ShotGUI_GetInitError(void) {
    return g_shotgui_init_error.load(std::memory_order_acquire);
}

extern "C" uint32_t ShotGUI_GetRenderCount(void) {
    return g_shotgui_render_count.load(std::memory_order_acquire);
}

extern "C" void ShotGUI_SetFpsDiagnostic(bool enabled, uint32_t fps) {
    g_fpsDiagnosticValue.store(fps, std::memory_order_release);
    g_fpsDiagnosticEnabled.store(enabled, std::memory_order_release);
}

extern "C" void ShotGUI_SetRuntimeDiagnostics(int32_t rowHitHook,
                                               int32_t cellPrimaryHook,
                                               uint32_t forcedRowHits,
                                               uint32_t middleTaps,
                                               int32_t lastOpenStatus,
                                               uint32_t guiOpen,
                                               int32_t guiRenderStatus) {
    g_diagRowHitHook.store(rowHitHook, std::memory_order_release);
    g_diagCellPrimaryHook.store(cellPrimaryHook, std::memory_order_release);
    g_diagForcedRowHits.store(forcedRowHits, std::memory_order_release);
    g_diagMiddleTaps.store(middleTaps, std::memory_order_release);
    g_diagLastOpenStatus.store(lastOpenStatus, std::memory_order_release);
    g_diagGuiOpen.store(guiOpen, std::memory_order_release);
    g_diagGuiRenderStatus.store(guiRenderStatus, std::memory_order_release);
}

static const char *diagHookState(int32_t code) {
    if (code == -999) return "WAIT";
    return code == 0 ? "OK" : "FAIL";
}

static void drawFpsDiagnosticHud(void) {
    const float oldPanelPx = G.panelPx, oldPanelPy = G.panelPy, oldScale = G.scale;
    G.panelPx = 10.0f;
    G.panelPy = 10.0f;
    G.scale = 1.0f;

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_STENCIL_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    drawRoundRect(0.0f, 0.0f, 360.0f, 104.0f, 5.0f, 5.0f,
                  C_PANEL, C_GREEN, 1.0f, C(0,0,0,0), 0, 0, 0);
    G.textVerts.clear();
    char line[48];
    snprintf(line, sizeof(line), "FPS %u",
             g_fpsDiagnosticValue.load(std::memory_order_acquire));
    addText(10.0f, 8.0f, 1.2f, C_TEXT, line);

    snprintf(line, sizeof(line), "ROW HOOK %s",
             diagHookState(g_diagRowHitHook.load(std::memory_order_acquire)));
    addText(10.0f, 27.0f, 1.0f, C_TEXT, line);

    snprintf(line, sizeof(line), "CELL HOOK %s",
             diagHookState(g_diagCellPrimaryHook.load(std::memory_order_acquire)));
    addText(10.0f, 43.0f, 1.0f, C_TEXT, line);

    snprintf(line, sizeof(line), "HITS %u TAP %u",
             g_diagForcedRowHits.load(std::memory_order_acquire),
             g_diagMiddleTaps.load(std::memory_order_acquire));
    addText(10.0f, 59.0f, 1.0f, C_TEXT, line);

    const uint32_t isOpen = g_diagGuiOpen.load(std::memory_order_acquire);
    const int32_t openStatus = g_diagLastOpenStatus.load(std::memory_order_acquire);
    const int32_t renderStatus = g_diagGuiRenderStatus.load(std::memory_order_acquire);
    snprintf(line, sizeof(line), "GUI %s STATUS %d RENDER %d",
             isOpen ? "OPEN" : "CLOSED", openStatus, renderStatus);
    addText(10.0f, 75.0f, 1.0f, C_TEXT, line);
    flushText();

    G.panelPx = oldPanelPx;
    G.panelPy = oldPanelPy;
    G.scale = oldScale;
}

// Render the supplied GUI through the shotmeter plugin's already-installed
// eglSwapBuffers hook. No second EGL hook or constructor is installed.
extern "C" void ShotGUI_Render(EGLDisplay dpy, EGLSurface surf) {
    pthread_mutex_lock(&g_shotgui_mutex);
    const bool showFpsDiagnostic =
        g_fpsDiagnosticEnabled.load(std::memory_order_acquire);
    if (!UI.visible && !showFpsDiagnostic) {
        g_shotgui_render_status.store(1, std::memory_order_release);
        pthread_mutex_unlock(&g_shotgui_mutex);
        return;
    }
    if (eglGetCurrentContext() == EGL_NO_CONTEXT) {
        g_shotgui_render_status.store(2, std::memory_order_release);
        pthread_mutex_unlock(&g_shotgui_mutex);
        return;
    }
    // eglSwapBuffers already supplies its target surface. Do not reject it
    // because eglGetCurrentSurface(EGL_DRAW) differs on a multi-surface engine.
    if (dpy == EGL_NO_DISPLAY || surf == EGL_NO_SURFACE) {
        g_shotgui_render_status.store(3, std::memory_order_release);
        pthread_mutex_unlock(&g_shotgui_mutex);
        return;
    }

    EGLint cw = 0, ch = 0;
    if (eglQuerySurface(dpy, surf, EGL_WIDTH, &cw) != EGL_TRUE ||
        eglQuerySurface(dpy, surf, EGL_HEIGHT, &ch) != EGL_TRUE ||
        cw <= 0 || ch <= 0) {
        g_shotgui_render_status.store(4, std::memory_order_release);
        pthread_mutex_unlock(&g_shotgui_mutex);
        return;
    }

    // Save the game GL state before first-time GUI resource creation as well
    // as before drawing. Restore each state we modify, including texture unit 0.
    GLint oldProgram = 0, oldViewport[4] = {0,0,0,0}, oldArrayBuffer = 0;
    GLint oldVao = 0, oldActiveTexture = GL_TEXTURE0, oldTexture0 = 0;
    GLint oldSrcRgb = GL_ONE, oldDstRgb = GL_ZERO, oldSrcA = GL_ONE, oldDstA = GL_ZERO;
    GLint oldEqRgb = GL_FUNC_ADD, oldEqA = GL_FUNC_ADD, oldUnpack = 4;
    glGetIntegerv(GL_CURRENT_PROGRAM, &oldProgram);
    glGetIntegerv(GL_VIEWPORT, oldViewport);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &oldArrayBuffer);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &oldActiveTexture);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &oldTexture0);
    glActiveTexture((GLenum)oldActiveTexture);
    glGetIntegerv(GL_BLEND_SRC_RGB, &oldSrcRgb);
    glGetIntegerv(GL_BLEND_DST_RGB, &oldDstRgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &oldSrcA);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &oldDstA);
    glGetIntegerv(GL_BLEND_EQUATION_RGB, &oldEqRgb);
    glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &oldEqA);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &oldUnpack);

    const bool es3Now = []() {
        const char *version = (const char *)glGetString(GL_VERSION);
        return version && strstr(version, "OpenGL ES 3") != nullptr;
    }();
    if (es3Now) glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &oldVao);

    const GLboolean wasBlend = glIsEnabled(GL_BLEND);
    const GLboolean wasDepth = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean wasScissor = glIsEnabled(GL_SCISSOR_TEST);
    const GLboolean wasCull = glIsEnabled(GL_CULL_FACE);
    const GLboolean wasStencil = glIsEnabled(GL_STENCIL_TEST);

    EGLContext ctx = eglGetCurrentContext();
    if (ctx != G.ctx) {
        G.ctx = ctx;
        G.W = 0;
        G.H = 0;
        G.ok = initGL();
    } else if (!G.ok) {
        static unsigned retryFrames = 0;
        if ((++retryFrames % 60U) == 0U) G.ok = initGL();
    }

    if (G.ok) {
        G.W = cw;
        G.H = ch;
        if (UI.visible) {
            Shotmeter_PrepareGUIRenderers();
            (void)Overlay_Initialize();
            drawGUI();
        }
        if (showFpsDiagnostic) drawFpsDiagnosticHud();
        g_shotgui_render_count.fetch_add(1, std::memory_order_relaxed);
        g_shotgui_render_status.store(6, std::memory_order_release);
    } else {
        g_shotgui_render_status.store(5, std::memory_order_release);
    }

    if (es3Now) glBindVertexArray((GLuint)oldVao);
    glBindBuffer(GL_ARRAY_BUFFER, (GLuint)oldArrayBuffer);
    glUseProgram((GLuint)oldProgram);
    glViewport(oldViewport[0], oldViewport[1], oldViewport[2], oldViewport[3]);
    glBlendEquationSeparate((GLenum)oldEqRgb, (GLenum)oldEqA);
    glBlendFuncSeparate((GLenum)oldSrcRgb, (GLenum)oldDstRgb,
                        (GLenum)oldSrcA, (GLenum)oldDstA);
    glPixelStorei(GL_UNPACK_ALIGNMENT, oldUnpack);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, (GLuint)oldTexture0);
    glActiveTexture((GLenum)oldActiveTexture);
    if (wasBlend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
    if (wasDepth) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    if (wasScissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
    if (wasCull) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
    if (wasStencil) glEnable(GL_STENCIL_TEST); else glDisable(GL_STENCIL_TEST);
    pthread_mutex_unlock(&g_shotgui_mutex);
}

