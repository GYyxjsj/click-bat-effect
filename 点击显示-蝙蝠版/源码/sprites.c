/* 绯红夜想 · 原生 C 版：启动时一次性预渲染全部特效精灵（GDI+ 矢量 → 预乘 RGBA 位图） */
#include "native.h"

Sprites SP;

/* ------------------------------------------------------------------ */
/* 基础矢量工具                                                        */
/* ------------------------------------------------------------------ */

static GpSolidFill *solid_brush(ARGB c) {
    GpSolidFill *b = NULL;
    GdipCreateSolidFill(c, &b);
    return b;
}

static GpPen *make_pen(ARGB c, float w, int round) {
    GpPen *p = NULL;
    GdipCreatePen1(c, w, UnitWorld, &p);
    if (round) {
        GdipSetPenStartCap(p, LineCapRound);
        GdipSetPenEndCap(p, LineCapRound);
        GdipSetPenLineJoin(p, LineJoinRound);
    } else {
        GdipSetPenLineJoin(p, LineJoinRound);
    }
    return p;
}

static GpLineGradient *line_grad(float x1, float y1, float x2, float y2,
                                 const ARGB *cols, const float *pos, int n) {
    GpPointF a, b;
    GpLineGradient *br = NULL;
    a.X = x1; a.Y = y1; b.X = x2; b.Y = y2;
    GdipCreateLineBrush(&a, &b, cols[0], cols[n - 1], WrapModeTile, &br);
    if (n > 2) GdipSetLinePresetBlend(br, cols, pos, n);
    return br;
}

/* 径向渐变填充圆（两段式：中心色 → 边缘色） */
static void radial_circle(GpGraphics *g, float cx, float cy, float r, ARGB inner, ARGB outer) {
    GpPath *p = NULL;
    GpPathGradient *pg = NULL;
    GpPointF c;
    INT cnt = 1;
    GdipCreatePath(FillModeAlternate, &p);
    GdipAddPathEllipse(p, cx - r, cy - r, 2 * r, 2 * r);
    GdipCreatePathGradientFromPath(p, &pg);
    c.X = cx; c.Y = cy;
    GdipSetPathGradientCenterPoint(pg, &c);
    GdipSetPathGradientCenterColor(pg, inner);
    GdipSetPathGradientSurroundColorsWithCount(pg, &outer, &cnt);
    GdipFillPath(g, (GpBrush *)pg, p);
    GdipDeleteBrush((GpBrush *)pg);
    GdipDeletePath(p);
}

/* 径向渐变填充圆（带中间色标） */
static void radial_circle3(GpGraphics *g, float cx, float cy, float r, ARGB c0, ARGB c1, ARGB c2, float p1) {
    GpPath *p = NULL;
    GpPathGradient *pg = NULL;
    GpPointF c;
    INT cnt = 1;
    ARGB cols[3]; REAL pos[3];
    cols[0] = c0; cols[1] = c1; cols[2] = c2;
    pos[0] = 0.0f; pos[1] = p1; pos[2] = 1.0f;
    GdipCreatePath(FillModeAlternate, &p);
    GdipAddPathEllipse(p, cx - r, cy - r, 2 * r, 2 * r);
    GdipCreatePathGradientFromPath(p, &pg);
    c.X = cx; c.Y = cy;
    GdipSetPathGradientCenterPoint(pg, &c);
    GdipSetPathGradientCenterColor(pg, c0);
    GdipSetPathGradientSurroundColorsWithCount(pg, &c2, &cnt);
    GdipSetPathGradientPresetBlend(pg, cols, pos, 3);
    GdipFillPath(g, (GpBrush *)pg, p);
    GdipDeleteBrush((GpBrush *)pg);
    GdipDeletePath(p);
}

static void fill_circle(GpGraphics *g, float x, float y, float r, ARGB col) {
    GpSolidFill *b = solid_brush(col);
    GdipFillEllipse(g, (GpBrush *)b, x - r, y - r, 2 * r, 2 * r);
    GdipDeleteBrush((GpBrush *)b);
}

static void stroke_circle(GpGraphics *g, float x, float y, float r, ARGB col, float w, int round) {
    GpPen *p = make_pen(col, w, round);
    GdipDrawEllipse(g, p, x - r, y - r, 2 * r, 2 * r);
    GdipDeletePen(p);
}

static void stroke_arc(GpGraphics *g, float x, float y, float r, float a0, float a1, ARGB col, float w, int round) {
    GpPen *p = make_pen(col, w, round);
    float d0 = a0 * 180.0f / (float)M_PI;
    float sweep = (a1 - a0) * 180.0f / (float)M_PI;
    GdipDrawArc(g, p, x - r, y - r, 2 * r, 2 * r, d0, sweep);
    GdipDeletePen(p);
}

static void reg_poly_path(GpPath *p, float x, float y, float r, int n, float rot) {
    int i;
    float px = 0, py = 0;
    GdipStartPathFigure(p);
    for (i = 0; i < n; i++) {
        float a = rot + i * TAU / n;
        float qx = x + cosf(a) * r, qy = y + sinf(a) * r;
        if (i > 0) GdipAddPathLine(p, px, py, qx, qy);
        px = qx; py = qy;
    }
    GdipAddPathLine(p, px, py, x + cosf(rot) * r, y + sinf(rot) * r);
    GdipClosePathFigure(p);
}

static void stroke_reg_poly(GpGraphics *g, float x, float y, float r, int n, float rot, ARGB col, float w) {
    GpPath *p = NULL;
    GpPen *pen = make_pen(col, w, 0);
    GdipCreatePath(FillModeAlternate, &p);
    reg_poly_path(p, x, y, r, n, rot);
    GdipDrawPath(g, pen, p);
    GdipDeletePen(pen);
    GdipDeletePath(p);
}

