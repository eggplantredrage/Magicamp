/* The list of tracks; M3U/M3U8 and PLS reading, M3U writing. */
#include "magicamp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <sys/stat.h>

Track *pl; int pl_n, pl_cur = -1;
static int cap;
static int *order, order_n, order_at;      /* shuffle order */

#ifdef __riscos__
#define SEP '.'
#define EXT '/'
#else
#define SEP '/'
#define EXT '.'
#endif

char *xstrdup(const char *s)
{ size_t n = strlen(s) + 1; char *p = malloc(n); if (!p) abort(); memcpy(p, s, n); return p; }
int is_dir(const char *p) { struct stat s; return !stat(p, &s) && S_ISDIR(s.st_mode); }

static void add(const char *path, const char *title, double len)
{
    Track *t;
    if (pl_n == cap) { cap = cap ? cap * 2 : 64; pl = realloc(pl, (size_t)cap * sizeof *pl); if (!pl) abort(); }
    t = &pl[pl_n++]; memset(t, 0, sizeof *t);
    t->path = xstrdup(path); t->len = len;
    if (title && *title) t->title = xstrdup(title);
}
static const char *ext_of(const char *p)
{
    const char *e = strrchr(p, EXT), *alt = strrchr(p, '.');
    if (e && strlen(e) <= 6) return e + 1;
    return alt && strlen(alt) <= 6 ? alt + 1 : "";
}
static int listed(const char *e)           /* plausible audio file in a folder scan */
{
    static const char *k[] = {"mp3","mp2","ogg","oga","flac","wav","aif","aiff",0};
    int i; for (i = 0; k[i]; i++) if (!strcasecmp(e, k[i])) return 1;
    return 0;
}
#ifdef __riscos__
#include <kernel.h>
static int listed_file(const char *p)      /* by name or by filetype */
{
    _kernel_osfile_block b; int t;
    if (listed(ext_of(p))) return 1;
    if (_kernel_osfile(17, p, &b) != 1) return 0;
    t = (b.load >> 8) & 0xFFF;
    return t == 0x1AD || t == 0xFB1;       /* AMPEG, Wave */
}
#else
static int listed_file(const char *p) { return listed(ext_of(p)); }
#endif

static int cmp_str(const void *a, const void *b) { return strcasecmp(*(char *const *)a, *(char *const *)b); }
static int add_dir(const char *dir, int depth)
{
    DIR *d; struct dirent *e; char **v = NULL; int n = 0, c = 0, i, added = 0;
    if (depth > 12 || !(d = opendir(dir))) return 0;
    while ((e = readdir(d)) != NULL) {
        char p[PATHMAX];
        if (e->d_name[0] == '.') continue;
        NATIVE_LEAF(e->d_name);
        if (snprintf(p, sizeof p, "%s%c%s", dir, SEP, e->d_name) >= (int)sizeof p) continue;
        if (n == c) { c = c ? c * 2 : 32; v = realloc(v, (size_t)c * sizeof *v); if (!v) abort(); }
        v[n++] = xstrdup(p);
    }
    closedir(d);
    if (n) qsort(v, (size_t)n, sizeof *v, cmp_str);
    for (i = 0; i < n; i++) {
        if (is_dir(v[i])) added += add_dir(v[i], depth + 1);
        else if (listed_file(v[i])) { add(v[i], NULL, 0); added++; }
        free(v[i]);
    }
    free(v);
    return added;
}

static int absolute(const char *p)
{
#ifdef __riscos__
    return strchr(p, ':') || strchr(p, '$') || *p == '<' || *p == '/';
#else
    return *p == '/';
#endif
}
static void unescape(char *s)              /* file://%20 style */
{
    char *o = s; unsigned v;
    for (; *s; s++) if (*s == '%' && sscanf(s + 1, "%2x", &v) == 1) { *o++ = (char)v; s += 2; } else *o++ = *s;
    *o = 0;
}
static int add_list(const char *file, int pls)
{
    FILE *f = fopen(file, "r"); char l[PATHMAX * 2], title[512] = "", dir[PATHMAX]; double len = 0; int n = 0, first = 1;
    char *s;
    if (!f) return 0;
    snprintf(dir, sizeof dir, "%s", file);
    s = strrchr(dir, SEP); if (s) s[1] = 0; else dir[0] = 0;
    while (fgets(l, sizeof l, f)) {
        char *p = l;
        p[strcspn(p, "\r\n")] = 0;
        if (first && !memcmp(p, "\xEF\xBB\xBF", 3)) p += 3;
        first = 0;
        if (pls) { if (strncasecmp(p, "File", 4) || !(p = strchr(p, '='))) continue; p++; }
        else if (!strncmp(p, "#EXTINF:", 8)) {
            char *c = strchr(p, ','); len = atof(p + 8); if (len < 0) len = 0;
            snprintf(title, sizeof title, "%s", c ? c + 1 : ""); continue;
        } else if (*p == '#') continue;
        if (!*p) continue;
        if (!strncmp(p, "file://", 7)) { p += 7; unescape(p); }
#ifndef __riscos__
        { char *q; if (!strchr(p, '/')) for (q = p; *q; q++) if (*q == '\\') *q = '/'; }
#endif
        if (absolute(p)) add(p, title, len);
        else { char full[PATHMAX * 3 + 8]; snprintf(full, sizeof full, "%s%s", dir, p); add(full, title, len); }
        title[0] = 0; len = 0; n++;
    }
    fclose(f);
    return n;
}

