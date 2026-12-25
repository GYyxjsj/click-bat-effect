/* 绯红夜想 · 原生 C 版：特效模拟与每帧渲染管线（全部精灵已在启动时预渲染） */
#include "native.h"

#define HOLD_AIM_SEC 0.12f
#define MAX_CIRCLES 4
#define MAX_GIANTS 3
#define MAX_BULLETS 70
#define MAX_BATS 24
#define MAX_PETALS 38
#define MAX_SPARKS 48
#define MAX_SPEARS 4

typedef struct { float x, y, age, life, rot, scale, spin; int variant; } CircleObj;
typedef struct { float x, y, vx, vy, r, life, max; int col; } BulletObj;
typedef struct { float x, y, vx, vy, scale, phase, age, life, max, turn; int dir; } BatObj;
typedef struct { float x, y, vx, vy, rot, vr, size, life, max, phase; int col; } PetalObj;
typedef struct { float x, y, vx, vy, r, life, max; int col; } SparkObj;
typedef struct { float x, y, age, life, rot, scale, beatRate; int dir; } GiantObj;
typedef struct { float x, y, vx, vy, angle, age, life, power, scale; } SpearObj;
typedef struct { int active; float x, y, age; } ChargeObj;

static CircleObj circles[MAX_CIRCLES]; static int nCircles = 0;
static GiantObj giants[MAX_GIANTS]; static int nGiants = 0;
static BulletObj bullets[MAX_BULLETS]; static int nBullets = 0;
static BatObj bats[MAX_BATS]; static int nBats = 0;
static PetalObj petals[MAX_PETALS]; static int nPetals = 0;
static SparkObj sparks[MAX_SPARKS]; static int nSparks = 0;
static SpearObj spears[MAX_SPEARS]; static int nSpears = 0;
static ChargeObj charge;
static float PX = 0, PY = 0;
static int clicks = 0;

static const char *BULLET_HEX[4] = { "#ff3350", "#ff6b7d", "#ffd6dc", "#e3263f" };

/* ---------------- 静态 GDI+ 小工具 ---------------- */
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

static void stroke_circle(GpGraphics *g, float x, float y, float r, ARGB col, float w) {
    GpPen *p = make_pen(col, w, 0);
    GdipDrawEllipse(g, p, x - r, y - r, 2 * r, 2 * r);
    GdipDeletePen(p);
}