static void fill_reg_poly(GpGraphics *g, float x, float y, float r, int n, float rot, ARGB col) {
    GpPath *p = NULL;
    GpSolidFill *b = solid_brush(col);
    GdipCreatePath(FillModeAlternate, &p);
    reg_poly_path(p, x, y, r, n, rot);
    GdipFillPath(g, (GpBrush *)b, p);
    GdipDeleteBrush((GpBrush *)b);
    GdipDeletePath(p);
}

/* 直接向预乘 RGBA 表面写入径向渐变（椭圆）——比 GDI+ PathGradient 可靠且边缘柔和 */
typedef struct { float t; float r, g, b, a; } GlowStop;

static void sprite_radial(Surf *s, float cx, float cy, float rx, float ry,
                          const GlowStop *st, int ns, int add) {
    int x0 = (int)floorf(cx - rx), x1 = (int)ceilf(cx + rx);
    int y0 = (int)floorf(cy - ry), y1 = (int)ceilf(cy + ry);
    int y, x, k;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > s->w) x1 = s->w;
    if (y1 > s->h) y1 = s->h;
    for (y = y0; y < y1; y++) {
        float dy = ((float)y + 0.5f - cy) / ry;
        for (x = x0; x < x1; x++) {
            float dx = ((float)x + 0.5f - cx) / rx;
            float d = sqrtf(dx * dx + dy * dy);
            float span, f, a, r, g, b;
            unsigned A, R, G, B;
            uint32_t sp;
            size_t idx;
            if (d >= 1.0f) continue;
            k = 0;
            while (k < ns - 2 && d > st[k + 1].t) k++;
            span = st[k + 1].t - st[k].t;
            f = span > 1e-6f ? (d - st[k].t) / span : 0.0f;
            if (f < 0) f = 0;
            if (f > 1) f = 1;
            a = st[k].a + (st[k + 1].a - st[k].a) * f;
            if (a <= 0.002f) continue;
            r = (st[k].r + (st[k + 1].r - st[k].r) * f) * a;
            g = (st[k].g + (st[k + 1].g - st[k].g) * f) * a;
            b = (st[k].b + (st[k + 1].b - st[k].b) * f) * a;
            A = (unsigned)(a * 255.0f + 0.5f);
            R = (unsigned)(r * 255.0f + 0.5f);
            G = (unsigned)(g * 255.0f + 0.5f);
            B = (unsigned)(b * 255.0f + 0.5f);
            sp = (A << 24) | (R << 16) | (G << 8) | B;
            idx = (size_t)y * s->w + x;
            s->px[idx] = add ? px_add(s->px[idx], sp) : px_over(s->px[idx], sp);
        }
    }
}

/* ------------------------------------------------------------------ */
/* 迷你 SVG path 解析器：支持 M/L/H/V/C/Q/Z 及其相对小写与隐式重复      */
/* ------------------------------------------------------------------ */
static const char *svg_num(const char *p, float *out) {
    char *e = NULL;
    double v;
    while (*p == ' ' || *p == ',' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    if (!*p || ((*p < '0' || *p > '9') && *p != '-' && *p != '+' && *p != '.')) return NULL;
    v = strtod(p, &e);
    if (e == p) return NULL;
    *out = (float)v;
    return e;
}

static GpPath *path_from_svg(const char *d) {
    GpPath *path = NULL;
    const char *p = d;
    char cmd = 0, prevcmd = 0;
    float cx = 0, cy = 0, sx = 0, sy = 0;
    int open = 0;
    GdipCreatePath(FillModeAlternate, &path);
    while (*p) {
        while (*p == ' ' || *p == ',' || *p == '\t' || *p == '\n' || *p == '\r') p++;
        if (!*p) break;
        if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z')) {
            cmd = *p++;
        } else if (!cmd) break;
        {
            float v[6];
            int rel = (cmd >= 'a' && cmd <= 'z');
            char u = rel ? (char)(cmd - 32) : cmd;
            if (u == 'Z') {
                if (open) { GdipAddPathLine(path, cx, cy, sx, sy); GdipClosePathFigure(path); }
                cx = sx; cy = sy; open = 0; prevcmd = cmd;
                continue;
            }
            if (u == 'M') {
                if (!svg_num(p, &v[0])) break; p = svg_num(p, &v[0]);
                if (!svg_num(p, &v[1])) break; p = svg_num(p, &v[1]);
                if (rel && prevcmd) { cx += v[0]; cy += v[1]; } else { cx = v[0]; cy = v[1]; }
                sx = cx; sy = cy; open = 1;
                /* 之后的隐式坐标按 L 处理 */
                prevcmd = cmd;
                cmd = rel ? 'l' : 'L';
                GdipStartPathFigure(path);
                continue;
            }
            if (u == 'L') {
                if (!svg_num(p, &v[0])) break; p = svg_num(p, &v[0]);
                if (!svg_num(p, &v[1])) break; p = svg_num(p, &v[1]);
                if (rel) { v[0] += cx; v[1] += cy; }
                GdipAddPathLine(path, cx, cy, v[0], v[1]);
                cx = v[0]; cy = v[1]; prevcmd = cmd;
                continue;
            }
            if (u == 'H') {
                if (!svg_num(p, &v[0])) break; p = svg_num(p, &v[0]);
                if (rel) v[0] += cx;
                GdipAddPathLine(path, cx, cy, v[0], cy);
                cx = v[0]; prevcmd = cmd;
                continue;
            }
            if (u == 'V') {
                if (!svg_num(p, &v[0])) break; p = svg_num(p, &v[0]);
                if (rel) v[0] += cy;
                GdipAddPathLine(path, cx, cy, cx, v[0]);
                cy = v[0]; prevcmd = cmd;
                continue;
            }
            if (u == 'C') {
                int k;
                for (k = 0; k < 6; k++) { if (!svg_num(p, &v[k])) return path; p = svg_num(p, &v[k]); }
                if (rel) {
                    v[0] += cx; v[1] += cy; v[2] += cx; v[3] += cy; v[4] += cx; v[5] += cy;
                }
                GdipAddPathBezier(path, cx, cy, v[0], v[1], v[2], v[3], v[4], v[5]);
                cx = v[4]; cy = v[5]; prevcmd = cmd;
                continue;
            }
            if (u == 'Q') {
                int k;
                for (k = 0; k < 4; k++) { if (!svg_num(p, &v[k])) return path; p = svg_num(p, &v[k]); }
                if (rel) { v[0] += cx; v[1] += cy; v[2] += cx; v[3] += cy; }
                {
                    /* 二次贝塞尔转三次 */
                    float c1x = cx + 2.0f / 3.0f * (v[0] - cx), c1y = cy + 2.0f / 3.0f * (v[1] - cy);
                    float c2x = v[2] + 2.0f / 3.0f * (v[0] - v[2]), c2y = v[3] + 2.0f / 3.0f * (v[1] - v[3]);
                    GdipAddPathBezier(path, cx, cy, c1x, c1y, c2x, c2y, v[2], v[3]);
                    cx = v[2]; cy = v[3];
                }
                prevcmd = cmd;
                continue;
            }
            /* 未知命令：跳过该字符 */
            prevcmd = cmd;
            cmd = 0;
        }
    }
    return path;
}

