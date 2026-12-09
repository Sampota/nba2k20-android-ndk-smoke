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
static const Color C_TEXT_NUM   = C(0.870f, 0.920f, 0.885f, 1.0f);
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

static int charIndex(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a';
    if (c >= '0' && c <= '9') return 26 + c - '0';
    if (c == ' ') return 36;
    if (c == '.') return 37;
    return 36;
}

static const int FONT_W = 5, FONT_H = 7, FONT_CELL = 6;
static const int FONT_TEX_W = 38 * FONT_CELL;  // 228
static const int FONT_TEX_H = FONT_H;          // 7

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
void main() {
    gl_Position = vec4(aPos, 0.0, 1.0);
    vUV = aUV;
    vColor = aColor;
}
)";

// --- horn meter (from horn_meter.cpp) ---
static const char* FS_HORN = R"(
#ifdef GL_FRAGMENT_PRECISION_HIGH
precision highp float;
#else
precision mediump float;
#endif
uniform vec2  uOrigin;
uniform vec2  uDirFill, uDirCap;
uniform vec3  uTint;
uniform float uScale, uFill, uPulse, uFlash, uAlpha;

const vec2  OUT_C = vec2(50.0, 143.0);  const float OUT_R = 136.0;
const vec2  IN_C  = vec2(-3.0, 170.0);  const float IN_R  = 147.0;
const vec2  CUT_P = vec2(98.0, 67.0);
const vec2  CUT_N = vec2(-0.823, -0.57);

float W;
float cov(float x)  { return 1.0 - smoothstep(-W, W, x); }
float dOuter(vec2 p){ return length(p - OUT_C) - OUT_R; }
float dInner(vec2 p){ return IN_R - length(p - IN_C); }
float dCut(vec2 p)  { return dot(p - CUT_P, CUT_N); }
float horn(vec2 p)  { return max(max(dOuter(p), dInner(p)), dCut(p)); }

void main() {
    W = 0.8 / uScale;
    vec2 p = (gl_FragCoord.xy - uOrigin) / uScale;
    p.y = 319.0 - p.y;
    vec2 c = vec2(123.5, 159.5);
    p = c + (p - c) / (1.0 + 0.12 * uPulse);

    float d = horn(p);
    if (d > 20.0) { gl_FragColor = vec4(0.0); return; }

    float a    = cov(d);
    float body = cov(d + 3.0);

    vec3 ink = vec3(0.04);
    vec3 col = mix(ink, mix(vec3(0.20), uTint, uFlash), body);

    vec2  v  = p - OUT_C;
    float fm = cov(-(uDirFill.x * v.y - uDirFill.y * v.x));
    col = mix(col, mix(vec3(1.0), uTint, uFlash), fm * body * step(0.001, uFill));

    float cap = cov(uDirCap.x * v.y - uDirCap.y * v.x) * body;
    col = mix(col, mix(vec3(0.25, 0.90, 0.20), uTint, uFlash), cap);

    float al = a * uAlpha;
    gl_FragColor = vec4(col * a * uAlpha, al);
}
)";

// --- green flame (from green_flame.cpp, simplified) ---
static const char* FS_FLAME = R"(
#ifdef GL_FRAGMENT_PRECISION_HIGH
precision highp float;
#else
precision mediump float;
#endif
uniform sampler2D uNoise;
uniform vec2  uOrigin;
uniform float uPx;
uniform float uTime, uPower, uFlash, uAlpha;

