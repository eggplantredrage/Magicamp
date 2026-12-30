/* The About screen: a small software-rendered 3D room. Walls, logo and cube
 * are ray traced per pixel; the fire is depth-tested additive particles. */
#include "magicamp.h"
#include "logo.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define NP 520
#define BANDS 8
typedef struct { float x, y, z; } V;
typedef struct { float x, y, z, vx, vy, vz, age, life; } Part;
static Part part[NP];
static float zb[ABOUT_W * ABOUT_H]; static unsigned char is_floor[ABOUT_W * ABOUT_H];
static float T, ang[3] = {.5f, .6f, 0}, lev[BANDS], bass, bass_avg, beat, energy, flick = 1;
static float M[3][3], half = .72f, cy = 1.95f;     /* cube: rotation, half size, height */
static V cam, fx, fy, fz; static int step = 1;
#define FOCAL 290.f

static V v3(float x, float y, float z) { V v; v.x = x; v.y = y; v.z = z; return v; }
static float dot(V a, V b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
static V add(V a, V b, float k) { return v3(a.x + b.x*k, a.y + b.y*k, a.z + b.z*k); }
static V norm(V a) { float l = 1 / sqrtf(dot(a, a)); return v3(a.x*l, a.y*l, a.z*l); }
static V cross(V a, V b) { return v3(a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x); }
static float rnd(void) { return (float)(rand() & 4095) / 4095.f; }
static V to_cube(V a) { return v3(M[0][0]*a.x + M[0][1]*a.y + M[0][2]*a.z, M[1][0]*a.x + M[1][1]*a.y + M[1][2]*a.z, M[2][0]*a.x + M[2][1]*a.y + M[2][2]*a.z); }

void about_tick(float dt, int playing)
{
    float b[BANDS] = {0}, s, c, sum = 0; int i;
    if (dt > .1f) dt = .1f;
    T += dt;
    if (playing) eng_spectrum(b, BANDS);
    for (i = 0; i < BANDS; i++) {
        lev[i] = b[i] > lev[i] ? b[i] : lev[i] - (lev[i] - b[i]) * (dt * 6 > 1 ? 1 : dt * 6);
        sum += lev[i];
    }
    energy += (sum / BANDS - energy) * dt * 4;
    bass = (lev[0] + lev[1]) * .5f; bass_avg += (bass - bass_avg) * dt * 2;
    beat *= expf(-6 * dt);
    if (bass > bass_avg * 1.12f + .03f && beat < .35f) beat = 1;    /* a kick */
    flick += (.85f + .3f * rnd() - flick) * dt * 14;
    half = .66f + .14f * bass + .13f * beat;
    cy = 1.95f + .1f * sinf(T * 1.3f) + .12f * beat;
    s = dt * (.45f + 1.6f * energy + 2.4f * beat);
    ang[0] += s * .61f; ang[1] += s; ang[2] += s * .23f;
    {   float cx = cosf(ang[0]), sx = sinf(ang[0]), cy_ = cosf(ang[1]), sy = sinf(ang[1]), cz = cosf(ang[2]), sz = sinf(ang[2]);
        M[0][0] = cy_*cz; M[0][1] = cy_*sz; M[0][2] = -sy;
        M[1][0] = sx*sy*cz - cx*sz; M[1][1] = sx*sy*sz + cx*cz; M[1][2] = sx*cy_;
        M[2][0] = cx*sy*cz + sx*sz; M[2][1] = cx*sy*sz - sx*cz; M[2][2] = cx*cy_; }
    c = .55f + .9f * energy + .5f * beat;                            /* fire strength */
    for (i = 0; i < NP; i++) {
        Part *p = &part[i]; float r, a, dx, dy, d;
        p->age += dt;
        if (p->age >= p->life) {
            a = rnd() * 6.2832f; r = sqrtf(rnd()) * .85f;
            p->x = cosf(a) * r; p->z = sinf(a) * r; p->y = .06f; p->age = p->life ? 0 : -rnd();
            p->life = (.5f + .75f * rnd()) * (1.25f - .75f * r); p->vx = p->vz = 0; p->vy = (1.5f + 1.5f * rnd()) * c + .5f;
            if (p->age < 0) p->life += .01f;
            continue;
        }
        if (p->age < 0) continue;
        p->vx += (sinf(p->y * 3 + T * 5 + (float)i) * 1.4f - p->x * 1.8f) * dt;
        p->vz += (cosf(p->y * 3 + T * 4 + (float)i) * 1.4f - p->z * 1.8f) * dt;
        p->x += p->vx * dt; p->y += p->vy * dt; p->z += p->vz * dt;
        dx = p->x; dy = p->y - cy; d = sqrtf(dx*dx + dy*dy + p->z*p->z); r = half * 1.25f;
        if (d < r && d > .01f) { d = r / d; p->x *= d; p->z *= d; p->y = cy + dy * d; }  /* lick round the cube */
    }
}

/* nearest cube hit; returns distance or 0, with texture position and normal */
static float hit_cube(V o, V d, V *n, float *u, float *v, int *ax)
{
    V p, q; float t0 = 0, t1 = 1e9f, bo, r = half * 1.74f; float O[3], D[3], h[3]; int i, a = -1;
    o.y -= cy; bo = dot(o, d);
    if (dot(o, o) - bo * bo > r * r || bo > 0) return 0;             /* bounding sphere */
    p = to_cube(o); q = to_cube(d); O[0]=p.x; O[1]=p.y; O[2]=p.z; D[0]=q.x; D[1]=q.y; D[2]=q.z;
    for (i = 0; i < 3; i++) {
        float inv = 1 / (fabsf(D[i]) < 1e-6f ? 1e-6f : D[i]), a0 = (-half - O[i]) * inv, a1 = (half - O[i]) * inv;
        if (a0 > a1) { float t = a0; a0 = a1; a1 = t; }
        if (a0 > t0) { t0 = a0; a = i; }
        if (a1 < t1) t1 = a1;
        if (t0 > t1) return 0;
    }
    if (a < 0) return 0;
    for (i = 0; i < 3; i++) h[i] = (O[i] + D[i] * t0) / half;
    *ax = a; *u = h[a == 0 ? 2 : 0]; *v = h[a == 1 ? 2 : 1];
    bo = D[a] > 0 ? -1.f : 1.f; *n = v3(M[a][0] * bo, M[a][1] * bo, M[a][2] * bo);
    return t0;
}
/* light from the fire at a surface point */
static V lit(V p, V n, V col)
{
    V l = v3(-p.x, .8f - p.y, -p.z); float d2 = dot(l, l), k = dot(l, n), f;
    k = k > 0 ? k / sqrtf(d2 + .01f) : 0;
    f = (.3f + .7f * k) * flick * (1.5f + 2.2f * energy + 1.6f * beat) / (1 + .22f * d2);
    return v3(col.x * (.17f + f * 1.5f), col.y * (.14f + f * .72f), col.z * (.26f + f * .3f));
}
static V shade_cube(V p, V n, float u, float v, int ax)
{
    float a = fabsf(u), b = fabsf(v), m = a > b ? a : b; V c = lit(p, n, v3(.34f, .28f, .56f));
    if (m > .88f) { float g = .55f + .9f * beat + .6f * energy; return v3(c.x + .75f * g, c.y + .6f * g, c.z + 1.f * g); }
    if (ax == 2) {                                                   /* two faces show the spectrum */
        int i = (int)((u + .8f) * BANDS / 1.6f); float f = (u + .8f) * BANDS / 1.6f - (float)i, y = (v + .78f) / 1.56f;
        if (u > -.8f && i < BANDS && f > .12f && f < .88f && y > 0 && y < .06f + .94f * lev[i] && fabsf(y * 12 - (float)(int)(y * 12) - .5f) < .36f)
            return v3(.36f + y * .75f, 1.f - y * .3f, .74f - y * .5f);
        return v3(c.x * .35f, c.y * .35f, c.z * .4f);
    }
    if (a * b < .035f && a + b < .72f) { float g = .8f + .6f * beat; return v3(1.1f * g, .8f * g, .36f * g); }
    return c;
}
static float logo_at(float x, float y)               /* bilinear, 0..1 */
{
    int i = (int)x, j = (int)y; float f = x - (float)i, g = y - (float)j; const unsigned char *p;
    if (x < 0 || y < 0 || i >= LOGO_W - 1 || j >= LOGO_H - 1) return 0;
    p = logo + j * LOGO_W + i;
    return ((p[0] * (1-f) + p[1] * f) * (1-g) + (p[LOGO_W] * (1-f) + p[LOGO_W+1] * f) * g) / 255.f;
}
static V scene(V o, V d, float *dist, int *floor_)
{
    float tx = d.x > 0 ? (4.4f - o.x) / d.x : d.x < 0 ? (-4.4f - o.x) / d.x : 1e9f, ty = d.y > 0 ? (5.6f - o.y) / d.y : d.y < 0 ? -o.y / d.y : 1e9f;
    float tz = d.z > 0 ? (4 - o.z) / d.z : d.z < 0 ? (-9 - o.z) / d.z : 1e9f, t = tx < ty ? tx : ty, u, v, tc; V p, n, c; int ax, i;
    if (tz < t) t = tz;
    *floor_ = 0;
    if ((tc = hit_cube(o, d, &n, &u, &v, &ax)) > 0 && tc < t) { *dist = tc; return shade_cube(add(o, d, tc), n, u, v, ax); }
    *dist = t; p = add(o, d, t);
    if (t == tz && d.z > 0) {
        float s = 6.2f / LOGO_W, yy = o.y + d.y * t;
        if (yy > 3.1f && yy < 5.3f) for (i = 0; i < 9; i++) {        /* the logo, extruded from the wall */
            float zt = (3.45f + i * .06f - o.z) / d.z, a = logo_at((o.x + d.x * zt) / s + LOGO_W * .5f, (4.98f - o.y - d.y * zt) / s);
            if (a > .5f) {
                float y = (4.98f - o.y - d.y * zt) / (LOGO_H * s), g = .75f + .35f * beat + .3f * energy;
                *dist = zt;
                if (i) { g *= .42f - i * .025f; return v3(g * .85f, g * .5f, g * 1.f); }
                return y < .48f ? v3(g * (1.05f), g * (.98f - y * .3f), g * (.72f - y)) : v3(g * 1.05f, g * (.86f - (y - .48f) * 1.2f), g * .2f);
            }
        }
        n = v3(0, 0, -1); u = p.x; v = p.y;
    } else if (t == tx) { n = v3(d.x > 0 ? -1.f : 1.f, 0, 0); u = p.z; v = p.y; }
    else { n = v3(0, d.y > 0 ? -1.f : 1.f, 0); u = p.x; v = p.z; *floor_ = d.y < 0; }
    {   float fu = u * .9f + 50.5f, fv = v * .9f + 50, a = fabsf(fu - (float)(int)fu - .5f), b = fabsf(fv - (float)(int)fv - .5f), e = a > b ? a : b;
        int chk = ((int)fu + (int)fv) & 1; c = chk ? v3(.42f, .34f, .62f) : v3(.27f, .22f, .43f);
        if (!*floor_) c = v3(.32f, .27f, .5f);
        if (e > .465f) c = v3(c.x * .3f, c.y * .3f, c.z * .35f);     /* grooves between the panels */
        else if (e > .44f) c = v3(c.x * 1.35f, c.y * 1.35f, c.z * 1.35f); }
    c = lit(p, n, c);
    if (*floor_) {
        float r2 = p.x*p.x + p.z*p.z;
        if (r2 < 1.21f && r2 > .85f) c = lit(p, n, v3(.9f, .75f, .4f)); /* brass ring round the grate */
        else if (r2 <= .85f) c = v3(.75f * flick, .22f * flick, .05f);
        else {                                                       /* polished tiles mirror the cube */
            d.y = -d.y; if ((tc = hit_cube(p, d, &n, &u, &v, &ax)) > 0) { V q = shade_cube(add(p, d, tc), n, u, v, ax); c = v3(c.x * .6f + q.x * .35f, c.y * .6f + q.y * .35f, c.z * .6f + q.z * .35f); }
        }
    }
    return c;
}
static uint32_t pack(V c)
{
    int r, g, b; r = (int)(c.x * 235); g = (int)(c.y * 235); b = (int)(c.z * 235);
    return (uint32_t)(r > 255 ? 255 : r) << 16 | (uint32_t)(g > 255 ? 255 : g) << 8 | (uint32_t)(b > 255 ? 255 : b);
}
static void blob(Surf *s, V p, float size, float r, float g, float b, int mirrored)
{
    V q; float z, sx, sy, rad; int x, y, x0, x1, y0, y1;
    if (mirrored) p.y = -p.y;
    q = add(p, cam, -1); z = dot(q, fz); if (z < .5f) return;
    sx = ABOUT_W / 2 + dot(q, fx) * FOCAL / z; sy = ABOUT_H / 2 - dot(q, fy) * FOCAL / z; rad = size * FOCAL / z;
    x0 = (int)(sx - rad); x1 = (int)(sx + rad) + 1; y0 = (int)(sy - rad); y1 = (int)(sy + rad) + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > ABOUT_W) x1 = ABOUT_W;
    if (y1 > ABOUT_H) y1 = ABOUT_H;
    rad = 1 / (rad * rad);
    for (y = y0; y < y1; y++) for (x = x0; x < x1; x++) {
        float dx = (float)x - sx, dy = (float)y - sy, k = 1 - (dx*dx + dy*dy) * rad; int i = y * ABOUT_W + x; uint32_t c; unsigned R, G, B;
        if (k <= 0 || (mirrored ? !is_floor[i] : zb[i] < z)) continue;
        k *= k; c = s->px[i];
        R = (c >> 16 & 255) + (unsigned)(r * k); G = (c >> 8 & 255) + (unsigned)(g * k); B = (c & 255) + (unsigned)(b * k);
        s->px[i] = (R > 255 ? 255 : R) << 16 | (G > 255 ? 255 : G) << 8 | (B > 255 ? 255 : B);
    }
}