static void fill_svg(GpGraphics *g, const char *d, GpBrush *brush, ARGB strokeCol, float strokeW) {
    GpPath *p = path_from_svg(d);
    if (!p) return;
    GdipFillPath(g, brush, p);
    if ((strokeCol >> 24) != 0) {
        GpPen *pen = make_pen(strokeCol, strokeW, 0);
        GdipDrawPath(g, pen, p);
        GdipDeletePen(pen);
    }
    GdipDeletePath(p);
}

static void fill_svg_solid(GpGraphics *g, const char *d, ARGB fillCol, ARGB strokeCol, float strokeW) {
    GpSolidFill *b = solid_brush(fillCol);
    fill_svg(g, d, (GpBrush *)b, strokeCol, strokeW);
    GdipDeleteBrush((GpBrush *)b);
}

static void stroke_svg(GpGraphics *g, const char *d, ARGB col, float w, int round) {
    GpPath *p = path_from_svg(d);
    GpPen *pen = make_pen(col, w, round);
    if (p) { GdipDrawPath(g, pen, p); GdipDeletePath(p); }
    GdipDeletePen(pen);
}

/* ------------------------------------------------------------------ */
/* 法阵                                                                */
/* ------------------------------------------------------------------ */
typedef struct { int n; float x[6], y[6]; } RuneLine;
typedef struct { int n; RuneLine l[5]; } RuneDef;
static RuneDef FATE_RUNES[12];
static int runes_ready = 0;

/* 12 个符文的折线定义（每个分号分隔一组折线，组内为 x,y 点列） */
static const char *RUNE_SRC[12] = {
    "-2.6,-5 -2.6,5; -2.6,-2.8 2.4,-0.4; -2.6,0.2 2.4,2.6",
    "-2.6,-5 -2.6,5; -2.6,1.8 2.2,-1.8; 2.2,-1.8 2.2,4.8",
    "-2.8,-5 -2.8,5; -2.8,-1.4 2.2,-3.4 2.2,2.8 -2.8,0.6",
    "-2.6,-5 -2.6,5; 2.4,-5 2.4,5; -2.6,-2.4 2.4,0",
    "-2.8,4.4 -2.8,-1.2 2.6,-4.8 2.6,0.4 0,1.8 -2.8,4.4",
    "-3.1,-4.8 3.1,-1.6 -3.1,1.6 3.1,4.8",
    "0,-5.4 3.2,0 0,5.4 -3.2,0 0,-5.4; 0,-1.4 0,1.4",
    "-3,-4.6 0,-1.2 3,-4.6; 0,-1.2 0,5.2; 2.1,1.6 0,3.5 -2.1,1.6",
    "-2.6,-5 -2.6,0.2 2.6,-3.2 2.6,5",
    "-3,-3.4 3,-3.4 -3,1.4 3,1.4; 0,-5.2 0,5.2",
    "0,-5.2 3.1,0 0,5.2 -3.1,0; -1.5,0 1.5,0",
    "-2.8,-5 -2.8,5; -2.8,-4.6 3,-0.4 -2.8,3.4"
};

static void parse_runes(void) {
    int i;
    if (runes_ready) return;
    runes_ready = 1;
    for (i = 0; i < 12; i++) {
        const char *p = RUNE_SRC[i];
        int nl = 0;
        while (*p && nl < 5) {
            RuneLine *ln = &FATE_RUNES[i].l[nl];
            const char *e = strchr(p, ';');
            const char *end = e ? e : p + strlen(p);
            int np = 0;
            while (p < end && np < 6) {
                char *q = NULL;
                float x, y;
                x = strtof(p, &q);
                if (q == p) break;
                p = q;
                while (p < end && (*p == ',' || *p == ' ')) p++;
                y = strtof(p, &q);
                if (q == p) break;
                p = q;
                while (p < end && *p == ' ') p++;
                ln->x[np] = x; ln->y[np] = y; np++;
            }
            ln->n = np;
            nl++;
            if (!e) break;
            p = e + 1;
            while (*p == ' ') p++;
        }
        FATE_RUNES[i].n = nl;
    }
}