static void radial_fill(GpGraphics *g, float cx, float cy, float r, ARGB inner, ARGB outer) {
    GpPath *p = NULL;
    GpPathGradient *pg = NULL;
    GpPointF c;
    INT cnt = 1;
    if (r <= 0) return;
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

static void radial_fill3(GpGraphics *g, float cx, float cy, float r, ARGB c0, ARGB c1, ARGB c2, float p1) {
    GpPath *p = NULL;
    GpPathGradient *pg = NULL;
    GpPointF c;
    INT cnt = 1;
    ARGB cols[3]; REAL pos[3];
    if (r <= 0) return;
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

static GpLineGradient *line_grad(float x1, float y1, float x2, float y2, const ARGB *cols, const float *pos, int n) {
    GpPointF a, b;
    GpLineGradient *br = NULL;
    a.X = x1; a.Y = y1; b.X = x2; b.Y = y2;
    GdipCreateLineBrush(&a, &b, cols[0], cols[n - 1], WrapModeTile, &br);
    if (n > 2) GdipSetLinePresetBlend(br, cols, pos, n);
    return br;
}

/* 直接向加法层写入椭圆径向光（预乘像素加法），避免 GDI+ PathGradient 的硬边/失效问题 */
typedef struct { float t; float r, g, b, a; } FxGlowStop;

static void fx_add_radial(Surf *s, float cx, float cy, float rx, float ry, float rot,
                          const FxGlowStop *st, int ns, float mul) {
    float maxr = rx > ry ? rx : ry;
    float cs = cosf(rot), sn = sinf(rot);
    int x0 = (int)floorf(cx - maxr), x1 = (int)ceilf(cx + maxr);
    int y0 = (int)floorf(cy - maxr), y1 = (int)ceilf(cy + maxr);
    int y, x, k;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > s->w) x1 = s->w;
    if (y1 > s->h) y1 = s->h;
    if (rx <= 0 || ry <= 0 || mul <= 0.003f) return;
    for (y = y0; y < y1; y++) {
        float dy = (float)y + 0.5f - cy;
        uint32_t *row = s->px + (size_t)y * s->w;
        for (x = x0; x < x1; x++) {
            float dx = (float)x + 0.5f - cx;
            float lx = dx * cs + dy * sn;
            float ly = -dx * sn + dy * cs;
            float nx = lx / rx, ny = ly / ry;
            float d = sqrtf(nx * nx + ny * ny);
            float span, f, a, r, g, b;
            unsigned A, R, G, B;
            if (d >= 1.0f) continue;
            k = 0;
            while (k < ns - 2 && d > st[k + 1].t) k++;
            span = st[k + 1].t - st[k].t;
            f = span > 1e-6f ? (d - st[k].t) / span : 0.0f;
            if (f < 0) f = 0;
            if (f > 1) f = 1;
            a = (st[k].a + (st[k + 1].a - st[k].a) * f) * mul;
            if (a <= 0.002f) continue;
            r = (st[k].r + (st[k + 1].r - st[k].r) * f) * a;
            g = (st[k].g + (st[k + 1].g - st[k].g) * f) * a;
            b = (st[k].b + (st[k + 1].b - st[k].b) * f) * a;
            A = (unsigned)(a * 255.0f + 0.5f);
            R = (unsigned)(r * 255.0f + 0.5f);
            G = (unsigned)(g * 255.0f + 0.5f);
            B = (unsigned)(b * 255.0f + 0.5f);
            row[x] = px_add(row[x], (A << 24) | (R << 16) | (G << 8) | B);
        }
    }
}

/* ---------------- 状态 ---------------- */
void fx_clear(void) {
    charge.active = 0;
    nCircles = nGiants = nBullets = nBats = nPetals = nSparks = nSpears = 0;
    clicks = 0;
}

void fx_cursor(float x, float y) { PX = x; PY = y; }

void fx_init(void) {
    memset(&charge, 0, sizeof(charge));
    fx_clear();
}

static void push_circle(const CircleObj *o) {
    if (nCircles >= MAX_CIRCLES) { memmove(&circles[0], &circles[1], (MAX_CIRCLES - 1) * sizeof(CircleObj)); nCircles = MAX_CIRCLES - 1; }
    circles[nCircles++] = *o;
}
static void push_giant(const GiantObj *o) {
    if (nGiants >= MAX_GIANTS) { memmove(&giants[0], &giants[1], (MAX_GIANTS - 1) * sizeof(GiantObj)); nGiants = MAX_GIANTS - 1; }
    giants[nGiants++] = *o;
}
#define PUSH_CAP(arr, n, cap, obj) do { \
    if ((n) < (cap)) (arr)[(n)++] = (obj); \
    else { memmove(&(arr)[0], &(arr)[1], ((cap) - 1) * sizeof((arr)[0])); (arr)[(cap) - 1] = (obj); } \
} while (0)

static void add_spark(float x, float y, float vx, float vy, float r, float life, int col) {
    SparkObj s;
    s.x = x; s.y = y; s.vx = vx; s.vy = vy; s.r = r; s.life = life; s.max = life; s.col = col;
    PUSH_CAP(sparks, nSparks, MAX_SPARKS, s);
}

