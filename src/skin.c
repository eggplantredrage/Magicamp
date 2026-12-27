/* Classic .wsz / .zip / folder skins. Any sheet a skin leaves out falls back
 * to the built-in one. Skin files are untrusted: every read is bounds-checked. */
#include "magicamp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include "../third_party/miniz.h"
#include "defskin.h"

Skin skin;
static const char *names[S_COUNT] = { "main","titlebar","cbuttons","posbar","volume","balance",
    "monoster","playpaus","numbers","text","shufrep","eqmain","eq_ex","pledit" };
static const short need[S_COUNT][2] = { {275,116},{344,87},{136,36},{307,10},{68,433},{47,433},
    {56,24},{42,9},{99,13},{155,18},{92,85},{275,315},{275,56},{280,186} };

void surf_new(Surf *s, int w, int h)
{
    free(s->px); s->w = w; s->h = h; s->px = calloc((size_t)w * (size_t)h, 4);
    if (!s->px) abort();
}
void blit(Surf *d, int dx, int dy, const Surf *s, int sx, int sy, int w, int h)
{
    if (sx < 0) { w += sx; dx -= sx; sx = 0; }
    if (sy < 0) { h += sy; dy -= sy; sy = 0; }
    if (dx < 0) { w += dx; sx -= dx; dx = 0; }
    if (dy < 0) { h += dy; sy -= dy; dy = 0; }
    if (sx + w > s->w) w = s->w - sx;
    if (sy + h > s->h) h = s->h - sy;
    if (dx + w > d->w) w = d->w - dx;
    if (dy + h > d->h) h = d->h - dy;
    if (w <= 0) return;
    for (; h > 0; h--, sy++, dy++)
        memcpy(d->px + dy * d->w + dx, s->px + sy * s->w + sx, (size_t)w * 4);
}
void fill(Surf *d, int x, int y, int w, int h, uint32_t c)
{
    int i;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > d->w) w = d->w - x;
    if (y + h > d->h) h = d->h - y;
    for (; h > 0; h--, y++) for (i = 0; i < w; i++) d->px[y * d->w + x + i] = c;
}