static void rune_points(int idx, int line, float *ox, float *oy, int *n) {
    const RuneLine *pl = &FATE_RUNES[idx].l[line];
    int i;
    *n = pl->n;
    for (i = 0; i < pl->n && i < 6; i++) { ox[i] = pl->x[i]; oy[i] = pl->y[i]; }
}

static void draw_runes(GpGraphics *g, int glow, const int *order) {
    int i, k, j;
    GpPen *pen = make_pen(glow ? argb(255, 107, 125, 0.26f) : argb(255, 218, 224, 0.92f), glow ? 3.3f : 1.05f, 1);
    for (i = 0; i < 12; i++) {
        float a = i / 12.0f * TAU + (float)M_PI / 12.0f;
        GpPath *path = NULL;
        GraphicsState st;
        int ri = order ? order[i] : i;
        GdipSaveGraphics(g, &st);
        GdipTranslateWorldTransform(g, cosf(a) * 66.0f, sinf(a) * 66.0f, MatrixOrderPrepend);
        GdipRotateWorldTransform(g, (a + (float)M_PI / 2.0f) * 180.0f / (float)M_PI, MatrixOrderPrepend);
        GdipCreatePath(FillModeAlternate, &path);
        for (k = 0; k < FATE_RUNES[ri].n; k++) {
            float ox[6], oy[6];
            int n = 0;
            rune_points(ri, k, ox, oy, &n);
            GdipStartPathFigure(path);
            for (j = 1; j < n; j++) {
                GdipAddPathLine(path, ox[j - 1], oy[j - 1], ox[j], oy[j]);
            }
        }
        GdipDrawPath(g, pen, path);
        GdipDeletePath(path);
        GdipRestoreGraphics(g, st);
    }
    GdipDeletePen(pen);
}

static void build_circle_sprite(Surf *s, const int *order) {
    Gfx x;
    GraphicsState st;
    int i;
    static const GlowStop halo[4] = {
        { 0.00f, 227 / 255.0f, 38 / 255.0f, 63 / 255.0f, 0.15f },
        { 0.42f, 227 / 255.0f, 38 / 255.0f, 63 / 255.0f, 0.07f },
        { 0.72f, 255 / 255.0f, 82 / 255.0f, 104 / 255.0f, 0.06f },
        { 1.00f, 255 / 255.0f, 82 / 255.0f, 104 / 255.0f, 0.00f }
    };
    /* 环光：原 48→108 逻辑半径（精灵 2px/逻辑 → 96→216），t 映射到 0..1 总半径 216 */
    static const GlowStop ring[6] = {
        { 0.0000f, 255 / 255.0f, 82 / 255.0f, 104 / 255.0f, 0.00f },
        { 0.4444f, 255 / 255.0f, 82 / 255.0f, 104 / 255.0f, 0.00f },
        { 0.6111f, 255 / 255.0f, 82 / 255.0f, 104 / 255.0f, 0.07f },
        { 0.7222f, 255 / 255.0f, 116 / 255.0f, 134 / 255.0f, 0.19f },
        { 0.8556f, 227 / 255.0f, 38 / 255.0f, 63 / 255.0f, 0.08f },
        { 1.0000f, 227 / 255.0f, 38 / 255.0f, 63 / 255.0f, 0.00f }
    };
    s->w = CIRCLE_SPR; s->h = CIRCLE_SPR;
    s->px = (uint32_t *)calloc((size_t)s->w * s->h, sizeof(uint32_t));
    sprite_radial(s, 224.0f, 224.0f, 224.0f, 224.0f, halo, 4, 1);
    sprite_radial(s, 224.0f, 224.0f, 216.0f, 216.0f, ring, 6, 1);
    x = gfx_begin(s);
    GdipTranslateWorldTransform(x.g, 224.0f, 224.0f, MatrixOrderPrepend);
    GdipScaleWorldTransform(x.g, 2.0f, 2.0f, MatrixOrderPrepend);

    /* 符文（裁剪在 r=75.2 内） */
    GdipSaveGraphics(x.g, &st);
    {
        GpPath *clip = NULL;
        GdipCreatePath(FillModeAlternate, &clip);
        GdipAddPathEllipse(clip, -75.2f, -75.2f, 150.4f, 150.4f);
        GdipSetClipPath(x.g, clip, CombineModeIntersect);
        GdipDeletePath(clip);
    }
    draw_runes(x.g, 1, order);
    draw_runes(x.g, 0, order);
    for (i = 0; i < 12; i++) {
        float a = (i + 0.5f) / 12.0f * TAU + (float)M_PI / 12.0f;
        fill_circle(x.g, cosf(a) * 66.2f, sinf(a) * 66.2f, 0.8f, argb_hex("#ffb3bd", 0.66f));
    }
    stroke_reg_poly(x.g, 0, 0, 50, 4, 0, argb_hex("#ff9aa8", 0.68f), 1.15f);
    stroke_reg_poly(x.g, 0, 0, 50, 4, (float)M_PI / 4.0f, argb_hex("#ffd6dc", 0.46f), 1.0f);
    stroke_circle(x.g, 0, 0, 38, argb_hex("#ff6b7d", 0.70f), 1.1f, 0);
    stroke_reg_poly(x.g, 0, 0, 38, 4, (float)M_PI / 4.0f, argb_hex("#ff9aa8", 0.42f), 0.9f);
    GdipRestoreGraphics(x.g, st);

    /* 外圈与弧光 */
    stroke_circle(x.g, 0, 0, 76, argb_hex("#e3263f", 0.20f), 9.0f, 0);
    stroke_circle(x.g, 0, 0, 76, argb_hex("#ff7385", 0.96f), 2.0f, 0);
    stroke_arc(x.g, 0, 0, 76, -2.45f, -1.55f, argb_hex("#e3263f", 0.34f), 5.0f, 1);
    stroke_arc(x.g, 0, 0, 76, 0.62f, 1.52f, argb_hex("#e3263f", 0.34f), 5.0f, 1);
    stroke_arc(x.g, 0, 0, 76, -2.4f, -1.6f, argb(255, 238, 241, 0.95f), 2.1f, 1);
    stroke_arc(x.g, 0, 0, 76, 0.67f, 1.47f, argb(255, 238, 241, 0.95f), 2.1f, 1);
    stroke_circle(x.g, 0, 0, 56, argb_hex("#ff6b7d", 0.18f), 5.0f, 0);
    stroke_circle(x.g, 0, 0, 56, argb_hex("#ffd0d7", 0.96f), 1.6f, 0);

    gfx_end(&x);
}