/* ---------------- 触发 ---------------- */
void fx_left(float x, float y) {
    float u = UIS;
    int i;
    clicks++;
    {
        CircleObj o;
        float spin = rndf(0.40f, 0.90f) * (rndi(2) == 0 ? 1.0f : -1.0f);
        o.x = x; o.y = y; o.age = 0;
        o.life = rndf(1.05f, 1.45f);
        o.rot = rndf(0, TAU);
        o.scale = rndf(0.80f, 1.20f);
        o.spin = spin;
        o.variant = rndi(CIRCLE_VARIANTS);
        push_circle(&o);
    }
    {
        int nBul = 10 + rndi(9), i0;
        float a0 = rndf(0, TAU), bulge = rndi(100) < 35 ? 1.22f : 1.0f;
        for (i0 = 0; i0 < nBul; i0++) {
            BulletObj q;
            float a = (float)i0 / nBul * TAU + a0 + rndf(-0.14f, 0.14f);
            float off = rndf(8, 26) * u;
            float sp = rndf(55, 185) * (i0 % 4 == 0 ? bulge : 1.0f) * u;
            q.x = x + cosf(a) * off; q.y = y + sinf(a) * off;
            q.vx = cosf(a) * sp; q.vy = sinf(a) * sp;
            q.r = rndf(1.9f, 4.8f);
            q.life = rndf(0.75f, 1.32f); q.max = 1.32f;
            q.col = rndi(4);
            PUSH_CAP(bullets, nBullets, MAX_BULLETS, q);
        }
    }
    {
        int nBat = 4 + rndi(6), i0;
        float b0 = rndf(0, TAU);
        for (i0 = 0; i0 < nBat; i0++) {
            BatObj q;
            float a = (float)i0 / nBat * TAU + b0 + rndf(-0.4f, 0.4f);
            float sp = rndf(50, 128) * u;
            float dist = rndf(36, 60) * u;
            q.x = x + cosf(a) * dist; q.y = y + sinf(a) * dist;
            q.vx = cosf(a) * sp; q.vy = sinf(a) * sp - rndf(4, 28) * u;
            q.scale = rndf(0.82f, 1.32f);
            q.phase = rndf(0, TAU);
            q.age = 0;
            q.life = rndf(1.10f, 1.85f); q.max = 1.85f;
            q.dir = rndi(2) == 0 ? 1 : -1;
            q.turn = rndf(0.35f, 1.05f);
            PUSH_CAP(bats, nBats, MAX_BATS, q);
        }
    }
    {
        int nPet = 6 + rndi(9), i0;
        for (i0 = 0; i0 < nPet; i0++) {
            PetalObj q;
            float a = rndf(0, TAU), sp = rndf(45, 160) * u;
            q.x = x + rndf(-8, 8) * u; q.y = y + rndf(-8, 8) * u;
            q.vx = cosf(a) * sp; q.vy = sinf(a) * sp - rndf(18, 72) * u;
            q.rot = rndf(0, TAU); q.vr = rndf(-3.2f, 3.2f);
            q.size = rndf(4.5f, 10.5f);
            q.life = rndf(1.05f, 1.90f); q.max = 1.90f;
            q.phase = rndf(0, TAU);
            q.col = rndi(4);
            PUSH_CAP(petals, nPetals, MAX_PETALS, q);
        }
    }
    {
        int nSpk = 7 + rndi(8), i0;
        for (i0 = 0; i0 < nSpk; i0++) {
            float a = rndf(0, TAU), sp = rndf(30, 135) * u;
            float off = rndf(2, 10) * u;
            add_spark(x + cosf(a) * off, y + sinf(a) * off, cosf(a) * sp, sinf(a) * sp - rndf(8, 40) * u,
                      rndf(0.9f, 2.4f), rndf(0.45f, 1.05f), rndi(3));
        }
    }
    (void)i;
}

void fx_right(float x, float y) {
    float u = UIS;
    int i;
    clicks++;
    {
        GiantObj o;
        o.x = x; o.y = y; o.age = 0;
        o.life = rndf(1.05f, 1.32f);
        o.rot = rndf(-0.34f, 0.34f);
        o.dir = rndi(2) == 0 ? 1 : -1;
        o.scale = rndf(0.88f, 1.16f);
        o.beatRate = rndf(7.2f, 9.4f);
        push_giant(&o);
    }
    {
        int nPet = 5 + rndi(8);
        for (i = 0; i < nPet; i++) {
            PetalObj q;
            float a = rndf(0, TAU), sp = rndf(40, 150) * u;
            q.x = x + rndf(-10, 10) * u; q.y = y + rndf(-10, 10) * u;
            q.vx = cosf(a) * sp; q.vy = sinf(a) * sp - rndf(16, 64) * u;
            q.rot = rndf(0, TAU); q.vr = rndf(-3.2f, 3.2f);
            q.size = rndf(4.5f, 10.5f);
            q.life = rndf(1.05f, 1.85f); q.max = 1.85f;
            q.phase = rndf(0, TAU);
            q.col = rndi(4);
            PUSH_CAP(petals, nPetals, MAX_PETALS, q);
        }
    }
    {
        int nSpk = 7 + rndi(10);
        for (i = 0; i < nSpk; i++) {
            float a = rndf(0, TAU), sp = rndf(40, 165) * u;
            float off = rndf(6, 28) * u;
            add_spark(x + cosf(a) * off, y + sinf(a) * off, cosf(a) * sp, sinf(a) * sp - rndf(10, 46) * u,
                      rndf(0.9f, 2.4f), rndf(0.45f, 1.05f), rndi(3));
        }
    }
}