void about_draw(Surf *s)
{
    static const char *credits = "MagicAmp " APP_VER "   *   by Kevin LeBlanc (eggplant48)   *   MIT licence   *   MP3, Ogg Vorbis, FLAC and WAV   *   Linux and RISC OS   *   Drop a skin on any window!   *   Thank you for listening";
    static int cw; int x, y, i, j, m; clock_t t0 = clock();
    cam = v3(1.25f * sinf(T * .31f), 2.55f + .3f * sinf(T * .23f), -7.f); fz = norm(add(v3(0, 2.6f, 0), cam, -1));
    fx = norm(cross(v3(0, 1, 0), fz)); fy = cross(fz, fx);
    for (y = 0; y < ABOUT_H; y += step) for (x = 0; x < ABOUT_W; x += step) {
        float k = ((float)x + step * .5f - ABOUT_W / 2) / FOCAL, l = (ABOUT_H / 2 - (float)y - step * .5f) / FOCAL, dist; int fl; uint32_t c;
        V d = norm(add(add(fz, fx, k), fy, l)); c = pack(scene(cam, d, &dist, &fl)); dist *= dot(d, fz);
        for (j = 0; j < step; j++) for (i = 0; i < step; i++) { int at = (y + j) * ABOUT_W + x + i; s->px[at] = c; zb[at] = dist; is_floor[at] = (unsigned char)fl; }
    }
    for (m = 1; m >= 0; m--) for (i = 0; i < NP; i++) {
        Part *p = &part[i]; float a, k; if (p->age < 0 || !p->life || (m && i & 1)) continue;
        a = p->age / p->life; k = (a < .15f ? a / .15f : (1 - a) / .85f) * (m ? .4f : 1);
        blob(s, v3(p->x, p->y, p->z), .27f - .15f * a, 74 * k, (40 - 27 * a) * k, (11 - 9 * a) * k, m);
    }
    for (y = ABOUT_H - 17; y < ABOUT_H; y++) for (x = 0; x < ABOUT_W; x++) s->px[y * ABOUT_W + x] = s->px[y * ABOUT_W + x] >> 2 & 0x3F3F3F;
    if (!cw) cw = text_width(credits) + ABOUT_W;
    text_draw(s, ABOUT_W - (int)fmodf(T * 38, (float)cw), ABOUT_H - 15, 1 << 20, credits, 0xF4E8FF);
    fill(s, 0, 0, ABOUT_W, 1, 0x08060E); fill(s, 0, ABOUT_H - 1, ABOUT_W, 1, 0x08060E); fill(s, 0, 0, 1, ABOUT_H, 0x08060E); fill(s, ABOUT_W - 1, 0, 1, ABOUT_H, 0x08060E);
    for (i = 0; i < 7; i++) { s->px[(6+i) * ABOUT_W + ABOUT_W - 13 + i] = s->px[(6+i) * ABOUT_W + ABOUT_W - 7 - i] = 0xF4E8FF; }
    /* slow machine: trace quarter-size blocks instead */
    if (step == 1 && clock() - t0 > CLOCKS_PER_SEC / 28) step = 2;
}