float tx(vec2 p) { return texture2D(uNoise, p).a; }
float hash(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

void main() {
    const float BASE = 0.20;
    vec2  p = (gl_FragCoord.xy - uOrigin) / uPx;
    float HF = 0.40 + 0.16 * uPower;
    float h  = (p.y - BASE) / HF;
    float t  = uTime;
    float strobe = uFlash * (0.65 + 0.35 * sin(t * 40.0));
    float flick  = 0.94 + 0.06 * sin(t * 13.0) + 0.04 * sin(t * 23.0 + 1.3);
    float wmax   = 0.20 * (0.85 + 0.15 * uPower) * flick;

    float edgeD = min(min(0.5 - abs(p.x), p.y), 1.0 - p.y);
    float win   = smoothstep(0.0, 0.25, edgeD);
    float g = exp(-length(vec2(p.x * 2.0, (p.y - BASE - 0.12) * 1.3)) * 4.2)
              * (0.16 + 0.28 * uPower + 0.9 * strobe) * win;
    vec4 res = vec4(vec3(0.10, 0.90, 0.25) * g, g);

    if (abs(p.x) < wmax * 1.9 && h > -0.15 && h < 1.1) {
        float sway = sin(t * 1.7 + h * 3.0) * 0.04 * h + (tx(vec2(t * 0.05, h * 0.7)) - 0.5) * 0.10 * h;
        float x = p.x - sway;

        float w  = wmax * pow(max(1.0 - h, 0.0), 0.9) * (0.55 + 0.45 * (1.0 - h));
        float m  = 1.0 - smoothstep(0.35, 1.0, abs(x) / max(w, 0.005));
        float vm = smoothstep(-0.08, 0.12, h) * (1.0 - smoothstep(0.7, 1.0, h));

        vec2 q = vec2(x * 2.6, h * 1.5 - t * 0.5 * (1.0 + 0.35 * uFlash));
        vec2 wv = vec2(tx(q * 0.55 + vec2(0.0, -t * 0.18)),
                       tx(q * 0.55 + vec2(0.37, 0.61 - t * 0.21))) - 0.5;
        vec2 qq = q + wv * (0.55 + 1.1 * h);

        float n1 = tx(qq * 1.15);
        float r1 = pow(1.0 - abs(n1 * 2.0 - 1.0), 3.0);
        float n2 = tx(qq * 2.3 + vec2(3.1, 1.7));
        float fil = r1 * 0.75 + pow(1.0 - abs(n2 * 2.0 - 1.0), 4.0) * 0.5;

        float body = tx(qq * 0.8 + vec2(1.3, 4.1));
        float d = m * vm * (0.30 * body * (1.0 - 0.5 * h) + 0.95 * fil);

        float cx   = x / (wmax * 0.45);
        float core = exp(-cx * cx) * (1.0 - smoothstep(0.05, 0.7, h)) * (0.6 + 0.4 * body) * vm;

        float dens = clamp(d + core * 0.55, 0.0, 1.0);
        float a    = smoothstep(0.04, 0.55, dens);

        vec3 col = mix(vec3(0.00, 0.42, 0.10), vec3(0.12, 0.88, 0.28), smoothstep(0.05, 0.45, dens));
        col = mix(col, vec3(0.78, 1.00, 0.80), smoothstep(0.45, 1.0, dens) * (0.7 + 0.3 * strobe));
        col = mix(col, vec3(0.60, 0.95, 0.12), 0.35 * (1.0 - smoothstep(0.0, 0.22, h)));
        col *= 1.0 + 0.8 * strobe;
        res = vec4(col * a, a) + res * (1.0 - a);
    }

    float spk = clamp(uPower - 0.45, 0.0, 1.0) + uFlash;
    for (int i = 0; i < 4; i++) {
        float fi   = float(i);
        float seed = hash(vec2(fi, 3.7));
        float life = fract(t * (0.45 + 0.25 * seed) + seed * 5.0);
        vec2  sp   = vec2((seed - 0.5) * 0.30 + sin(t * 3.0 + fi * 2.0) * 0.03 * life,
                          BASE + 0.08 + life * (0.30 + 0.25 * uPower));
        float s = (1.0 - smoothstep(0.0, 0.02, length(p - sp))) * (1.0 - life) * spk;
        res += vec4(vec3(0.60, 1.00, 0.60) * s, s);
    }

    res *= smoothstep(0.0, 0.05, edgeD);
    res.a   = min(res.a, 1.0);
    res.rgb = min(res.rgb, vec3(1.0));
    gl_FragColor = res * uAlpha;
}
)";

// =====================================================================================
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
    GLint tFont = -1;
    std::vector<TextVertex> textVerts;

    // horn
    GLuint progHorn = 0;
    GLint hOrigin = -1, hScale = -1, hFill = -1, hPulse = -1, hFlash = -1, hAlpha = -1,
          hDirFill = -1, hDirCap = -1, hTint = -1;

    // flame
    GLuint progFlame = 0, texNoise = 0;
    GLint fNoise = -1, fOrigin = -1, fPx = -1, fTime = -1, fPower = -1, fFlash = -1, fAlpha = -1;

    // frame state
    int W = 0, H = 0;
    float panelPx = 0, panelPy = 0, panelPw = 0, panelPh = 0, scale = 1.0f;
    double lastFrameTime = 0;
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