int pl_add(const char *path)
{
    const char *e = ext_of(path); int n = 0;
    if (is_dir(path)) n = add_dir(path, 0);
    else if (!strcasecmp(e, "m3u") || !strcasecmp(e, "m3u8")) n = add_list(path, 0);
    else if (!strcasecmp(e, "pls")) n = add_list(path, 1);
    else { FILE *f = fopen(path, "rb"); if (f) { fclose(f); add(path, NULL, 0); n = 1; } }
    pl_shuffle_reset();
    return n;
}
static void drop(int i) { free(pl[i].path); free(pl[i].title); }
void pl_clear(void) { int i; for (i = 0; i < pl_n; i++) drop(i); pl_n = 0; pl_cur = -1; pl_shuffle_reset(); }
void pl_remove(int which)
{
    int i, o = 0, cur = -1;
    for (i = 0; i < pl_n; i++) {
        int kill = which == 0 ? pl[i].sel : which == 1 ? !pl[i].sel : pl[i].bad;
        if (kill) { drop(i); continue; }
        if (i == pl_cur) cur = o;
        pl[o++] = pl[i];
    }
    pl_n = o; pl_cur = cur; pl_shuffle_reset();
}
static int by_title(const void *a, const void *b)
{ const Track *x = a, *y = b; return strcasecmp(x->title ? x->title : x->path, y->title ? y->title : y->path); }
static int by_path(const void *a, const void *b) { return strcasecmp(((const Track *)a)->path, ((const Track *)b)->path); }
void pl_sort(int how)
{
    char *cur = pl_cur >= 0 ? pl[pl_cur].path : NULL; int i;
    if (pl_n < 2) return;
    if (how == 0) { while (pl_probe_some(64)) {} qsort(pl, (size_t)pl_n, sizeof *pl, by_title); }
    if (how == 1) qsort(pl, (size_t)pl_n, sizeof *pl, by_path);
    if (how == 2) for (i = 0; i < pl_n / 2; i++) { Track t = pl[i]; pl[i] = pl[pl_n-1-i]; pl[pl_n-1-i] = t; }
    if (how == 3) for (i = pl_n - 1; i > 0; i--) { int j = rand() % (i + 1); Track t = pl[i]; pl[i] = pl[j]; pl[j] = t; }
    for (i = 0; i < pl_n; i++) if (pl[i].path == cur) pl_cur = i;
    pl_shuffle_reset();
}
void pl_move(int dir)
{
    int i;
    if (!pl_n || pl[dir < 0 ? 0 : pl_n - 1].sel) return;
    for (i = dir < 0 ? 1 : pl_n - 2; i >= 0 && i < pl_n; i -= dir) if (pl[i].sel) {
        Track t = pl[i]; pl[i] = pl[i+dir]; pl[i+dir] = t;
        if (pl_cur == i) pl_cur = i + dir; else if (pl_cur == i + dir) pl_cur = i;
    }
    pl_shuffle_reset();
}
int pl_save(const char *path)
{
    FILE *f = fopen(path, "w"); int i;
    if (!f) return 0;
    fputs("#EXTM3U\n", f);
    for (i = 0; i < pl_n; i++) {
        if (pl[i].title) fprintf(f, "#EXTINF:%d,%s\n", (int)(pl[i].len + .5), pl[i].title);
        fprintf(f, "%s\n", pl[i].path);
    }
    return !fclose(f);
}
int pl_probe_some(int max)
{
    static int at; int i, n = 0;
    for (i = 0; i < pl_n && n < max; i++) {
        Track *t; char b[600]; double len;
        if (at >= pl_n) at = 0;
        t = &pl[at++];
        if (t->probed) continue;
        t->probed = 1; n++;
        t->bad = (unsigned char)!eng_probe(t->path, b, sizeof b, &len);
        if (!t->bad || !t->title) { free(t->title); t->title = xstrdup(b); }
        if (len > 0) t->len = len;
    }
    return n;
}
const char *pl_name(int i)
{
    const char *b;
    if (pl[i].title) return pl[i].title;
    b = strrchr(pl[i].path, SEP); return b ? b + 1 : pl[i].path;
}
void pl_shuffle_reset(void) { order_n = 0; }
int pl_step(int dir, int shuffle, int repeat)
{
    int i, n;
    if (!pl_n) return -1;
    if (!shuffle) {
        n = pl_cur + dir;
        if (pl_cur < 0) return 0;
        if (n < 0 || n >= pl_n) return repeat ? (n + pl_n) % pl_n : -1;
        return n;
    }
    if (order_n != pl_n) {
        order = realloc(order, (size_t)pl_n * sizeof *order); if (!order) abort();
        order_n = pl_n; for (i = 0; i < pl_n; i++) order[i] = i;
        for (i = pl_n - 1; i > 0; i--) { int j = rand() % (i + 1), t = order[i]; order[i] = order[j]; order[j] = t; }
        order_at = -1;
        for (i = 0; i < pl_n; i++) if (order[i] == pl_cur) { order[i] = order[0]; order[0] = pl_cur; order_at = 0; }
    } else for (i = 0; i < pl_n; i++) if (order[i] == pl_cur) order_at = i;
    n = order_at + dir;
    if (n < 0) { if (!repeat) return -1; n = pl_n - 1; }
    if (n >= pl_n) { if (!repeat) return -1; n = 0; }
    return order[n];
}