/* ------------------------------------------------------------------ */
/* 蝙蝠路径（与 Canvas Path2D 相同）                                     */
/* ------------------------------------------------------------------ */
static const char *BAT_D =
    "M461.205333 191.701333l10.154667 52.544h81.28l10.154667-52.544c10.154667 35.029333 30.485333 111.424 30.485333 136.64 37.248-3.498667 109.717333-29.44 101.589333-105.109333 0-10.517333-8.149333-35.754667-40.64-52.565333 91.413333 21.034667 276.309333 121.941333 284.437334 357.418666-60.949333-38.549333-186.922667-67.285333-203.178667 126.144-37.248-63.082667-123.925333-155.584-172.693333-21.034666C545.856 692.757333 512 828.714667 512 896c0-67.285333-33.856-203.242667-50.794667-262.805333-48.768-134.549333-135.466667-42.026667-172.693333 21.034666-16.256-193.429333-142.229333-164.693333-203.178667-126.144C93.461333 292.608 278.357333 191.701333 369.770667 170.666667c-32.490667 16.810667-40.64 42.048-40.64 52.565333-8.106667 75.690667 64.341333 101.610667 101.589333 105.109333 0-25.216 20.330667-101.610667 30.485333-136.64z";

static void build_bat_sprite(Surf *s) {
    Gfx x;
    GpPath *bat;
    ARGB cols[4]; REAL pos[4];
    GpLineGradient *lg;
    s->w = s->h = BAT_SPR;
    s->px = (uint32_t *)calloc((size_t)s->w * s->h, sizeof(uint32_t));
    x = gfx_begin(s);
    GdipScaleWorldTransform(x.g, 0.5f, 0.5f, MatrixOrderPrepend);
    bat = path_from_svg(BAT_D);

    /* 外发光描边 */
    {
        GpPen *p1 = make_pen(argb(255, 82, 104, 0.14f), 86.0f, 0);
        GpPen *p2 = make_pen(argb(255, 130, 148, 0.13f), 50.0f, 0);
        GdipDrawPath(x.g, p1, bat);
        GdipDrawPath(x.g, p2, bat);
        GdipDeletePen(p1); GdipDeletePen(p2);
    }
    /* 主体渐变 */
    cols[0] = argb_hex("#f04b61", 1); cols[1] = argb_hex("#d8223f", 1); cols[2] = argb_hex("#a0152d", 1); cols[3] = argb_hex("#540c1c", 1);
    pos[0] = 0.0f; pos[1] = 0.3f; pos[2] = 0.66f; pos[3] = 1.0f;
    lg = line_grad(0, 170, 0, 900, cols, pos, 4);
    GdipFillPath(x.g, (GpBrush *)lg, bat);
    GdipDeleteBrush((GpBrush *)lg);
    {
        GpPen *p = make_pen(argb(255, 166, 180, 0.94f), 17.0f, 0);
        GdipDrawPath(x.g, p, bat);
        GdipDeletePen(p);
    }
    /* 翼骨弧线 */
    {
        GpPath *d = NULL;
        GpPen *p = make_pen(argb(255, 190, 202, 0.30f), 10.0f, 1);
        GdipCreatePath(FillModeAlternate, &d);
        GdipStartPathFigure(d); GdipAddPathBezier(d, 410, 392, 320, 306, 224, 294, 138, 452);
        GdipStartPathFigure(d); GdipAddPathBezier(d, 614, 392, 704, 306, 800, 294, 886, 452);
        GdipStartPathFigure(d); GdipAddPathLine(d, 414, 430, 330, 548);
        GdipStartPathFigure(d); GdipAddPathLine(d, 610, 430, 694, 548);
        GdipDrawPath(x.g, p, d);
        GdipDeletePen(p); GdipDeletePath(d);
    }
    /* 眼窝与眼睛 */
    fill_circle(x.g, 481, 311, 28, argb(255, 154, 168, 0.20f));
    fill_circle(x.g, 543, 311, 28, argb(255, 154, 168, 0.20f));
    fill_svg_solid(x.g, "M466 300 Q482 306 495 317 Q480 322 469 311 Z", argb_hex("#ffe4e9", 1), 0, 0);
    fill_svg_solid(x.g, "M558 300 Q542 306 529 317 Q544 322 555 311 Z", argb_hex("#ffe4e9", 1), 0, 0);
    GdipDeletePath(bat);
    gfx_end(&x);
}

