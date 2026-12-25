/* 绯红夜想 · 原生 C 版：表面 / 仿射精灵绘制 / 加法合成 */
#include "native.h"

float UIS = 1.0f;
int VX = 0, VY = 0, VW = 1920, VH = 1080;

Surf surf_new(int w, int h) {
    Surf s;
    s.w = w < 1 ? 1 : w;
    s.h = h < 1 ? 1 : h;
    s.px = (uint32_t *)calloc((size_t)s.w * (size_t)s.h, sizeof(uint32_t));
    return s;
}

void surf_free(Surf *s) {
    if (s->px) free(s->px);
    s->px = NULL;
    s->w = s->h = 0;
}

void surf_clear(Surf *s) {
    if (s->px) memset(s->px, 0, (size_t)s->w * (size_t)s->h * sizeof(uint32_t));
}

Gfx gfx_begin(Surf *s) {
    Gfx x;
    x.bm = NULL;
    x.g = NULL;
    GdipCreateBitmapFromScan0(s->w, s->h, s->w * 4, PixelFormat32bppPARGB, (BYTE *)s->px, &x.bm);
    GdipGetImageGraphicsContext((GpImage *)x.bm, &x.g);
    GdipSetSmoothingMode(x.g, SmoothingModeAntiAlias);
    GdipSetPixelOffsetMode(x.g, PixelOffsetModeHighQuality);
    GdipSetCompositingQuality(x.g, CompositingQualityHighQuality);
    GdipSetInterpolationMode(x.g, InterpolationModeHighQualityBicubic);
    return x;
}

void gfx_end(Gfx *x) {
    if (x->g) GdipDeleteGraphics(x->g);
    if (x->bm) GdipDisposeImage((GpImage *)x->bm);
    x->g = NULL;
    x->bm = NULL;
}

void surf_add_into(Surf *dst, const Surf *src) {
    int n = dst->w * dst->h;
    int i;
    uint32_t *d = dst->px;
    const uint32_t *s = src->px;
    for (i = 0; i < n; i++) {
        uint32_t sv = s[i];
        if (sv) d[i] = px_add(d[i], sv);
    }
}

/* 目标坐标 = O + R(rot) * [ (sx * (u - pvx)), (sy * (v - pvy)) ] */
void blit_sprite(Surf *dst, const Surf *src, float ox, float oy, float sx, float sy, float rot,
                 float pvx, float pvy, float alpha, int add) {
    float cs, sn, c0x, c0y, c1x, c1y, c2x, c2y, c3x, c3y;
    float minx, maxx, miny, maxy;
    int x0, y0, x1, y1, y, x;
    if (!src->px || !dst->px || sx == 0 || sy == 0 || alpha <= 0.003f) return;
    cs = cosf(rot);
    sn = sinf(rot);
    /* 四个源角点的目标位置，求包围盒 */
    {
        float ux[4] = { -pvx, src->w - pvx, -pvx, src->w - pvx };
        float uy[4] = { -pvy, -pvy, src->h - pvy, src->h - pvy };
        int i;
        for (i = 0; i < 4; i++) {
            float lx = ux[i] * sx, ly = uy[i] * sy;
            float dx = ox + lx * cs - ly * sn;
            float dy = oy + lx * sn + ly * cs;
            if (i == 0) { minx = maxx = dx; miny = maxy = dy; }
            else {
                if (dx < minx) minx = dx; if (dx > maxx) maxx = dx;
                if (dy < miny) miny = dy; if (dy > maxy) maxy = dy;
            }
        }
    }
    (void)c0x; (void)c0y; (void)c1x; (void)c1y; (void)c2x; (void)c2y; (void)c3x; (void)c3y;
    x0 = (int)floorf(minx - 1.0f); if (x0 < 0) x0 = 0;
    y0 = (int)floorf(miny - 1.0f); if (y0 < 0) y0 = 0;
    x1 = (int)ceilf(maxx + 1.0f); if (x1 > dst->w) x1 = dst->w;
    y1 = (int)ceilf(maxy + 1.0f); if (y1 > dst->h) y1 = dst->h;
    if (x0 >= x1 || y0 >= y1) return;
    {
        const uint32_t *sp = src->px;
        uint32_t *dp = dst->px;
        int sw = src->w, sh = src->h, dw = dst->w;
        float invsx = 1.0f / sx, invsy = 1.0f / sy;
        for (y = y0; y < y1; y++) {
            float dy = (float)y + 0.5f - oy;
            uint32_t *drow = dp + (size_t)y * dw;
            for (x = x0; x < x1; x++) {
                float dx = (float)x + 0.5f - ox;
                float lx = dx * cs + dy * sn;
                float ly = -dx * sn + dy * cs;
                float u = lx * invsx + pvx - 0.5f;
                float v = ly * invsy + pvy - 0.5f;
                int iu = (int)floorf(u), iv = (int)floorf(v);
                float fu = u - iu, fv = v - iv;
                uint32_t p00, p10, p01, p11, s;
                unsigned r, g, b, a;
                if (iu < -1 || iv < -1 || iu >= sw || iv >= sh) continue;
                p00 = (iu >= 0 && iv >= 0) ? sp[(size_t)iv * sw + iu] : 0;
                p10 = (iu + 1 >= 0 && iu + 1 < sw && iv >= 0) ? sp[(size_t)iv * sw + iu + 1] : 0;
                p01 = (iu >= 0 && iv + 1 >= 0 && iv + 1 < sh) ? sp[(size_t)(iv + 1) * sw + iu] : 0;
                p11 = (iu + 1 >= 0 && iu + 1 < sw && iv + 1 >= 0 && iv + 1 < sh) ? sp[(size_t)(iv + 1) * sw + iu + 1] : 0;
                if (!(p00 | p10 | p01 | p11)) continue;
                {
                    float w00 = (1 - fu) * (1 - fv), w10 = fu * (1 - fv), w01 = (1 - fu) * fv, w11 = fu * fv;
                    r = (unsigned)(w00 * ((p00 >> 16) & 255) + w10 * ((p10 >> 16) & 255) + w01 * ((p01 >> 16) & 255) + w11 * ((p11 >> 16) & 255) + 0.5f);
                    g = (unsigned)(w00 * ((p00 >> 8) & 255) + w10 * ((p10 >> 8) & 255) + w01 * ((p01 >> 8) & 255) + w11 * ((p11 >> 8) & 255) + 0.5f);
                    b = (unsigned)(w00 * (p00 & 255) + w10 * (p10 & 255) + w01 * (p01 & 255) + w11 * (p11 & 255) + 0.5f);
                    a = (unsigned)(w00 * (p00 >> 24) + w10 * (p10 >> 24) + w01 * (p01 >> 24) + w11 * (p11 >> 24) + 0.5f);
                }
                if (alpha < 1.0f) {
                    float af = alpha;
                    r = (unsigned)(r * af + 0.5f);
                    g = (unsigned)(g * af + 0.5f);
                    b = (unsigned)(b * af + 0.5f);
                    a = (unsigned)(a * af + 0.5f);
                }
                if (!a) continue;
                s = (a << 24) | (r << 16) | (g << 8) | b;
                drow[x] = add ? px_add(drow[x], s) : px_over(drow[x], s);
            }
        }
    }
}