/* ------------------------------------------------------------------ BMP */
static unsigned u16(const unsigned char *p) { return p[0] | p[1] << 8; }
static uint32_t u32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static unsigned chan(uint32_t v, uint32_t m)       /* extract a masked channel as 8 bits */
{
    int sh = 0; uint32_t mx;
    if (!m) return 0;
    while (!(m >> sh & 1)) sh++;
    mx = m >> sh; v = (v & m) >> sh;
    while (mx > 255) { mx >>= 1; v >>= 1; }
    return (unsigned)(v * 255 / mx);
}
static int bmp_load(Surf *s, const unsigned char *d, size_t n)
{
    uint32_t off, hs, comp, pal[256] = {0}, m[3] = {0x7C00, 0x3E0, 0x1F}; int w, h, bpp, flip = 1, x, y, i, ncol;
    if (n < 26 || d[0] != 'B' || d[1] != 'M') return 0;
    off = u32(d + 10); hs = u32(d + 14);
    if (hs == 12) { w = (int)u16(d+18); h = (int)u16(d+20); bpp = (int)u16(d+24); comp = 0; ncol = 0; }
    else {
        if (hs < 40 || hs > 200 || n < 14 + (size_t)hs) return 0;
        w = (int)(int32_t)u32(d+18); h = (int)(int32_t)u32(d+22); bpp = (int)u16(d+28); comp = u32(d+30);
        ncol = u32(d+46) > 256 ? 256 : (int)u32(d+46);
        if (h < 0 && h > -5000) { h = -h; flip = 0; }
        if (bpp == 32) { m[0] = 0xFF0000; m[1] = 0xFF00; m[2] = 0xFF; }
        if ((comp == 3 || comp == 6) && n >= 66) for (i = 0; i < 3; i++) m[i] = u32(d + 54 + 4*i);
    }
    if (w < 1 || h < 1 || w > 4096 || h > 4096) return 0;
    if (bpp <= 8) {
        size_t po = 14 + (size_t)hs, es = hs == 12 ? 3 : 4;
        if (!ncol) ncol = 1 << bpp;
        for (i = 0; i < ncol && i < 256 && po + (size_t)i * es + 3 <= n; i++) {
            const unsigned char *q = d + po + (size_t)i * es;
            pal[i] = (uint32_t)q[2] << 16 | q[1] << 8 | q[0];
        }
    }
    if (off > n) return 0;
    if ((comp == 1 && bpp == 8) || (comp == 2 && bpp == 4)) {      /* RLE */
        size_t p = off; x = 0; y = 0; surf_new(s, w, h);
#define PUT(c) do { if (x < w && y < h) s->px[(flip ? h-1-y : y) * w + x] = pal[c]; x++; } while (0)
        while (p + 1 < n && y < h) {
            int c = d[p], v = d[p+1]; p += 2;
            if (c) for (i = 0; i < c; i++) PUT(bpp == 8 ? v : i & 1 ? v & 15 : v >> 4);
            else if (v == 0) { x = 0; y++; }
            else if (v == 1) break;
            else if (v == 2) { if (p + 1 >= n) break; x += d[p]; y += d[p+1]; p += 2; }
            else {
                size_t bytes = bpp == 8 ? (size_t)v : (size_t)(v + 1) / 2;
                if (p + bytes > n) break;
                for (i = 0; i < v; i++) PUT(bpp == 8 ? d[p+(size_t)i] : i & 1 ? d[p+(size_t)i/2] & 15 : d[p+(size_t)i/2] >> 4);
                p += (bytes + 1) & ~(size_t)1;
            }
        }
#undef PUT
        return 1;
    }
    if (comp != 0 && comp != 3 && comp != 6) return 0;
    if (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32) return 0;
    {   size_t stride = ((size_t)w * (size_t)bpp + 31) / 32 * 4;
        surf_new(s, w, h);
        for (y = 0; y < h; y++) {
            const unsigned char *r = d + off + stride * (size_t)y; uint32_t *o = s->px + (flip ? h-1-y : y) * w;
            if (off + stride * ((size_t)y + 1) > n + 3) break;     /* truncated: keep what we have */
            for (x = 0; x < w; x++) {
                if ((size_t)(r - d) + ((size_t)x * (size_t)bpp + (size_t)bpp + 7) / 8 > n) break;
                if (bpp == 8) o[x] = pal[r[x]];
                else if (bpp == 4) o[x] = pal[x & 1 ? r[x/2] & 15 : r[x/2] >> 4];
                else if (bpp == 1) o[x] = pal[r[x/8] >> (7 - x % 8) & 1];
                else if (bpp == 24) o[x] = (uint32_t)r[x*3+2] << 16 | r[x*3+1] << 8 | r[x*3];
                else { uint32_t v = bpp == 16 ? u16(r + x*2) : u32(r + x*4);
                       o[x] = chan(v, m[0]) << 16 | chan(v, m[1]) << 8 | chan(v, m[2]); }
            }
        }
    }
    return 1;
}