static void build_giant_sprite(Surf *s) {
    Gfx x;
    GpPath *bat;
    ARGB cols[3]; REAL pos[3];
    GpLineGradient *lg;
    static const GlowStop mist[3] = {
        { 0.00f, 227 / 255.0f, 38 / 255.0f, 63 / 255.0f, 0.18f },
        { 0.45f, 179 / 255.0f, 20 / 255.0f, 44 / 255.0f, 0.10f },
        { 1.00f, 126 / 255.0f, 16 / 255.0f, 36 / 255.0f, 0.00f }
    };
    s->w = s->h = GIANT_SPR;
    s->px = (uint32_t *)calloc((size_t)s->w * s->h, sizeof(uint32_t));
    /* 红雾（烘焙进精灵） */
    sprite_radial(s, 384.0f, 384.0f, 336.0f, 336.0f, mist, 3, 1);
    x = gfx_begin(s);
    /* 蝙蝠（0.51 px / 单位，中心对齐 384,384） */
    {
        GraphicsState st;
        GdipSaveGraphics(x.g, &st);
        GdipTranslateWorldTransform(x.g, 384.0f, 384.0f, MatrixOrderPrepend);
        GdipScaleWorldTransform(x.g, 0.51f, 0.51f, MatrixOrderPrepend);
        GdipTranslateWorldTransform(x.g, -512.0f, -536.0f, MatrixOrderPrepend);
        bat = path_from_svg(BAT_D);
        {
            GpPen *p = make_pen(argb(255, 82, 104, 0.16f), 70.0f, 0);
            GdipDrawPath(x.g, p, bat);
            GdipDeletePen(p);
        }
        cols[0] = argb(255, 122, 142, 0.58f); cols[1] = argb(227, 38, 63, 0.46f); cols[2] = argb(86, 12, 28, 0.34f);
        pos[0] = 0.0f; pos[1] = 0.45f; pos[2] = 1.0f;
        lg = line_grad(0, 180, 0, 900, cols, pos, 3);
        GdipFillPath(x.g, (GpBrush *)lg, bat);
        GdipDeleteBrush((GpBrush *)lg);
        {
            GpPen *p = make_pen(argb(255, 174, 187, 0.88f), 17.0f, 0);
            GdipDrawPath(x.g, p, bat);
            GdipDeletePen(p);
        }
        {
            GpPath *d = NULL;
            GpPen *p = make_pen(argb(255, 224, 231, 0.42f), 10.0f, 1);
            GdipCreatePath(FillModeAlternate, &d);
            GdipStartPathFigure(d); GdipAddPathBezier(d, 410, 392, 320, 306, 224, 294, 138, 452);
            GdipStartPathFigure(d); GdipAddPathBezier(d, 614, 392, 704, 306, 800, 294, 886, 452);
            GdipDrawPath(x.g, p, d);
            GdipDeletePen(p); GdipDeletePath(d);
        }
        fill_svg_solid(x.g, "M466 300 Q482 306 495 317 Q480 322 469 311 Z", argb(255, 236, 240, 0.92f), 0, 0);
        fill_svg_solid(x.g, "M558 300 Q542 306 529 317 Q544 322 555 311 Z", argb(255, 236, 240, 0.92f), 0, 0);
        GdipDeletePath(bat);
        GdipRestoreGraphics(x.g, st);
    }
    gfx_end(&x);
}