// Horn animation (simplified port)
static struct {
    int phase = 0;   // 0=idle 1=filling 2=flashing
    float fill = 0, flash = 0;
    float tint[3] = {0.21f, 0.82f, 0.23f};
} MH;

// Flame animation
static struct {
    int phase = 0;   // 0=idle 1=playing
    float age = 0, burst = 0, clock = 0;
} MF;

// Touch events are forwarded by the plugin's existing native input hook.

static double nowSec() {
    timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

// =====================================================================================
//  NOISE TEXTURE (flame)
// =====================================================================================

static const int NOISE_SIZE = 128;
static uint8_t g_noise[NOISE_SIZE * NOISE_SIZE];

static uint32_t vhash(int cx, int cy, int g, uint32_t seed) {
    int rx = ((cx % g) + g) % g, ry = ((cy % g) + g) % g;
    uint32_t h = (uint32_t)rx * 374761393u + (uint32_t)ry * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
static float vnoise(float x, float y, int g, uint32_t seed) {
    float fx = x * g, fy = y * g;
    int ix = (int)floorf(fx), iy = (int)floorf(fy);
    float tx = fx - ix, ty = fy - iy;
    float u = tx * tx * (3 - 2 * tx), v = ty * ty * (3 - 2 * ty);
    float v00 = (vhash(ix,   iy,   g, seed) & 0xFFFF) / 65535.0f;
    float v10 = (vhash(ix+1, iy,   g, seed) & 0xFFFF) / 65535.0f;
    float v01 = (vhash(ix,   iy+1, g, seed) & 0xFFFF) / 65535.0f;
    float v11 = (vhash(ix+1, iy+1, g, seed) & 0xFFFF) / 65535.0f;
    float a = v00 + (v10 - v00) * u, b = v01 + (v11 - v01) * u;
    return a + (b - a) * v;
}
static void bakeNoise() {
    for (int y = 0; y < NOISE_SIZE; y++) {
        for (int x = 0; x < NOISE_SIZE; x++) {
            float fx = (float)x / NOISE_SIZE, fy = (float)y / NOISE_SIZE;
            float v = 0.50f * vnoise(fx, fy, 4, 1) + 0.30f * vnoise(fx, fy, 8, 2)
                    + 0.15f * vnoise(fx, fy, 16, 3) + 0.08f * vnoise(fx, fy, 32, 4);
            if (v < 0) v = 0; if (v > 1) v = 1;
            g_noise[y * NOISE_SIZE + x] = (uint8_t)(v * 255);
        }
    }
}
static void bakeFont() {
    static uint8_t tex[FONT_TEX_W * FONT_TEX_H];
    memset(tex, 0, sizeof(tex));
    for (int c = 0; c < 38; c++) {
        for (int r = 0; r < FONT_H; r++) {
            uint8_t row = FONT_5x7[c][r];
            for (int col = 0; col < FONT_W; col++) {
                int bit = (row >> (4 - col)) & 1;
                tex[r * FONT_TEX_W + c * FONT_CELL + col] = bit ? 255 : 0;
            }
        }
    }
    // upload happens in initGL
    static bool stored = false;
    if (!stored) stored = true;
    // just leave it static; initGL will re-bake each context, that's fine
    // but since it's static, it's baked once per .so load
    (void)tex;
}

// We'll generate the font texture bytes on demand in initGL:
static void makeFontBytes(uint8_t* out) {
    memset(out, 0, FONT_TEX_W * FONT_TEX_H * 4U);
    for (int c = 0; c < 38; c++) {
        for (int r = 0; r < FONT_H; r++) {
            uint8_t row = FONT_5x7[c][r];
            for (int col = 0; col < FONT_W; col++) {
                const int bit = (row >> (4 - col)) & 1;
                const size_t p = static_cast<size_t>(r * FONT_TEX_W + c * FONT_CELL + col) * 4U;
                out[p + 0U] = 255U;
                out[p + 1U] = 255U;
                out[p + 2U] = 255U;
                out[p + 3U] = bit ? 255U : 0U;
            }
        }
    }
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

static GLuint linkTextProgram() {
    std::string vertexSource, fragmentSource;
    if (!makeShaderSources(VS_TEXT, FS_TEXT, "", vertexSource, fragmentSource, nullptr))
        return 0;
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
    if (G.progText) G.tFont = glGetUniformLocation(G.progText, "uFont");
    else __android_log_print(ANDROID_LOG_WARN, SHOTGUI_LOG_TAG,
                             "Text shader unavailable; panel draws without labels");
    G.progHorn = linkProgram(VS_QUAD, FS_HORN);
    if (G.progHorn) {
        G.hOrigin=glGetUniformLocation(G.progHorn,"uOrigin"); G.hScale=glGetUniformLocation(G.progHorn,"uScale");
        G.hFill=glGetUniformLocation(G.progHorn,"uFill"); G.hPulse=glGetUniformLocation(G.progHorn,"uPulse");
        G.hFlash=glGetUniformLocation(G.progHorn,"uFlash"); G.hAlpha=glGetUniformLocation(G.progHorn,"uAlpha");
        G.hDirFill=glGetUniformLocation(G.progHorn,"uDirFill"); G.hDirCap=glGetUniformLocation(G.progHorn,"uDirCap");
        G.hTint=glGetUniformLocation(G.progHorn,"uTint");
    } else __android_log_print(ANDROID_LOG_WARN, SHOTGUI_LOG_TAG,"Horn preview shader unavailable; panel remains enabled");
    G.progFlame = linkProgram(VS_QUAD, FS_FLAME);
    if (G.progFlame) {
        G.fNoise=glGetUniformLocation(G.progFlame,"uNoise"); G.fOrigin=glGetUniformLocation(G.progFlame,"uOrigin");
        G.fPx=glGetUniformLocation(G.progFlame,"uPx"); G.fTime=glGetUniformLocation(G.progFlame,"uTime");
        G.fPower=glGetUniformLocation(G.progFlame,"uPower"); G.fFlash=glGetUniformLocation(G.progFlame,"uFlash");
        G.fAlpha=glGetUniformLocation(G.progFlame,"uAlpha");
    } else __android_log_print(ANDROID_LOG_WARN, SHOTGUI_LOG_TAG,"Flame preview shader unavailable; panel remains enabled");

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
    uint8_t* fbytes = new uint8_t[FONT_TEX_W * FONT_TEX_H * 4U];
    makeFontBytes(fbytes);
    glGenTextures(1, &G.texFont);
    glBindTexture(GL_TEXTURE_2D, G.texFont);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    // Use an explicit RGBA atlas instead of relying on RED/ALPHA swizzles;
    // this keeps glyph coverage consistent across GLES 2 and GLES 3 drivers.
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, FONT_TEX_W, FONT_TEX_H, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, fbytes);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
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

    // Noise texture keeps the compact single-channel format; the font atlas
    // above uses RGBA so glyph alpha is portable across GLES drivers.
    const GLint channelInternalFormat = G.es3 ? GL_R8 : GL_ALPHA;
    const GLenum channelFormat = G.es3 ? GL_RED : GL_ALPHA;

    // noise texture
    bakeNoise();
    glGenTextures(1, &G.texNoise);
    glBindTexture(GL_TEXTURE_2D, G.texNoise);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (G.es3) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_R, GL_ONE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_G, GL_ONE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_B, GL_ONE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_A, GL_RED);
    }
    glTexImage2D(GL_TEXTURE_2D, 0, channelInternalFormat, NOISE_SIZE, NOISE_SIZE, 0,
                 channelFormat, GL_UNSIGNED_BYTE, g_noise);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    __android_log_print(ANDROID_LOG_INFO, SHOTGUI_LOG_TAG,
                        "initGL ready rect=%u text=%u horn=%u flame=%u",
                        G.progRect, G.progText, G.progHorn, G.progFlame);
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

// Add text to the batch (design space px, py = top-left of text).
// charScale = design units per font pixel.
static void addText(float dx, float dy, float charScale, Color c, const char* str) {
    int n = (int)strlen(str);
    if (n == 0) return;
    float px, py;
    designToPx(dx, dy, px, py);
    float cw = FONT_W * charScale * G.scale;
    float ch = FONT_H * charScale * G.scale;
    float adv = FONT_CELL * charScale * G.scale;
    float baseY = G.H - py;  // GL y of text top

    for (int i = 0; i < n; i++) {
        int ci = charIndex(str[i]);
        if (ci == 36) continue;  // space: no quad
        float x0 = px + i * adv;
        float x1 = x0 + cw;
        float y0 = baseY;
        float y1 = baseY - ch;
        float u0 = (float)(ci * FONT_CELL) / FONT_TEX_W;
        float u1 = (float)(ci * FONT_CELL + FONT_W) / FONT_TEX_W;
        float v0 = 1.0f;  // texture v increases downward? Font baked top-to-bottom.
        float v1 = 0.0f;
        // Rows: row 0 at top. In texture coords, v=0 is top row.
        // We want v=0 at y1 (top of drawn text, which is screen top) and v=1 at y0.
        // Since GL y is up and text top is at GL y0 (larger), the drawn top is at GL y0
        // and drawn bottom at y1. v=0 (font top) should map to drawn top (y0).
        v0 = 0.0f; v1 = 1.0f;
        // Two independent triangles per glyph; avoids strip-joining adjacent characters.
        G.textVerts.push_back({x0, y0, u0, v0, c.r, c.g, c.b, c.a});
        G.textVerts.push_back({x1, y0, u1, v0, c.r, c.g, c.b, c.a});
        G.textVerts.push_back({x0, y1, u0, v1, c.r, c.g, c.b, c.a});
        G.textVerts.push_back({x0, y1, u0, v1, c.r, c.g, c.b, c.a});
        G.textVerts.push_back({x1, y0, u1, v0, c.r, c.g, c.b, c.a});
        G.textVerts.push_back({x1, y1, u1, v1, c.r, c.g, c.b, c.a});
    }
}

// Add text horizontally centered at design x.
static void addTextCentered(float dcx, float dy, float charScale, Color c, const char* str) {
    int n = (int)strlen(str);
    float totalW = (n * FONT_CELL - 1) * charScale;
    addText(dcx - totalW * 0.5f, dy, charScale, c, str);
}

// Add text with its center on design y (top-left y computed).
static void addTextCenteredY(float dx, float dcy, float charScale, Color c, const char* str) {
    float totalH = FONT_H * charScale;
    addText(dx, dcy - totalH * 0.5f, charScale, c, str);
}
static void addTextCenteredXY(float dcx, float dcy, float charScale, Color c, const char* str) {
    int n = (int)strlen(str);
    float totalW = (n * FONT_CELL - 1) * charScale;
    float totalH = FONT_H * charScale;
    addText(dcx - totalW * 0.5f, dcy - totalH * 0.5f, charScale, c, str);
}

static void flushText() {
    if (!G.progText || G.textVerts.empty()) return;
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(G.progText);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, G.texFont);
    glUniform1i(G.tFont, 0);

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
    glDrawArrays(GL_TRIANGLES, 0, (GLsizei)G.textVerts.size());
    G.textVerts.clear();
}