/* ---------------------------------------------------------- text files */
static void parse_vis(Skin *k, const char *t)
{
    int i, r, g, b;
    for (i = 0; i < 24 && *t; ) {
        while (*t == ' ' || *t == '\t') t++;
        if (sscanf(t, "%d%*[ ,\t]%d%*[ ,\t]%d", &r, &g, &b) == 3)
            k->vis[i++] = (uint32_t)(r & 255) << 16 | (uint32_t)(g & 255) << 8 | (uint32_t)(b & 255);
        t += strcspn(t, "\n"); if (*t) t++;
    }
}
static void parse_pledit(Skin *k, const char *t)
{
    static const char *key[4] = {"normal", "current", "normalbg", "selectedbg"};
    uint32_t *dst[4]; char a[32]; unsigned v; int i;
    dst[0] = &k->pl_text; dst[1] = &k->pl_cur; dst[2] = &k->pl_bg; dst[3] = &k->pl_sel;
    while (*t) {
        while (*t == ' ' || *t == '\t') t++;
        if (sscanf(t, "%31[A-Za-z] = #%6x", a, &v) == 2 || sscanf(t, "%31[A-Za-z] = %6x", a, &v) == 2)
            for (i = 0; i < 4; i++) if (!strcasecmp(a, key[i])) *dst[i] = v;
        t += strcspn(t, "\n"); if (*t) t++;
    }
}
static int numbers(const char *s, int *o, int max)
{
    int n = 0; char *e;
    while (*s && *s != '\n' && *s != '\r' && n < max) {
        long v = strtol(s, &e, 10);
        if (e == s) { if (*s == ';') break; s++; continue; }
        o[n++] = v < -20000 ? -20000 : v > 20000 ? 20000 : (int)v; s = e;
    }
    return n;
}
static void parse_region(Skin *k, const char *t)
{
    static const char *sec[RG_COUNT] = {"[normal]", "[windowshade]", "[equalizer]", "[equalizerws]"};
    static const short sz[RG_COUNT][2] = {{275,116},{275,14},{275,116},{275,14}};
    static int cnt[RG_COUNT][256], pt[RG_COUNT][8192]; int nc[RG_COUNT] = {0}, np[RG_COUNT] = {0}, cur = -1, i, r;
    while (*t) {
        while (*t == ' ' || *t == '\t') t++;
        if (*t == '[') { cur = -1; for (i = 0; i < RG_COUNT; i++) if (!strncasecmp(t, sec[i], strlen(sec[i]))) cur = i; }
        else if (cur >= 0) {
            const char *eq = strchr(t, '=');
            if (eq && !strncasecmp(t, "NumPoints", 9)) nc[cur] = numbers(eq + 1, cnt[cur], 256);
            if (eq && !strncasecmp(t, "PointList", 9)) np[cur] = numbers(eq + 1, pt[cur], 8192) / 2;
        }
        t += strcspn(t, "\n"); if (*t) t++;
    }
    for (r = 0; r < RG_COUNT; r++) {
        int w = sz[r][0], h = sz[r][1], base = 0, any = 0, x, y; unsigned char *m;
        if (!nc[r] || !np[r]) continue;
        m = calloc((size_t)(w * h), 1); if (!m) abort();
        for (i = 0; i < nc[r]; i++) {              /* even-odd test at pixel centres */
            int c = cnt[r][i], a, b;
            if (c < 3 || base + c > np[r]) break;
            for (y = 0; y < h; y++) for (x = 0; x < w; x++) {
                int in_ = 0; double px = x + .5, py = y + .5;
                for (a = 0, b = c - 1; a < c; b = a++) {
                    int *A = pt[r] + (base + a) * 2, *B = pt[r] + (base + b) * 2;
                    if ((A[1] > py) != (B[1] > py) && px < (B[0]-A[0]) * (py-A[1]) / (B[1]-A[1]) + A[0]) in_ = !in_;
                }
                if (in_) { m[y * w + x] = 1; any = 1; }
            }
            base += c;
        }
        if (any) { k->region[r] = m; k->rg_w[r] = w; k->rg_h[r] = h; } else free(m);
    }
}

/* ------------------------------------------------------------- loading */
static int have[S_COUNT];
static void take(Skin *k, const char *file, const unsigned char *d, size_t n)
{
    const char *b = file, *p; char base[32]; int i, l;
    for (p = file; *p; p++)
        if ((*p == '/' || *p == '\\' || *p == ':') && strcasecmp(p, "/bmp") && strcasecmp(p, "/txt")) b = p + 1;
    l = (int)strcspn(b, "./"); if (l > 31 || !b[l]) return;
    memcpy(base, b, (size_t)l); base[l] = 0;
    if (!strcasecmp(b + l + 1, "bmp")) {
        Surf s = {0, 0, NULL};
        for (i = 0; i < S_COUNT; i++) if (!strcasecmp(base, names[i])) break;
        if (!strcasecmp(base, "nums_ex")) i = S_NUM;
        if (i == S_COUNT || (i == S_NUM && have[i] && k->num_ex)) return;
        if (!bmp_load(&s, d, n)) return;
        if (i == S_NUM) k->num_ex = !strcasecmp(base, "nums_ex");
        free(k->s[i].px); k->s[i] = s; have[i] = 1;
        return;
    }
    if (!strcasecmp(b + l + 1, "txt")) {
        char *t = malloc(n + 1); if (!t) return;
        memcpy(t, d, n); t[n] = 0;
        if (!strcasecmp(base, "viscolor")) parse_vis(k, t);
        if (!strcasecmp(base, "pledit")) parse_pledit(k, t);
        if (!strcasecmp(base, "region")) parse_region(k, t);
        free(t);
    }
}
static int load_zip(Skin *k, const void *mem, size_t n)
{
    mz_zip_archive z; unsigned i, c; memset(&z, 0, sizeof z);
    if (!mz_zip_reader_init_mem(&z, mem, n, 0)) return 0;
    c = mz_zip_reader_get_num_files(&z);
    for (i = 0; i < c && i < 2000; i++) {
        mz_zip_archive_file_stat st; void *d; size_t len;
        if (!mz_zip_reader_file_stat(&z, i, &st) || st.m_is_directory || st.m_uncomp_size > 16u << 20) continue;
        if (!(d = mz_zip_reader_extract_to_heap(&z, i, &len, 0))) continue;
        take(k, st.m_filename, d, len); mz_free(d);
    }
    mz_zip_reader_end(&z);
    return 1;
}
static unsigned char *slurp(const char *p, size_t *n)
{
    FILE *f = fopen(p, "rb"); long l; unsigned char *d;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); l = ftell(f); rewind(f);
    if (l <= 0 || l > 64L << 20 || !(d = malloc((size_t)l))) { fclose(f); return NULL; }
    *n = fread(d, 1, (size_t)l, f); fclose(f); return d;
}
static void skin_free(Skin *k)
{
    int i;
    for (i = 0; i < S_COUNT; i++) free(k->s[i].px);
    for (i = 0; i < RG_COUNT; i++) free(k->region[i]);
    memset(k, 0, sizeof *k);
}
static int found(void) { int i, n = 0; for (i = 0; i < S_COUNT; i++) n += have[i]; return n; }