static void fire_spear(float x, float y, float angle, float power) {
    SpearObj q;
    float sp = (560.0f + power * 380.0f) * UIS;
    q.x = x; q.y = y;
    q.vx = cosf(angle) * sp; q.vy = sinf(angle) * sp;
    q.angle = angle; q.age = 0; q.life = 1.15f; q.power = power;
    q.scale = 0.82f + 0.26f * power;
    PUSH_CAP(spears, nSpears, MAX_SPEARS, q);
}

static void release_charge(int fire) {
    ChargeObj ch = charge;
    if (!ch.active) return;
    charge.active = 0;
    if (!fire) return;
    {
        float dx = PX - ch.x, dy = PY - ch.y, dist = sqrtf(dx * dx + dy * dy);
        int longp = ch.age >= HOLD_AIM_SEC;
        float power = clampf(ch.age / 1.1f, 0, 1);
        float ang = longp ? (dist > 7.0f * UIS ? atan2f(dy, dx) : -(float)M_PI / 2.0f) : rndf(0, TAU);
        fire_spear(ch.x, ch.y, ang, longp ? 0.55f + 0.45f * power : 0.28f + rndf(0, 0.18f));
        clicks++;
    }
}

void fx_middle_down(float x, float y) {
    if (charge.active) release_charge(0);
    charge.active = 1;
    charge.x = x; charge.y = y; charge.age = 0;
}

void fx_middle_up(float x, float y, int fire) {
    PX = x; PY = y;
    release_charge(fire);
}

/* ---------------- 步进 ---------------- */
void fx_step(float dt) {
    float u = UIS;
    float f = dt * 60.0f;
    int i;
    if (f > 2.0f) f = 2.0f;
    if (charge.active) charge.age += dt;

    /* 法阵 */
    for (i = nCircles - 1; i >= 0; i--) {
        circles[i].age += dt;
        if (circles[i].age >= circles[i].life) { circles[i] = circles[--nCircles]; }
    }
    /* 巨蝠 */
    for (i = nGiants - 1; i >= 0; i--) {
        giants[i].age += dt;
        if (giants[i].age >= giants[i].life) { giants[i] = giants[--nGiants]; }
    }
    /* 花瓣 */
    for (i = nPetals - 1; i >= 0; i--) {
        PetalObj *q = &petals[i];
        float age;
        q->life -= dt;
        if (q->life <= 0) { petals[i] = petals[--nPetals]; continue; }
        age = q->max - q->life;
        q->x += (q->vx + sinf(age * 3.4f + q->phase) * 12.0f * u) * dt;
        q->y += q->vy * dt;
        q->vy += 48.0f * u * dt;
        q->vx *= powf(0.985f, f);
        q->rot += (q->vr + cosf(age * 2.0f + q->phase) * 0.8f) * dt;
    }
    /* 小蝙蝠 */
    for (i = nBats - 1; i >= 0; i--) {
        BatObj *o = &bats[i];
        float da, cs, sn, vx, vy;
        o->age += dt; o->life -= dt;
        if (o->life <= 0) { bats[i] = bats[--nBats]; continue; }
        da = o->dir * o->turn * dt; cs = cosf(da); sn = sinf(da);
        vx = o->vx * cs - o->vy * sn; vy = o->vx * sn + o->vy * cs;
        o->vx = vx * powf(0.985f, f);
        o->vy = vy * powf(0.985f, f) - 8.0f * u * dt;
        o->x += o->vx * dt; o->y += o->vy * dt;
        o->phase += dt * 9.5f;
    }
    /* 弹幕 */
    for (i = nBullets - 1; i >= 0; i--) {
        BulletObj *q = &bullets[i];
        float dmp;
        q->life -= dt;
        if (q->life <= 0) { bullets[i] = bullets[--nBullets]; continue; }
        q->x += q->vx * dt; q->y += q->vy * dt;
        dmp = powf(0.955f, f);
        q->vx *= dmp; q->vy *= dmp;
    }
    /* 星火 */
    for (i = nSparks - 1; i >= 0; i--) {
        SparkObj *q = &sparks[i];
        float dmp;
        q->life -= dt;
        if (q->life <= 0) { sparks[i] = sparks[--nSparks]; continue; }
        q->x += q->vx * dt; q->y += q->vy * dt;
        q->vy += 14.0f * u * dt;
        dmp = powf(0.96f, f);
        q->vx *= dmp; q->vy *= dmp;
    }
    /* 冈格尼尔 */
    for (i = nSpears - 1; i >= 0; i--) {
        SpearObj *q = &spears[i];
        q->age += dt; q->life -= dt;
        q->x += q->vx * dt; q->y += q->vy * dt;
        if (q->life <= 0 || q->x < VX - 130 * u || q->x > VX + VW + 130 * u || q->y < VY - 130 * u || q->y > VY + VH + 130 * u) {
            spears[i] = spears[--nSpears];
            continue;
        }
        if (rndf(0, 1) < 0.8f) {
            float back = 100.0f * (0.85f + rndf(0, 0.9f)) * q->scale * u;
            float vx = -cosf(q->angle) * rndf(30, 80) * u + rndf(-16, 16) * u;
            float vy = -sinf(q->angle) * rndf(30, 80) * u + rndf(-16, 16) * u;
            add_spark(q->x - cosf(q->angle) * back + rndf(-5, 5) * u,
                      q->y - sinf(q->angle) * back + rndf(-5, 5) * u,
                      vx, vy, rndf(0.8f, 1.6f), rndf(0.25f, 0.55f), rndi(3));
        }
    }
}