/* ------------------------------------------------------------------ */
/* 冈格尼尔                                                            */
/* ------------------------------------------------------------------ */
static void build_gun_sprite(Surf *s) {
    Gfx x;
    ARGB sideC[6], shaftC[6];
    REAL sideP[6] = { 0.0f, 0.15f, 0.38f, 0.55f, 0.82f, 1.0f };
    REAL shaftP[5] = { 0.0f, 0.28f, 0.56f, 0.78f, 1.0f };
    GpLineGradient *side, *shaft;
    int i;
    s->w = GUN_W; s->h = GUN_H;
    s->px = (uint32_t *)calloc((size_t)s->w * s->h, sizeof(uint32_t));
    {
        /* 枪身底光：中心 (80,420) 逻辑 → 精灵 (160,840)，椭圆半径 48×382 逻辑 → 96×764 精灵像素 */
        static const GlowStop gbase[2] = {
            { 0.00f, 255 / 255.0f, 82 / 255.0f, 104 / 255.0f, 0.16f },
            { 1.00f, 255 / 255.0f, 82 / 255.0f, 104 / 255.0f, 0.00f }
        };
        sprite_radial(s, 160.0f, 840.0f, 96.0f, 764.0f, gbase, 2, 1);
    }
    x = gfx_begin(s);
    GdipScaleWorldTransform(x.g, 2.0f, 2.0f, MatrixOrderPrepend);

    sideC[0] = argb_hex("#ff5661", 1); sideC[1] = argb_hex("#eb1c2c", 1); sideC[2] = argb_hex("#bf1020", 1);
    sideC[3] = argb_hex("#760913", 1); sideC[4] = argb_hex("#4c0710", 1); sideC[5] = argb_hex("#8e0d18", 1);
    shaftC[0] = argb_hex("#4d0611", 1); shaftC[1] = argb_hex("#e11a28", 1); shaftC[2] = argb_hex("#ff4d58", 1);
    shaftC[3] = argb_hex("#b30f1d", 1); shaftC[4] = argb_hex("#4a0610", 1);
    side = line_grad(44, 0, 116, 0, sideC, sideP, 6);
    shaft = line_grad(76, 0, 84, 0, shaftC, shaftP, 5);

    /* 两侧下弯尖刃 */
    fill_svg(x.g, "M62 120 C53 132 47 147 45.5 162 C44.5 176 45.5 187 48.5 196 C49 183 52 168 58.5 156 C62 150 67 146 72 144 C68 138 65 130 62 120 Z", (GpBrush *)side, argb_hex("#ff9aa8", 1), 1.1f);
    fill_svg(x.g, "M98 120 C107 132 113 147 114.5 162 C115.5 176 114.5 187 111.5 196 C111 183 108 168 101.5 156 C98 150 93 146 88 144 C92 138 95 130 98 120 Z", (GpBrush *)side, argb_hex("#ff9aa8", 1), 1.1f);
    stroke_svg(x.g, "M59 128 C51 142 48 154 47.5 168 M101 128 C109 142 112 154 112.5 168", argb_hex("#ffd6dc", 0.55f), 0.8f, 1);

    /* 中央带镂空的长刃 */
    fill_svg(x.g, "M80 36 C74.5 55 70 72 65.5 90 C61 106 58 116 57 126 C57 134 66 145 69 156 C71.5 168 73 186 74 204 L80 204 L80 144 C78.2 136 77 126 76.5 114 C76 102 77.3 92 80 84 Z", (GpBrush *)side, argb_hex("#ff9aa8", 1), 1.1f);
    fill_svg(x.g, "M80 36 C85.5 55 90 72 94.5 90 C99 106 102 116 103 126 C103 134 94 145 91 156 C88.5 168 87 186 86 204 L80 204 L80 144 C81.8 136 83 126 83.5 114 C84 102 82.7 92 80 84 Z", (GpBrush *)side, argb_hex("#ff9aa8", 1), 1.1f);
    stroke_svg(x.g, "M80 42 L80 84", argb_hex("#ffb3bd", 0.65f), 1.1f, 1);
    stroke_svg(x.g, "M65 98 C67 112 66 124 61 138", argb_hex("#ffe4e9", 0.42f), 0.9f, 1);
    stroke_svg(x.g, "M76.6 90 C75.8 104 76.2 120 78 138 M83.4 90 C84.2 104 83.8 120 82 138", argb_hex("#ffd6dc", 0.38f), 0.55f, 1);

    /* 刃颈与上箍 */
    fill_svg(x.g, "M74.6 198 L85.4 198 L83.4 215 L76.6 215 Z", (GpBrush *)shaft, argb_hex("#ff9aa8", 1), 1.0f);
    fill_svg(x.g, "M71.8 212 L88.2 212 L86.2 221 L73.8 221 Z", (GpBrush *)shaft, argb_hex("#ffb3bd", 1), 1.1f);

    /* 上段菱形编结 */
    {
        GpSolidFill *dark = solid_brush(argb_hex("#3e0710", 1));
        GdipFillRectangle(x.g, (GpBrush *)dark, 75.2f, 223.0f, 9.6f, 76.0f);
        GdipDeleteBrush((GpBrush *)dark);
    }
    fill_svg(x.g, "M72 220 H88 L86.4 226 H73.6 Z", (GpBrush *)shaft, argb_hex("#ff9aa8", 1), 1.0f);
    for (i = 0; i < 6; i++) {
        float dy = 229.5f + i * 12.5f;
        fill_reg_poly(x.g, 74.3f, dy, 5.8f, 4, 0, argb_hex("#b30f1d", 1));
        stroke_reg_poly(x.g, 74.3f, dy, 5.8f, 4, 0, argb_hex("#ffc1ca", 1), 0.9f);
        fill_reg_poly(x.g, 85.7f, dy, 5.8f, 4, 0, argb_hex("#b30f1d", 1));
        stroke_reg_poly(x.g, 85.7f, dy, 5.8f, 4, 0, argb_hex("#ffc1ca", 1), 0.9f);
    }
    {
        GpSolidFill *sb = solid_brush(0xF5FF4D58); /* 近似 shaft 中段色 */
        GdipFillRectangle(x.g, (GpBrush *)sb, 78.2f, 224.0f, 3.6f, 74.0f);
        GdipDeleteBrush((GpBrush *)sb);
    }
    fill_svg(x.g, "M73.5 296 H86.5 L88 302 H72 Z", (GpBrush *)shaft, argb_hex("#ff9aa8", 1), 1.0f);

    /* 细长枪杆 */
    fill_svg(x.g, "M76.6 301 H83.4 C83.8 400 83.8 520 83 628 H77 C76.2 520 76.2 400 76.6 301 Z", (GpBrush *)shaft, argb_hex("#7f0a15", 1), 0.6f);
    stroke_svg(x.g, "M78.9 307 C79 400 79 520 78.7 624", argb_hex("#ff9aa8", 0.62f), 0.8f, 1);

    /* 下段菱形编结 */
    {
        GpSolidFill *dark = solid_brush(argb_hex("#3e0710", 1));
        GdipFillRectangle(x.g, (GpBrush *)dark, 75.2f, 627.0f, 9.6f, 76.0f);
        GdipDeleteBrush((GpBrush *)dark);
    }
    fill_svg(x.g, "M72 624 H88 L86.4 630 H73.6 Z", (GpBrush *)shaft, argb_hex("#ff9aa8", 1), 1.0f);
    for (i = 0; i < 6; i++) {
        float dy = 637.0f + i * 12.5f;
        fill_reg_poly(x.g, 74.3f, dy, 5.8f, 4, 0, argb_hex("#b30f1d", 1));
        stroke_reg_poly(x.g, 74.3f, dy, 5.8f, 4, 0, argb_hex("#ffc1ca", 1), 0.9f);
        fill_reg_poly(x.g, 85.7f, dy, 5.8f, 4, 0, argb_hex("#b30f1d", 1));
        stroke_reg_poly(x.g, 85.7f, dy, 5.8f, 4, 0, argb_hex("#ffc1ca", 1), 0.9f);
    }
    {
        GpSolidFill *sb = solid_brush(0xF5FF4D58);
        GdipFillRectangle(x.g, (GpBrush *)sb, 78.2f, 628.0f, 3.6f, 73.0f);
        GdipDeleteBrush((GpBrush *)sb);
    }
    fill_svg(x.g, "M73.5 699 H86.5 L88 705 H72 Z", (GpBrush *)shaft, argb_hex("#ff9aa8", 1), 1.0f);

    /* 尾杆、箍环与锥形尾尖 */
    fill_svg(x.g, "M77 704 H83 L84 740 H76 Z", (GpBrush *)shaft, argb_hex("#7f0a15", 1), 0.6f);
    stroke_svg(x.g, "M78.8 707 L78.4 738", argb_hex("#ff9aa8", 0.6f), 0.75f, 1);
    fill_svg(x.g, "M73 739 H87 L85 746 H75 Z", (GpBrush *)shaft, argb_hex("#ff9aa8", 1), 1.0f);
    fill_svg(x.g, "M80 806 L87 766 C88.5 758 88 752 86.5 750 L73.5 750 C72 752 71.5 758 73 766 Z", (GpBrush *)side, argb_hex("#ff9aa8", 1), 1.1f);
    stroke_svg(x.g, "M77.5 757 C76.5 771 78 790 80 803", argb_hex("#ffd6dc", 0.6f), 0.9f, 1);

    GdipDeleteBrush((GpBrush *)side);
    GdipDeleteBrush((GpBrush *)shaft);
    gfx_end(&x);
}