int skin_load(const char *path)
{
    Skin k; size_t n; unsigned char *d; int i, ok = 1;
    memset(&k, 0, sizeof k); memset(have, 0, sizeof have);
    load_zip(&k, defskin, sizeof defskin); k.eqex = 1;
    if (path && *path) {
        memset(have, 0, sizeof have); k.num_ex = 0;
        if (is_dir(path)) {
            DIR *dir = opendir(path); struct dirent *e; char f[PATHMAX];
            while (dir && (e = readdir(dir)) != NULL) {
                if (e->d_name[0] == '.') continue;
                NATIVE_LEAF(e->d_name);
#ifdef __riscos__
                snprintf(f, sizeof f, "%s.%s", path, e->d_name);
#else
                snprintf(f, sizeof f, "%s/%s", path, e->d_name);
#endif
                if (!is_dir(f) && (d = slurp(f, &n)) != NULL) { take(&k, e->d_name, d, n); free(d); }
            }
            if (dir) closedir(dir);
        } else if ((d = slurp(path, &n)) != NULL) { load_zip(&k, d, n); free(d); }
        ok = found() > 0;
        if (!ok) { skin_free(&k); return 0; }
        if (!have[S_NUM]) k.num_ex = 1;
        k.eqex = have[S_EQEX] || !have[S_EQ];
        if (have[S_VOL] && !have[S_BAL]) {         /* very old skins share one sheet */
            surf_new(&k.s[S_BAL], k.s[S_VOL].w, k.s[S_VOL].h);
            memcpy(k.s[S_BAL].px, k.s[S_VOL].px, (size_t)k.s[S_VOL].w * (size_t)k.s[S_VOL].h * 4);
        }
    }
    for (i = 0; i < S_COUNT; i++)
        if (!k.s[i].px) surf_new(&k.s[i], need[i][0], need[i][1]);
    skin_free(&skin); skin = k;
    return ok;
}

/* collect skins (.wsz/.zip files and folders) from a directory */
int skin_scan(const char *dir, char **out, int n, int max)
{
    DIR *d = opendir(dir); struct dirent *e; char f[PATHMAX];
    if (!d) return n;
    while ((e = readdir(d)) != NULL && n < max) {
        size_t l = strlen(e->d_name); const char *x = l > 4 ? e->d_name + l - 4 : "";
        int zip = l > 4 && (*x == '.' || *x == '/') && (!strcasecmp(x + 1, "wsz") || !strcasecmp(x + 1, "zip"));
        if (e->d_name[0] == '.') continue;
        NATIVE_LEAF(e->d_name);
#ifdef __riscos__
        snprintf(f, sizeof f, "%s.%s", dir, e->d_name);
#else
        snprintf(f, sizeof f, "%s/%s", dir, e->d_name);
#endif
        if (zip || is_dir(f)) out[n++] = xstrdup(f);
    }
    closedir(d);
    return n;
}