int fx_active(void) {
    return charge.active || nCircles || nGiants || nPetals || nBats || nBullets || nSparks || nSpears;
}

static void exp_b(float *minx, float *miny, float *maxx, float *maxy, float x, float y, float r) {
    if (x - r < *minx) *minx = x - r;
    if (x + r > *maxx) *maxx = x + r;
    if (y - r < *miny) *miny = y - r;
    if (y + r > *maxy) *maxy = y + r;
}

void fx_bounds(float *minx, float *miny, float *maxx, float *maxy) {
    float u = UIS;
    int i;
    *minx = 1e9f; *miny = 1e9f; *maxx = -1e9f; *maxy = -1e9f;
    for (i = 0; i < nCircles; i++) exp_b(minx, miny, maxx, maxy, circles[i].x, circles[i].y, 116.0f * 1.14f * circles[i].scale * u * 1.05f);
    for (i = 0; i < nGiants; i++) exp_b(minx, miny, maxx, maxy, giants[i].x, giants[i].y, 215.0f * u);
    for (i = 0; i < nPetals; i++) exp_b(minx, miny, maxx, maxy, petals[i].x, petals[i].y, 22.0f * u);
    for (i = 0; i < nBats; i++) exp_b(minx, miny, maxx, maxy, bats[i].x, bats[i].y, 105.0f * u);
    for (i = 0; i < nBullets; i++) exp_b(minx, miny, maxx, maxy, bullets[i].x, bullets[i].y, (bullets[i].r * 3.2f + 24.0f) * u);
    for (i = 0; i < nSparks; i++) exp_b(minx, miny, maxx, maxy, sparks[i].x, sparks[i].y, (sparks[i].r * 4.0f + 8.0f) * u);
    for (i = 0; i < nSpears; i++) exp_b(minx, miny, maxx, maxy, spears[i].x, spears[i].y, (230.0f * spears[i].scale + 210.0f) * u);
    if (charge.active) {
        exp_b(minx, miny, maxx, maxy, charge.x, charge.y, 245.0f * u);
        if (charge.age >= HOLD_AIM_SEC) exp_b(minx, miny, maxx, maxy, PX, PY, 45.0f * u);
    }
    if (*minx > *maxx) { *minx = *maxx = 0; *miny = *maxy = 0; }
}

