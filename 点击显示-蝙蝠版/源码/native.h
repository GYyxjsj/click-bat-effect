/* 绯红夜想 · 原生 C 版（Win32 + GDI+ 预渲染精灵 + 透明分层窗口）公共定义 */
#ifndef SCARLET_NATIVE_H
#define SCARLET_NATIVE_H

#define _USE_MATH_DEFINES
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#define TAU 6.28318530717958647692f

typedef struct { int w, h; uint32_t *px; } Surf;

typedef struct { GpBitmap *bm; GpGraphics *g; } Gfx;

extern float UIS;            /* 逻辑 → 物理像素缩放（系统 DPI / 96） */
extern int VX, VY, VW, VH;   /* 虚拟桌面（物理像素） */

static inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
static inline float rndf(float a, float b) { return a + (rand() / (float)RAND_MAX) * (b - a); }
static inline int rndi(int n) { int r = rand() % (n > 0 ? n : 1); return r; }
static inline float ease_out(float t) { float u; t = clampf(t, 0, 1); u = 1 - t; return 1 - u * u * u; }

static inline unsigned hex_rgb(const char *hex) {
    unsigned n = 0;
    if (hex[0] == '#') hex++;
    while (*hex) {
        char c = *hex++;
        unsigned d = (c >= '0' && c <= '9') ? (unsigned)(c - '0') : (c >= 'a' && c <= 'f') ? (unsigned)(c - 'a' + 10) : (c >= 'A' && c <= 'F') ? (unsigned)(c - 'A' + 10) : 0;
        n = (n << 4) | d;
    }
    return n & 0xFFFFFFu;
}
static inline ARGB argb_hex(const char *hex, float a) {
    unsigned n = hex_rgb(hex);
    unsigned aa = (unsigned)(clampf(a, 0, 1) * 255.0f + 0.5f);
    return (aa << 24) | n;
}
static inline ARGB argb(int r, int g, int b, float a) {
    unsigned aa = (unsigned)(clampf(a, 0, 1) * 255.0f + 0.5f);
    return (aa << 24) | ((unsigned)r << 16) | ((unsigned)g << 8) | (unsigned)b;
}

/* ---- 预乘 alpha 像素混合 ---- */
static inline uint32_t px_over(uint32_t d, uint32_t s) {
    unsigned sA = s >> 24, dA, ia, sr, sg, sb, dr, dg, db, r, g, b, a;
    if (sA == 255) return s;
    if (sA == 0) return d;
    dA = d >> 24; ia = 255 - sA;
    sr = (s >> 16) & 255; sg = (s >> 8) & 255; sb = s & 255;
    dr = (d >> 16) & 255; dg = (d >> 8) & 255; db = d & 255;
    r = sr + (dr * ia + 127) / 255; if (r > 255) r = 255;
    g = sg + (dg * ia + 127) / 255; if (g > 255) g = 255;
    b = sb + (db * ia + 127) / 255; if (b > 255) b = 255;
    a = sA + (dA * ia + 127) / 255; if (a > 255) a = 255;
    return (a << 24) | (r << 16) | (g << 8) | b;
}
static inline uint32_t px_add(uint32_t d, uint32_t s) {
    unsigned r = ((d >> 16) & 255) + ((s >> 16) & 255); if (r > 255) r = 255;
    unsigned g = ((d >> 8) & 255) + ((s >> 8) & 255); if (g > 255) g = 255;
    unsigned b = (d & 255) + (s & 255); if (b > 255) b = 255;
    unsigned a = (d >> 24) + (s >> 24); if (a > 255) a = 255;
    return (a << 24) | (r << 16) | (g << 8) | b;
}

/* ---- 表面管理 ---- */
Surf surf_new(int w, int h);
void surf_free(Surf *s);
void surf_clear(Surf *s);
Gfx gfx_begin(Surf *s);
void gfx_end(Gfx *x);

/* ---- 仿射精灵绘制（预乘双线性） ---- */
void blit_sprite(Surf *dst, const Surf *src, float ox, float oy, float sx, float sy, float rot,
                 float pvx, float pvy, float alpha, int add);
void surf_add_into(Surf *dst, const Surf *src);

/* ---- 预渲染精灵 ---- */
#define CIRCLE_VARIANTS 4
#define CIRCLE_SPR 448
#define GIANT_SPR 768
#define BAT_SPR 512
#define GUN_W 320
#define GUN_H 1680

typedef struct {
    Surf circle[CIRCLE_VARIANTS];
    Surf bat;
    Surf giant;
    Surf gun;
    Surf petal[4];
    Surf bullet[4];
    Surf spark[3];
} Sprites;
extern Sprites SP;

void sprites_init(void);
void sprites_free(void);

/* ---- 特效模拟与渲染 ---- */
void fx_init(void);
void fx_clear(void);
void fx_cursor(float x, float y);
void fx_left(float x, float y);
void fx_right(float x, float y);
void fx_middle_down(float x, float y);
void fx_middle_up(float x, float y, int fire);
void fx_step(float dt);
int fx_active(void);
void fx_bounds(float *minx, float *miny, float *maxx, float *maxy);
void fx_render(Surf *frame, Surf *add, int bx, int by);

#endif