/* ------------------------------------------------------------------ */
/* 花瓣 / 弹幕 / 星火                                                   */
/* ------------------------------------------------------------------ */
static const char *PETAL_COLS[4] = { "#a60f2a", "#e63c56", "#ff9aa8", "#7e1024" };
static const char *BULLET_COLS[4] = { "#ff3350", "#ff6b7d", "#ffd6dc", "#e3263f" };
static const char *SPARK_COLS[3] = { "#ff9aa8", "#fff1e2", "#ff7a8a" };

static void build_petal_sprite(Surf *s, const char *hex) {
    Gfx x;
    GpPath *p = NULL;
    GraphicsState st;
    s->w = 64; s->h = 56;
    s->px = (uint32_t *)calloc((size_t)s->w * s->h, sizeof(uint32_t));
    x = gfx_begin(s);
    GdipTranslateWorldTransform(x.g, 32, 28, MatrixOrderPrepend);
    GdipScaleWorldTransform(x.g, 3.0f, 3.0f, MatrixOrderPrepend);
    /* sz = 8 参考尺寸 */
    GdipCreatePath(FillModeAlternate, &p);
    GdipStartPathFigure(p);
    GdipAddPathBezier(p, -8, 0, -2, -6.4f, 5.2f, -4.96f, 8, 0);
    GdipAddPathBezier(p, 8, 0, 5.2f, 4.96f, -2, 6.4f, -8, 0);
    GdipClosePathFigure(p);
    {
        GpSolidFill *b = solid_brush(argb_hex(hex, 1));
        GdipFillPath(x.g, (GpBrush *)b, p);
        GdipDeleteBrush((GpBrush *)b);
    }
    GdipDeletePath(p);
    GdipSaveGraphics(x.g, &st);
    stroke_svg(x.g, "M-4.8 0 L4.96 0", argb(255, 225, 220, 0.35f), 0.7f, 0);
    GdipRestoreGraphics(x.g, st);
    gfx_end(&x);
}

static void build_bullet_sprite(Surf *s, const char *hex) {
    Gfx x;
    s->w = s->h = 96;
    s->px = (uint32_t *)calloc((size_t)s->w * s->h, sizeof(uint32_t));
    x = gfx_begin(s);
    fill_circle(x.g, 48, 48, 48.0f, argb_hex(hex, 0.20f));
    fill_circle(x.g, 48, 48, 16.98f, argb_hex(hex, 0.95f));
    fill_circle(x.g, 48, 48, 9.23f, argb_hex("#fff0e8", 0.92f));
    gfx_end(&x);
}

static void build_spark_sprite(Surf *s, const char *hex) {
    Gfx x;
    s->w = s->h = 64;
    s->px = (uint32_t *)calloc((size_t)s->w * s->h, sizeof(uint32_t));
    x = gfx_begin(s);
    GdipTranslateWorldTransform(x.g, 32, 32, MatrixOrderPrepend);
    GdipScaleWorldTransform(x.g, 3.0f, 3.0f, MatrixOrderPrepend);
    fill_circle(x.g, 0, 0, 3.0f, argb_hex(hex, 0.22f));
    fill_reg_poly(x.g, 0, 0, 1.0f, 4, (float)M_PI / 4.0f, argb_hex(hex, 0.94f));
    gfx_end(&x);
}

/* ------------------------------------------------------------------ */
void sprites_init(void) {
    int v, i;
    memset(&SP, 0, sizeof(SP));
    parse_runes();
    for (v = 0; v < CIRCLE_VARIANTS; v++) {
        int order[12];
        for (i = 0; i < 12; i++) order[i] = i;
        for (i = 11; i > 0; i--) {
            int j = rndi(i + 1), t = order[i]; order[i] = order[j]; order[j] = t;
        }
        build_circle_sprite(&SP.circle[v], order);
    }
    build_bat_sprite(&SP.bat);
    build_giant_sprite(&SP.giant);
    build_gun_sprite(&SP.gun);
    for (i = 0; i < 4; i++) {
        build_petal_sprite(&SP.petal[i], PETAL_COLS[i]);
        build_bullet_sprite(&SP.bullet[i], BULLET_COLS[i]);
    }
    for (i = 0; i < 3; i++) build_spark_sprite(&SP.spark[i], SPARK_COLS[i]);
}

void sprites_free(void) {
    int i;
    for (i = 0; i < CIRCLE_VARIANTS; i++) surf_free(&SP.circle[i]);
    surf_free(&SP.bat);
    surf_free(&SP.giant);
    surf_free(&SP.gun);
    for (i = 0; i < 4; i++) { surf_free(&SP.petal[i]); surf_free(&SP.bullet[i]); }
    for (i = 0; i < 3; i++) surf_free(&SP.spark[i]);
}