// =====================================================================================
//  ANIMATIONS
// =====================================================================================

static void stepHorn(float dt) {
    if (MH.phase == 1) {
        MH.fill += dt / 1.3f;
        if (MH.fill >= 0.9375f) { MH.fill = 0.9375f; MH.flash = 1.0f; MH.phase = 2; }
    } else if (MH.phase == 2) {
        MH.flash -= dt / 0.6f;
        if (MH.flash <= 0) { MH.flash = 0; MH.phase = 0; MH.fill = 0; }
    }
}

static void drawHornInRect(int vx, int vy, int vw, int vh) {
    if (!G.progHorn || (MH.phase == 0 && MH.fill <= 0.001f)) return;

    const float kAngBot = 1.1135f, kAngTop = -0.9931f, kWinLo = 0.900f;
    float th = kAngBot + (kAngTop - kAngBot) * MH.fill;
    float capTh = kAngBot + (kAngTop - kAngBot) * kWinLo;

    // Scale so the horn's design box (247x319) fits in the square, centered.
    float hs = (float)vh / 319.0f;
    float pw = 247.0f * hs;
    float bx = vx + (vw - pw) * 0.5f;
    float by = vy;

    glViewport(vx, vy, vw, vh);
    glUseProgram(G.progHorn);
    glUniform2f(G.hOrigin, bx, by);
    glUniform1f(G.hScale, hs);
    glUniform1f(G.hFill, MH.fill);
    glUniform1f(G.hPulse, 0.0f);
    glUniform1f(G.hFlash, MH.flash);
    glUniform1f(G.hAlpha, 1.0f);
    glUniform3f(G.hTint, MH.tint[0], MH.tint[1], MH.tint[2]);
    glUniform2f(G.hDirFill, cosf(th), sinf(th));
    glUniform2f(G.hDirCap, cosf(capTh), sinf(capTh));
    if (G.es3) glBindVertexArray(G.vaoQuad);
    else {
        glBindBuffer(GL_ARRAY_BUFFER, G.vboQuad);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    }
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static void stepFlame(float dt) {
    if (MF.phase != 1) return;
    MF.clock += dt;
    MF.age += dt;
    MF.burst -= dt / 0.6f;
    if (MF.burst < 0) MF.burst = 0;
    if (MF.age > 1.5f + 0.9f) MF.phase = 0;
}

static void drawFlameInRect(int vx, int vy, int vw, int vh) {
    if (!G.progFlame || MF.phase != 1) return;
    float hot = 1.0f;
    if (MF.age > 1.5f) {
        float u = (MF.age - 1.5f) / 0.9f;
        if (u > 1) u = 1;
        hot = 1.0f - u * u * (3.0f - 2.0f * u);
    }
    float power = hot + MF.burst * 0.35f;
    float fadeIn = MF.age / 0.08f; if (fadeIn > 1) fadeIn = 1;
    float alpha = hot * fadeIn;
    if (power <= 0.001f || alpha <= 0.002f) return;

    float fh = (float)vh;
    float bx = vx + vw * 0.5f;
    float by = vy;

    glViewport(vx, vy, vw, vh);
    glUseProgram(G.progFlame);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, G.texNoise);
    glUniform1i(G.fNoise, 0);
    glUniform2f(G.fOrigin, bx, by);
    glUniform1f(G.fPx, fh);
    glUniform1f(G.fTime, MF.clock);
    glUniform1f(G.fPower, power);
    glUniform1f(G.fFlash, MF.burst);
    glUniform1f(G.fAlpha, alpha);
    if (G.es3) glBindVertexArray(G.vaoQuad);
    else {
        glBindBuffer(GL_ARRAY_BUFFER, G.vboQuad);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    }
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

// =====================================================================================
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

    // Squares (only tabs 0 and 2)
    bool showSquares = (UI.tab == 0 || UI.tab == 2);
    if (showSquares) {
        for (int i = 0; i < 2; i++) {
            float sx = SQ_PAD_X + i * (SQ_SIZE + SQ_GAP);
            float sy = TITLE_H + TABS_H + SQ_PAD_Y;
            bool sel = (UI.square[UI.tab] == i);
            Color bg = sel ? C_SQUARE_SEL : C_SQUARE;
            Color border = sel ? C_SEL_BORDER : C_BORDER;
            drawRoundRect(sx, sy, SQ_SIZE, SQ_SIZE, 3, 3, bg, border, 1.0f, C(0,0,0,0), 0, 0, 0);
        }

        // Animations in slot 1
        float sx0 = SQ_PAD_X;
        float sy0 = TITLE_H + TABS_H + SQ_PAD_Y;
        int vx, vy, vw, vh;
        designRectToViewport(sx0, sy0, SQ_SIZE, SQ_SIZE, vx, vy, vw, vh);

        if (UI.tab == 0 && MH.phase != 0) drawHornInRect(vx, vy, vw, vh);
        if (UI.tab == 2 && MF.phase == 1) drawFlameInRect(vx, vy, vw, vh);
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

    // Every option gets a visible icon and label immediately on panel open.
    // The animated preview may play behind the icon, but selection never hides it.
    if (showSquares) {
        const char* meterTags[2] = {"HORN", "SWORD"};
        const char* fxTags[2] = {"FIRE", "CROWN"};
        const char* meterIcons[2] = {"H", "S"};
        const char* fxIcons[2] = {"F", "C"};
        for (int i = 0; i < 2; i++) {
            float sx = SQ_PAD_X + i * (SQ_SIZE + SQ_GAP);
            float sy = TITLE_H + TABS_H + SQ_PAD_Y;
            const float cx = sx + SQ_SIZE * 0.5f;
            const float cy = sy + SQ_SIZE * 0.5f;
            const char* icon = (UI.tab == 0) ? meterIcons[i] : fxIcons[i];
            const char* tag = (UI.tab == 0) ? meterTags[i] : fxTags[i];
            const bool selected = (UI.square[UI.tab] == i);
            const Color iconInk = selected ? C_GREEN : C_TEXT_NUM;
            drawRoundRect(cx - 29.0f, cy - 49.0f, 58.0f, 58.0f, 10.0f, 10.0f,
                          C(0.055f, 0.105f, 0.075f, 1.0f),
                          selected ? C_GREEN : C_BORDER, 1.2f,
                          C(0,0,0,0), 0, 0, 0);

            if (UI.tab == 0 && i == 1) {
                // Sword glyph: blade, crossguard, grip and pommel.
                drawRoundRect(cx - 2.5f, cy - 43.0f, 5.0f, 31.0f, 2.0f, 2.0f,
                              iconInk, iconInk, 0, C(0,0,0,0), 0, 0, 0);
                drawRoundRect(cx - 17.0f, cy - 15.0f, 34.0f, 5.0f, 2.0f, 2.0f,
                              iconInk, iconInk, 0, C(0,0,0,0), 0, 0, 0);
                drawRoundRect(cx - 3.0f, cy - 10.0f, 6.0f, 17.0f, 2.0f, 2.0f,
                              iconInk, iconInk, 0, C(0,0,0,0), 0, 0, 0);
                drawRoundRect(cx - 6.0f, cy + 6.0f, 12.0f, 5.0f, 2.0f, 2.0f,
                              iconInk, iconInk, 0, C(0,0,0,0), 0, 0, 0);
            } else if (UI.tab == 2 && i == 1) {
                // Crown glyph: three raised points and a jeweled lower band.
                drawRoundRect(cx - 20.0f, cy - 26.0f, 7.0f, 22.0f, 2.0f, 2.0f,
                              iconInk, iconInk, 0, C(0,0,0,0), 0, 0, 0);
                drawRoundRect(cx - 3.5f, cy - 40.0f, 7.0f, 36.0f, 2.0f, 2.0f,
                              iconInk, iconInk, 0, C(0,0,0,0), 0, 0, 0);
                drawRoundRect(cx + 13.0f, cy - 26.0f, 7.0f, 22.0f, 2.0f, 2.0f,
                              iconInk, iconInk, 0, C(0,0,0,0), 0, 0, 0);
                drawRoundRect(cx - 22.0f, cy - 5.0f, 44.0f, 8.0f, 2.0f, 2.0f,
                              iconInk, iconInk, 0, C(0,0,0,0), 0, 0, 0);
            } else {
                addTextCenteredXY(cx, cy - 18.0f, 5.0f, iconInk, icon);
            }
            addTextCenteredXY(cx, cy + 37.0f, 1.8f,
                              selected ? C_GREEN : C_TEXT_TAG, tag);
            if (UI.square[UI.tab] == i)
                addTextCenteredXY(cx, sy + SQ_SIZE - 12.0f, 1.0f, C_GREEN, "SELECTED");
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
            addText(14.0f + 30.0f, oy_i + (optH - FONT_H * 2.0f) * 0.5f,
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
    float versionX = PANEL_W - 10.0f - (4 * FONT_CELL - 1) * 1.5f;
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
                if (i == 0) { MH.phase = 1; MH.fill = 0; MH.flash = 0; }
            } else {
                if (shotmeter_plugin_set_selection(SHOTMETER_PLUGIN_CATEGORY_GREEN_ANIMATION,
                                                   static_cast<uint32_t>(i)) != SHOTMETER_PLUGIN_OK)
                    return;
                UI.square[2] = i;
                if (i == 0) { MF.phase = 1; MF.age = 0; MF.burst = 1.0f; MF.clock = 0; }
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
    UI.tab = 0; UI.square[0] = 0; MH.phase = 1; MH.fill = 0; MH.flash = 0;
    pthread_mutex_unlock(&g_shotgui_mutex);
}
extern "C" void ShotGUI_PlayFlame() {
    pthread_mutex_lock(&g_shotgui_mutex);
    UI.tab = 2; UI.square[2] = 0; MF.phase = 1; MF.age = 0; MF.burst = 1.0f; MF.clock = 0;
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
        const double now = nowSec();
        float dt = G.lastFrameTime ? (float)(now - G.lastFrameTime) : 0.016f;
        G.lastFrameTime = now;
        if (dt < 0.0f) dt = 0.0f;
        if (dt > 0.05f) dt = 0.05f;
        if (UI.visible) {
            stepHorn(dt);
            stepFlame(dt);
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