/* ---------------- 渲染 ---------------- */
void fx_render(Surf *frame, Surf *add, int bx, int by) {
    float u = UIS;
    Gfx gb;
    int i;
    surf_clear(frame);
    surf_clear(add);

    /* 1) 巨蝠扩散环（底图 GDI+） */
    gb = gfx_begin(frame);
    for (i = 0; i < nGiants; i++) {
        GiantObj *o = &giants[i];
        float rr = 28.0f + 116.0f * ease_out(clampf(o->age / 0.72f, 0, 1));
        float ra = 1.0f - clampf(o->age / 0.95f, 0, 1);
        ra = ra * ra;
        stroke_circle(gb.g, o->x - bx, o->y - by, rr * u, argb(255, 107, 125, 0.55f * ra), 1.5f * u);
        stroke_circle(gb.g, o->x - bx, o->y - by, rr * 0.78f * u, argb(255, 170, 184, 0.38f * ra), 0.9f * u);
    }
    gfx_end(&gb);

    /* 2) 预渲染精灵（source-over） */
    for (i = 0; i < nCircles; i++) {
        CircleObj *o = &circles[i];
        float prog = clampf(o->age / o->life, 0, 1);
        float appear = ease_out(clampf(o->age / 0.16f, 0, 1));
        float fade = powf(1.0f - prog, 1.05f);
        float alpha = appear * fade;
        float sc, rot;
        if (alpha < 0.015f) continue;
        sc = o->scale * 1.14f * (0.72f + 0.28f * ease_out(clampf(prog * 1.25f, 0, 1)));
        rot = o->rot + o->spin * o->age;
        blit_sprite(frame, &SP.circle[o->variant], o->x - bx, o->y - by, sc * u / 2.0f, sc * u / 2.0f, rot, 224, 224, alpha, 0);
    }
    for (i = 0; i < nPetals; i++) {
        PetalObj *q = &petals[i];
        float a = clampf(q->life / 0.35f, 0, 1) * 0.86f;
        float scale = (q->size / 8.0f) * u / 3.0f;
        blit_sprite(frame, &SP.petal[q->col], q->x - bx, q->y - by, scale, scale, q->rot, 32, 28, a, 0);
    }
    for (i = 0; i < nGiants; i++) {
        GiantObj *o = &giants[i];
        float prog = clampf(o->age / o->life, 0, 1);
        float appear = ease_out(clampf(o->age / 0.2f, 0, 1));
        float fade = powf(1.0f - prog, 1.15f);
        float alpha = appear * fade;
        float grow, beat, k, rot, sx, sy;
        if (alpha < 0.012f) continue;
        grow = 0.58f + 0.42f * ease_out(clampf(o->age / 0.42f, 0, 1));
        beat = sinf(o->age * o->beatRate);
        k = 0.255f * o->scale * grow;
        rot = o->rot + o->dir * o->age * 0.28f;
        sx = k * (1.0f + beat * 0.04f) * u / 0.51f;
        sy = k * 0.82f * (1.0f - beat * 0.04f) * u / 0.51f;
        blit_sprite(frame, &SP.giant, o->x - bx, o->y - by, sx, sy, rot, 384, 384, alpha, 0);
    }
    for (i = 0; i < nBats; i++) {
        BatObj *o = &bats[i];
        float alpha = clampf(o->life / 0.5f, 0, 1);
        float ang = atan2f(o->vy, o->vx);
        float beat = sinf(o->phase);
        float k = o->scale * 0.052f;
        float rot = ang + (float)M_PI / 2.0f + (float)o->dir * 0.045f + beat * 0.026f;
        float sx = 2.0f * k * (1.0f + beat * 0.036f) * u;
        float sy = 2.0f * k * 0.82f * (1.0f - beat * 0.034f) * u;
        blit_sprite(frame, &SP.bat, o->x - bx, o->y - by, sx, sy, rot, 256, 268, alpha, 0);
    }

    /* 3) 加法层：弹幕拖尾 / 枪尾焰与辉光 / 蓄力光环 */
    {
        Gfx ga = gfx_begin(add);
        for (i = 0; i < nBullets; i++) {
            BulletObj *q = &bullets[i];
            float a = clampf(q->life / 0.3f, 0, 1);
            GpPen *pen = make_pen(argb_hex(BULLET_HEX[q->col], 0.46f * a), q->r * 0.95f * u, 1);
            GdipDrawLine(ga.g, pen, q->x - q->vx * 0.07f - bx, q->y - q->vy * 0.07f - by, q->x - bx, q->y - by);
            GdipDeletePen(pen);
        }
        /* 冈格尼尔尾焰与辉光（在击中/飞行精灵下方） */
        for (i = 0; i < nSpears; i++) {
            SpearObj *q = &spears[i];
            float alpha = clampf(q->life / 0.28f, 0, 1);
            GraphicsState st;
            float tl = 120.0f + 70.0f * q->power, tx = -100.0f;
            GdipSaveGraphics(ga.g, &st);
            GdipTranslateWorldTransform(ga.g, q->x - bx, q->y - by, MatrixOrderPrepend);
            GdipRotateWorldTransform(ga.g, q->angle * 180.0f / (float)M_PI, MatrixOrderPrepend);
            GdipScaleWorldTransform(ga.g, q->scale * u, q->scale * u, MatrixOrderPrepend);
            /* 尾焰三角 */
            {
                ARGB col[3]; REAL pos[3]; GpPath *p = NULL; GpLineGradient *lg;
                col[0] = argb(255, 82, 104, 0); col[1] = argb(255, 107, 125, 0.22f * alpha); col[2] = argb(255, 214, 220, 0.7f * alpha);
                pos[0] = 0.0f; pos[1] = 0.55f; pos[2] = 1.0f;
                lg = line_grad(tx - tl, 0, tx + 10, 0, col, pos, 3);
                GdipCreatePath(FillModeAlternate, &p);
                GdipStartPathFigure(p);
                GdipAddPathLine(p, tx - tl, 0, tx - 6, -6);
                GdipAddPathLine(p, tx - 6, -6, tx + 14, 0);
                GdipAddPathLine(p, tx + 14, 0, tx - 6, 6);
                GdipAddPathLine(p, tx - 6, 6, tx - tl, 0);
                GdipClosePathFigure(p);
                GdipFillPath(ga.g, (GpBrush *)lg, p);
                GdipDeletePath(p); GdipDeleteBrush((GpBrush *)lg);
            }
            {
                GpPen *pen = make_pen(argb(255, 154, 168, 0.42f * alpha), 1.1f, 1);
                GdipDrawLine(ga.g, pen, tx - tl * 0.85f, -8, tx - 4, -2.5f);
                GdipDrawLine(ga.g, pen, tx - tl * 0.7f, 8, tx + 2, 2.5f);
                GdipDeletePen(pen);
            }
            /* 枪身辉光：沿枪身窄、垂直枪身宽的椭圆径向光（加法像素） */
            {
                static const FxGlowStop hst[3] = {
                    { 0.00f, 255 / 255.0f, 82 / 255.0f, 104 / 255.0f, 0.20f },
                    { 0.60f, 255 / 255.0f, 82 / 255.0f, 104 / 255.0f, 0.07f },
                    { 1.00f, 255 / 255.0f, 82 / 255.0f, 104 / 255.0f, 0.00f }
                };
                static const FxGlowStop tst[3] = {
                    { 0.00f, 255 / 255.0f, 240 / 255.0f, 242 / 255.0f, 0.80f },
                    { 0.35f, 255 / 255.0f, 130 / 255.0f, 148 / 255.0f, 0.30f },
                    { 1.00f, 255 / 255.0f, 82 / 255.0f, 104 / 255.0f, 0.00f }
                };
                float hx = q->x - bx, hy = q->y - by, su = q->scale * u;
                fx_add_radial(add, hx, hy, 112.0f * su, 112.0f * su * 0.17f, q->angle, hst, 3, alpha);
                fx_add_radial(add, hx + cosf(q->angle) * 90.0f * su, hy + sinf(q->angle) * 90.0f * su,
                              22.0f * su, 22.0f * su, 0, tst, 3, alpha);
            }
            GdipRestoreGraphics(ga.g, st);
        }
        /* 蓄力光环 */
        if (charge.active) {
            float a = ease_out(clampf(charge.age / 0.16f, 0, 1));
            float power = clampf(charge.age / 1.1f, 0, 1);
            FxGlowStop cst[3] = {
                { 0.00f, 255 / 255.0f, 107 / 255.0f, 125 / 255.0f, 0.18f + 0.16f * power },
                { 0.55f, 227 / 255.0f, 38 / 255.0f, 63 / 255.0f, 0.08f + 0.08f * power },
                { 1.00f, 227 / 255.0f, 38 / 255.0f, 63 / 255.0f, 0.00f }
            };
            fx_add_radial(add, charge.x - bx, charge.y - by, 78.0f * u, 78.0f * u, 0, cst, 3, a);
        }
        gfx_end(&ga);
    }

    /* 4) 加法精灵：弹幕 / 星火 */
    for (i = 0; i < nBullets; i++) {
        BulletObj *q = &bullets[i];
        float a = clampf(q->life / 0.3f, 0, 1);
        float scale = 2.6f * q->r * u / 48.0f;
        blit_sprite(add, &SP.bullet[q->col], q->x - bx, q->y - by, scale, scale, 0, 48, 48, a, 1);
    }
    for (i = 0; i < nSparks; i++) {
        SparkObj *q = &sparks[i];
        float a = clampf(q->life / 0.3f, 0, 1);
        float scale = q->r * u / 3.0f;
        blit_sprite(add, &SP.spark[q->col], q->x - bx, q->y - by, scale, scale, 0, 32, 32, a, 1);
    }
    surf_add_into(frame, add);

    /* 5) 蓄力环与瞄准线（在加法层之上） */
    if (charge.active) {
        Gfx g2 = gfx_begin(frame);
        float a = ease_out(clampf(charge.age / 0.16f, 0, 1));
        float power = clampf(charge.age / 1.1f, 0, 1);
        int aiming = charge.age >= HOLD_AIM_SEC;
        float dx = PX - charge.x, dy = PY - charge.y;
        float dist = sqrtf(dx * dx + dy * dy);
        float ang = (aiming && dist > 7.0f * u) ? atan2f(dy, dx) : -(float)M_PI / 2.0f;
        GraphicsState st;
        GdipSaveGraphics(g2.g, &st);
        GdipTranslateWorldTransform(g2.g, charge.x - bx, charge.y - by, MatrixOrderPrepend);
        GdipRotateWorldTransform(g2.g, charge.age * 1.35f * 180.0f / (float)M_PI, MatrixOrderPrepend);
        for (i = 0; i < 4; i++) {
            float r = (30.0f + i * 3.5f) * u;
            float a0 = i * 1.35f * 180.0f / (float)M_PI;
            float sweep = (0.78f + power * 0.22f) * 180.0f / (float)M_PI;
            GpPen *pen = make_pen(i % 2 ? argb(255, 154, 168, 0.45f * a) : argb(255, 107, 125, 0.62f * a), (i % 2 ? 1.0f : 1.25f) * u, 1);
            GdipDrawArc(g2.g, pen, -r, -r, 2 * r, 2 * r, a0, sweep);
            GdipDeletePen(pen);
        }
        GdipRestoreGraphics(g2.g, st);
        if (aiming && dist > 7.0f * u) {
            float ex = charge.x + cosf(ang) * dist, ey = charge.y + sinf(ang) * dist;
            GpPen *pen = make_pen(argb(255, 154, 168, 0.34f * a), 1.0f * u, 0);
            GdipDrawLine(g2.g, pen, charge.x + cosf(ang) * 34.0f * u - bx, charge.y + sinf(ang) * 34.0f * u - by, ex - bx, ey - by);
            GdipDeletePen(pen);
            pen = make_pen(argb(255, 196, 206, 0.75f * a), 1.1f * u, 0);
            stroke_circle(g2.g, ex - bx, ey - by, (7.0f + power * 8.0f) * u, argb(255, 196, 206, 0.75f * a), 1.1f * u);
            GdipDrawLine(g2.g, pen, ex - (12.0f + power * 6.0f) * u - bx, ey - by, ex - 4.0f * u - bx, ey - by);
            GdipDrawLine(g2.g, pen, ex + 4.0f * u - bx, ey - by, ex + (12.0f + power * 6.0f) * u - bx, ey - by);
            GdipDeletePen(pen);
        }
        gfx_end(&g2);
    }

    /* 6) 冈格尼尔枪身（source-over） */
    for (i = 0; i < nSpears; i++) {
        SpearObj *q = &spears[i];
        float alpha = clampf(q->life / 0.28f, 0, 1);
        float len = 200.0f * q->scale * u;
        float k = len / 770.0f;
        blit_sprite(frame, &SP.gun, q->x - bx, q->y - by, k / 2.0f, k / 2.0f, q->angle + (float)M_PI / 2.0f, 160, 840, alpha, 0);
    }
    if (charge.active) {
        float a = ease_out(clampf(charge.age / 0.16f, 0, 1));
        float power = clampf(charge.age / 1.1f, 0, 1);
        float dx = PX - charge.x, dy = PY - charge.y;
        float dist = sqrtf(dx * dx + dy * dy);
        float ang = (charge.age >= HOLD_AIM_SEC && dist > 7.0f * u) ? atan2f(dy, dx) : -(float)M_PI / 2.0f;
        float scale = 0.74f + 0.34f * power;
        float len = 200.0f * scale * u;
        float k = len / 770.0f;
        blit_sprite(frame, &SP.gun, charge.x - bx, charge.y - by, k / 2.0f, k / 2.0f, ang + (float)M_PI / 2.0f, 160, 840, a, 0);
    }
}