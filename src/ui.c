/* The three windows: drawing, hit testing, docking, menus, settings.
 * All coordinates inside a window are unscaled skin pixels. */
#include "magicamp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <math.h>

typedef struct { int x, y, w, h, open, shade, dirty; } Win;
static Win win[W_COUNT] = { {60,60,275,116,1,0,1}, {60,176,275,116,1,0,1}, {60,292,275,174,1,0,1}, {60,60,ABOUT_W,ABOUT_H,0,0,1} };
static int pl_fullh = 174;
static Surf surf[W_COUNT];
static int scale = 0, volume = 80, balance = 0, shuffle, repeat, remaining, vis_mode, ontop;
static int eq_on_, eq_auto, eq[11];
static int focus = -1;
static char skin_path[PATHMAX], title[640], msg[128]; static int msg_ms;
static int scroll_px, scroll_ms, vis_ms, blink_ms;
static float bar[19], peak[19], peak_v[19];
static int pl_top, pl_anchor;
#ifdef __riscos__
#define ABOUT_MS 50         /* leave time for the rest of the desktop */
#else
#define ABOUT_MS 30
#endif

/* what the mouse is holding */
enum { H_NONE, H_MOVE, H_VOL, H_BAL, H_POS, H_EQ, H_SCROLL, H_SIZE, H_PLDRAG, H_PLMENU, H_BTN };
static int hold, hold_win, hold_i, hold_dx, hold_dy, seek_to, over;
static int drag_mx, drag_my, drag_x[W_COUNT], drag_y[W_COUNT], drag_set[W_COUNT];

enum { B_NONE, B_MENU, B_MIN, B_SHADE, B_CLOSE, B_PREV, B_PLAY, B_PAUSE, B_STOP, B_NEXT, B_EJECT,
       B_SHUF, B_REP, B_EQ, B_PL, B_TIME, B_VIS, B_ON, B_AUTO, B_PRESET, B_CLUT, B_INFO };
enum { M_OPEN = 1, M_DIR, M_SKINS, M_EQ, M_PL, M_SHUF, M_REP, M_TIME, M_VIS, M_TOP, M_ABOUT, M_QUIT, M_EQFLAT,
       M_SORT0, M_SORT1, M_SORT2, M_SORT3, M_DEAD, M_CLEAR, M_INFO, M_SCALE = 40, M_PRESET = 100, M_SKIN = 1000 };

static void dirty(int w) { win[w].dirty = 1; }
static void all_dirty(void) { int i; for (i = 0; i < W_COUNT; i++) win[i].dirty = 1; }
int ui_dirty(int w) { return win[w].dirty; }
int ui_scale(void) { return scale; }
static void say(const char *s) { snprintf(msg, sizeof msg, "%s", s); msg_ms = 1200; dirty(W_MAIN); }
void ui_message(const char *s) { say(s); msg_ms = 5000; }

/* ----------------------------------------------------- window placement */
static int wh(int i) { return win[i].shade ? 14 : win[i].h; }
static void shape(int i)
{
    int r = i == W_MAIN ? (win[i].shade ? RG_MAINWS : RG_MAIN) : win[i].shade ? RG_EQWS : RG_EQ;
    if (i >= W_PL) plat_shape(i, NULL, 0, 0);
    else plat_shape(i, skin.region[r], skin.rg_w[r], skin.rg_h[r]);
}
static void place(int i) { Win *w = &win[i]; plat_move(i, w->x, w->y, w->w * scale, wh(i) * scale, w->open); }
void ui_relayout(void) { int i; for (i = 0; i < W_COUNT; i++) { place(i); shape(i); } all_dirty(); }

static int touches(int a, int b)
{
    int ax = win[a].x, ay = win[a].y, aw = win[a].w * scale, ah = wh(a) * scale;
    int bx = win[b].x, by = win[b].y, bw = win[b].w * scale, bh = wh(b) * scale;
    int xo = ax < bx + bw && bx < ax + aw, yo = ay < by + bh && by < ay + ah;
    return a != W_ABOUT && b != W_ABOUT && win[a].open && win[b].open &&
        ((xo && (ay + ah == by || by + bh == ay)) || (yo && (ax + aw == bx || bx + bw == ax)));
}
static void attached(int root, int set[W_COUNT])
{
    int i, j, again = 1;
    memset(set, 0, sizeof(int) * W_COUNT); set[root] = 1;
    while (again) for (again = 0, i = 0; i < W_COUNT; i++) if (set[i])
        for (j = 0; j < W_COUNT; j++) if (!set[j] && touches(i, j)) set[j] = again = 1;
}
/* change a window's height, carrying along whatever is docked underneath */
static void set_height(int i, int shade, int h)
{
    int old = wh(i) * scale, set[W_COUNT], below[W_COUNT] = {0}, j, k, again = 1, d;
    attached(i, set);
    for (j = 0; j < W_COUNT; j++) below[j] = j != i && set[j] && touches(i, j) && win[j].y == win[i].y + old;
    while (again) for (again = 0, j = 0; j < W_COUNT; j++) if (below[j])
        for (k = 0; k < W_COUNT; k++) if (k != i && !below[k] && touches(j, k) && win[k].y == win[j].y + wh(j) * scale) below[k] = again = 1;
    win[i].shade = shade; win[i].h = h; d = wh(i) * scale - old;
    for (j = 0; j < W_COUNT; j++) if (below[j]) { win[j].y += d; place(j); }
    place(i); shape(i); dirty(i);
}
static void set_scale(int s)
{
    int i, old = scale;
    if (s < 1) s = 1;
    if (s > 4) s = 4;
    if (s == old) return;
    for (i = 1; i < W_COUNT; i++) {                /* keep the arrangement */
        win[i].x = win[0].x + (win[i].x - win[0].x) * s / old;
        win[i].y = win[0].y + (win[i].y - win[0].y) * s / old;
    }
    scale = s; ui_relayout();
}
static void snap(int *v, int size, int lo, int hi, int *best)
{ int d = lo - *v; if (abs(d) < abs(*best)) *best = d; d = hi - (*v + size); if (abs(d) < abs(*best)) *best = d; }
static void drag_windows(int sx, int sy)
{
    int i, j, dx = sx - drag_mx, dy = sy - drag_my, W, H, lim = 10 * scale, bx = lim, by = lim;
    plat_screen(&W, &H);
    for (i = 0; i < W_COUNT; i++) if (drag_set[i]) {
        int x = drag_x[i] + dx, y = drag_y[i] + dy, w = win[i].w * scale, h = wh(i) * scale;
        snap(&x, w, 0, W, &bx); snap(&y, h, 0, H, &by);
        for (j = 0; j < W_COUNT; j++) if (!drag_set[j] && win[j].open && j != W_ABOUT) {
            int ox = win[j].x, oy = win[j].y, ow = win[j].w * scale, oh = wh(j) * scale;
            if (y < oy + oh + lim && y + h > oy - lim) { snap(&x, w, ox, ox + ow, &bx); snap(&x, w, ox + ow, ox, &bx); }
            if (x < ox + ow + lim && x + w > ox - lim) { snap(&y, h, oy, oy + oh, &by); snap(&y, h, oy + oh, oy, &by); }
        }
    }
    if (abs(bx) >= lim) bx = 0;
    if (abs(by) >= lim) by = 0;
    for (i = 0; i < W_COUNT; i++) if (drag_set[i]) {
        win[i].x = drag_x[i] + dx + bx; win[i].y = drag_y[i] + dy + by; place(i);
    }
}
static void toggle_win(int i) { win[i].open = !win[i].open; place(i); shape(i); dirty(i); dirty(W_MAIN); }

/* ------------------------------------------------------------- playback */
static const char *auto_file(void) { static char f[PATHMAX]; snprintf(f, sizeof f, "%sautoeq", plat_config()); return f; }
static void eq_apply(void) { eng_eq(eq_on_, eq); dirty(W_EQ); }
static void auto_save(void)
{
    FILE *f; int i;
    if (!eq_auto || pl_cur < 0 || !(f = fopen(auto_file(), "a"))) return;
    for (i = 0; i < 11; i++) fprintf(f, "%d ", eq[i]);
    fprintf(f, "%s\n", pl[pl_cur].path); fclose(f);
}
static void auto_load(const char *path)            /* last entry for a file wins */
{
    FILE *f = fopen(auto_file(), "r"); char l[PATHMAX + 128]; int v[11], n, i;
    if (!f) return;
    while (fgets(l, sizeof l, f)) {
        l[strcspn(l, "\r\n")] = 0;
        if (sscanf(l, "%d %d %d %d %d %d %d %d %d %d %d %n", v, v+1, v+2, v+3, v+4, v+5, v+6, v+7, v+8, v+9, v+10, &n) == 11
            && !strcmp(l + n, path))
            for (i = 0; i < 11; i++) eq[i] = v[i] < -120 ? -120 : v[i] > 120 ? 120 : v[i];
    }
    fclose(f); eq_apply();
}
static int rows(void) { return (win[W_PL].h - 58) / TEXT_H; }
static void show_row(int i)
{
    if (i < pl_top) pl_top = i;
    if (i >= pl_top + rows()) pl_top = i - rows() + 1;
    if (pl_top > pl_n - rows()) pl_top = pl_n - rows();
    if (pl_top < 0) pl_top = 0;
    dirty(W_PL);
}
static void play_index(int i)
{
    int tries;
    for (tries = 0; i >= 0 && i < pl_n && tries <= pl_n; tries++) {
        Track *t = &pl[i];
        pl_cur = i;
        if (eng_open(t->path)) {
            t->bad = 0;
            if (!t->probed) { char b[600]; double l; t->probed = 1; if (eng_probe(t->path, b, sizeof b, &l)) { free(t->title); t->title = xstrdup(b); } }
            if (eng_len() > 0) t->len = eng_len();
            snprintf(title, sizeof title, "%d. %s (%d:%02d)", i + 1, pl_name(i), (int)t->len / 60, (int)t->len % 60);
            scroll_px = 0; if (eq_auto) auto_load(t->path);
            eng_play(); show_row(i); all_dirty(); return;
        }
        t->bad = 1; i = pl_step(1, shuffle, 0);
    }
    eng_close(); title[0] = 0; all_dirty();
    if (pl_n) ui_message("No playable files");
}
static void do_play(void)
{
    if (eng_state() == ST_PAUSE) eng_pause(0);
    else if (!pl_n) plat_ask(ASK_PLAY);
    else play_index(pl_cur < 0 ? 0 : pl_cur);
    dirty(W_MAIN);
}
static void do_step(int d)
{
    int i = pl_step(d, shuffle, repeat), st = eng_state();
    if (i < 0) { if (d > 0) return; i = pl_cur < 0 ? 0 : pl_cur; }
    if (!pl_n) return;
    play_index(i);
    if (st == ST_STOP) eng_stop();
    if (st == ST_PAUSE) eng_pause(1);
}
static void do_stop(void) { eng_stop(); all_dirty(); }
static void set_volume(int v)
{
    char b[40]; volume = v < 0 ? 0 : v > 100 ? 100 : v; eng_volume(volume, balance);
    snprintf(b, sizeof b, "Volume: %d%%", volume); say(b); dirty(W_EQ);
}
static void set_balance(int v)
{
    char b[40]; if (abs(v) < 10) v = 0;
    balance = v < -100 ? -100 : v > 100 ? 100 : v; eng_volume(volume, balance);
    if (!balance) snprintf(b, sizeof b, "Balance: center");
    else snprintf(b, sizeof b, "Balance: %d%% %s", abs(balance), balance < 0 ? "left" : "right");
    say(b); dirty(W_EQ);
}

/* ------------------------------------------------------------ skin text */
static void skin_char(Surf *d, int x, int y, unsigned c)
{
    static const char r1[] = "0123456789\1.:()-'!_+\\/[]^&%,=$#";
    static const char fold[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYPSaaaaaaaceeeeiiiidnooooo/ouuuuypy";
    int row = 0, col = 30; const char *p;
    if (c == 0xC5 || c == 0xE5) { row = 2; col = 0; }
    else if (c == 0xD6 || c == 0xF6) { row = 2; col = 1; }
    else if (c == 0xC4 || c == 0xE4) { row = 2; col = 2; }
    else {
        if (c >= 0xC0 && c < 0x100) c = (unsigned char)fold[c - 0xC0];
        if (c == 0x152 || c == 0x153) c = 'o';
        if (c == 0x2018 || c == 0x2019 || c == '`') c = '\'';
        if (c == 0x201C || c == 0x201D) c = '"';
        if (c == 0x2013 || c == 0x2014 || c == '~') c = '-';
        if (c == '<' || c == '{') c = '(';
        if (c == '>' || c == '}') c = ')';
        if (c == '|') c = '/';
        if (c == ';') c = ':';
        if (c == 0x2026) c = 1;
        if (c < 128 && isalpha((int)c)) col = toupper((int)c) - 'A';
        else if (c == '"') col = 26;
        else if (c == '@') col = 27;
        else if (c == '?') { row = 2; col = 3; }
        else if (c == '*') { row = 2; col = 4; }
        else if (c == ' ') col = 30;
        else if (c && c < 128 && (p = strchr(r1, (int)c)) != NULL) { row = 1; col = (int)(p - r1); }
        else if (c >= 128) { row = 2; col = 3; }
    }
    blit(d, x, y, &skin.s[S_TEXT], col * 5, row * 6, 5, 6);
}
static int skin_len(const char *s) { int n = 0; while (*s) { utf8_next(&s); n++; } return n; }
/* draws into a clip box, starting `off` pixels into the string, padding with blanks */
static void skin_text(Surf *d, int x, int y, int w, const char *s, int off)
{
    static Surf t; int px = -off;
    if (t.w != w) surf_new(&t, w, 6);
    while (px < w) { unsigned c = *s ? utf8_next(&s) : ' '; if (px > -5) skin_char(&t, px, 0, c); px += 5; }
    blit(d, x, y, &t, 0, 0, w, 6);
}

/* ---------------------------------------------------------- main window */
static int is_held(int w, int id) { return hold == H_BTN && hold_win == w && hold_i == id && over; }
static void time_parts(int *neg, int *m, int *s)
{
    double p = hold == H_POS ? seek_to * eng_len() / 1000 : eng_pos(), l = eng_len(); int t;
    *neg = remaining && l > 0; if (*neg) p = l - p;
    t = p < 0 ? 0 : (int)p; *m = t / 60; *s = t % 60;
}
static void digit(Surf *d, int x, int v) { blit(d, x, 26, &skin.s[S_NUM], v * 9, 0, 9, 13); }

static void draw_vis(Surf *d, int X, int Y, int W, int H)
{
    int x, y, i, st = eng_state(); const uint32_t *c = skin.vis;
    if (vis_mode == 2) return;
    if (H == 16) for (y = 0; y < H; y++) for (x = 0; x < W; x++)
        d->px[(Y+y) * d->w + X + x] = (x & 1) == 0 && (y & 1) ? c[1] : c[0];
    else fill(d, X, Y, W, H, c[0]);
    if (st == ST_STOP) return;
    if (vis_mode == 0) {
        for (i = 0; i < 19 && i * 4 + 3 <= W; i++) {
            int h = (int)(bar[i] * H + .5f), p = (int)(peak[i] * H + .5f);
            for (y = 0; y < h; y++) fill(d, X + i*4, Y + H - 1 - y, 3, 1, c[2 + 15 - y * 15 / (H - 1)]);
            if (p > 0) fill(d, X + i*4, Y + H - (p > H ? H : p), 3, 1, c[23]);
        }
    } else {
        float v[VIS_N]; int last = -1; eng_vis(v);
        for (x = 0; x < W; x++) {
            int a, b, q = (int)(H / 2 - v[x * VIS_N / W] * H * .7f);
            q = q < 0 ? 0 : q > H - 1 ? H - 1 : q;
            if (last < 0) last = q;
            a = q < last ? q : last; b = q < last ? last : q;
            for (y = a; y <= b; y++) { int k = abs(y - H / 2) * 5 / (H / 2 + 1); d->px[(Y+y) * d->w + X + x] = c[18 + (k > 4 ? 4 : k)]; }
            last = q;
        }
    }
}
static int pos_px(int range)
{
    double l = eng_len(); int v;
    if (hold == H_POS) return seek_to * range / 1000;
    if (l <= 0) return 0;
    v = (int)(eng_pos() / l * range); return v > range ? range : v;
}
static void draw_main(Surf *d)
{
    const Surf *T = &skin.s[S_TITLE]; Win *w = &win[W_MAIN]; int on = focus == W_MAIN, neg, m, s, i, st = eng_state(); char b[16];
    static const short cb[6][4] = {{16,88,23,18},{39,88,23,18},{62,88,23,18},{85,88,23,18},{108,88,22,18},{136,89,22,16}};
    static const short cs[6] = {0,23,46,69,92,114};
    time_parts(&neg, &m, &s);
    if (w->shade) {
        blit(d, 0, 0, T, 27, on ? 29 : 42, 275, 14);
        if (is_held(W_MAIN, B_MENU)) blit(d, 6, 3, T, 0, 9, 9, 9);
        if (is_held(W_MAIN, B_MIN)) blit(d, 244, 3, T, 9, 9, 9, 9);
        blit(d, 254, 3, T, is_held(W_MAIN, B_SHADE) ? 9 : 0, 27, 9, 9);
        if (is_held(W_MAIN, B_CLOSE)) blit(d, 264, 3, T, 18, 9, 9, 9);
        draw_vis(d, 79, 5, 38, 5);
        if (st != ST_STOP) {
            snprintf(b, sizeof b, "%c%02d %02d", neg ? '-' : ' ', m % 100, s);
            skin_text(d, 125, 4, 15, b, 0); skin_text(d, 143, 4, 10, b + 4, 0);
            blit(d, 226, 4, T, 0, 36, 17, 7);
            i = pos_px(13); blit(d, 227 + i, 4, T, i < 4 ? 17 : i > 9 ? 23 : 20, 36, 3, 7);
        }
        return;
    }
    blit(d, 0, 0, &skin.s[S_MAIN], 0, 0, 275, 116);
    blit(d, 0, 0, T, 27, on ? 0 : 15, 275, 14);
    blit(d, 6, 3, T, 0, is_held(W_MAIN, B_MENU) ? 9 : 0, 9, 9);
    blit(d, 244, 3, T, 9, is_held(W_MAIN, B_MIN) ? 9 : 0, 9, 9);
    blit(d, 254, 3, T, is_held(W_MAIN, B_SHADE) ? 9 : 0, 18, 9, 9);
    blit(d, 264, 3, T, 18, is_held(W_MAIN, B_CLOSE) ? 9 : 0, 9, 9);
    blit(d, 10, 22, T, 304, 0, 8, 43);
    if (ontop) blit(d, 10, 33, T, 312, 55, 8, 7);
    if (scale > 1) blit(d, 10, 47, T, 328, 69, 8, 8);
    if (hold == H_BTN && over && hold_i >= B_CLUT && hold_i < B_CLUT + 5) { i = hold_i - B_CLUT; blit(d, 10, 25 + i * 8, T, 304 + 8 * i, 47 + i * 8, 8, 8); }
    /* status and clock */
    if (st == ST_PLAY) { blit(d, 26, 28, &skin.s[S_PLAYP], 0, 0, 9, 9); blit(d, 24, 28, &skin.s[S_PLAYP], 36, 0, 3, 9); }
    else blit(d, 26, 28, &skin.s[S_PLAYP], st == ST_PAUSE ? 9 : 18, 0, 9, 9);
    if (st != ST_STOP && !(st == ST_PAUSE && blink_ms > 1000)) {
        if (skin.num_ex) digit(d, 36, neg ? 11 : 10);
        else if (neg) blit(d, 38, 32, &skin.s[S_NUM], 20, 6, 5, 1);
        if (m > 99) { s = m % 60; m /= 60; }       /* long mixes: hours and minutes */
        digit(d, 48, m / 10 % 10); digit(d, 60, m % 10); digit(d, 78, s / 10); digit(d, 90, s % 10);
    }
    draw_vis(d, 24, 43, 76, 16);
    /* title, rates */
    if (msg_ms > 0) skin_text(d, 111, 27, 154, msg, 0);
    else if (!title[0]) skin_text(d, 111, 27, 154, APP_NAME " " APP_VER, 0);
    else if (skin_len(title) * 5 <= 155) skin_text(d, 111, 27, 154, title, 0);
    else {
        char l[1400]; int n = (skin_len(title) + 7) * 5;
        snprintf(l, sizeof l, "%s  ***  %s", title, title); skin_text(d, 111, 27, 154, l, scroll_px % n);
    }
    if (st != ST_STOP) {
        i = eng_kbps(); if (i > 999) snprintf(b, sizeof b, "%2dh", i / 100 % 100); else snprintf(b, sizeof b, "%3d", i);
        skin_text(d, 111, 43, 15, b, 0); snprintf(b, sizeof b, "%2d", eng_khz() % 100); skin_text(d, 156, 43, 10, b, 0);
    }
    i = st == ST_STOP ? 0 : eng_channels();
    blit(d, 212, 41, &skin.s[S_MONO], 29, i == 1 ? 0 : 12, 27, 12);
    blit(d, 239, 41, &skin.s[S_MONO], 0, i > 1 ? 0 : 12, 29, 12);
    /* sliders */
    blit(d, 107, 57, &skin.s[S_VOL], 0, (volume * 27 / 100) * 15, 68, 13);
    if (skin.s[S_VOL].h > 422) blit(d, 107 + volume * 51 / 100, 58, &skin.s[S_VOL], hold == H_VOL ? 0 : 15, 422, 14, 11);
    blit(d, 177, 57, &skin.s[S_BAL], 9, (abs(balance) * 27 / 100) * 15, 38, 13);
    if (skin.s[S_BAL].h > 422) blit(d, 177 + (balance + 100) * 24 / 200, 58, &skin.s[S_BAL], hold == H_BAL ? 0 : 15, 422, 14, 11);
    blit(d, 219, 58, &skin.s[S_SHUF], is_held(W_MAIN, B_EQ) ? 46 : 0, win[W_EQ].open ? 73 : 61, 23, 12);
    blit(d, 242, 58, &skin.s[S_SHUF], is_held(W_MAIN, B_PL) ? 69 : 23, win[W_PL].open ? 73 : 61, 23, 12);
    blit(d, 16, 72, &skin.s[S_POS], 0, 0, 248, 10);
    if (st != ST_STOP && eng_len() > 0) blit(d, 16 + pos_px(219), 72, &skin.s[S_POS], hold == H_POS ? 278 : 248, 0, 29, 10);
    for (i = 0; i < 6; i++) blit(d, cb[i][0], cb[i][1], &skin.s[S_CBUT], cs[i], is_held(W_MAIN, B_PREV + i) ? cb[i][3] : 0, cb[i][2], cb[i][3]);
    blit(d, 164, 89, &skin.s[S_SHUF], 28, (shuffle ? 30 : 0) + (is_held(W_MAIN, B_SHUF) ? 15 : 0), 47, 15);
    blit(d, 211, 89, &skin.s[S_SHUF], 0, (repeat ? 30 : 0) + (is_held(W_MAIN, B_REP) ? 15 : 0), 28, 15);
}

/* ------------------------------------------------------------ equalizer */
static float curve(float t)                        /* monotone-ish cubic through the 10 bands */
{
    int i = (int)t; float f = t - i, a, b, m0, m1;
    if (i > 8) { i = 8; f = 1; }
    a = eq[1+i]; b = eq[2+i];
    m0 = i ? (b - eq[i]) / 2.f : 0; m1 = i < 8 ? (eq[3+i] - a) / 2.f : 0;
    return a + f * (m0 + f * (3*(b-a) - 2*m0 - m1 + f * (m0 + m1 - 2*(b-a))));
}
static void draw_eq(Surf *d)
{
    const Surf *E = &skin.s[S_EQ], *X = &skin.s[S_EQEX]; int on = focus == W_EQ, i, x, last = -1;
    if (win[W_EQ].shade) {
        if (skin.eqex) {
            int v = volume * 94 / 100, b = (balance + 100) * 39 / 200;
            blit(d, 0, 0, X, 0, on ? 0 : 15, 275, 14);
            blit(d, 61 + v, 4, X, v < 31 ? 1 : v < 62 ? 4 : 7, 30, 3, 7);
            blit(d, 164 + b, 4, X, b < 13 ? 11 : b < 26 ? 14 : 17, 30, 3, 7);
            if (is_held(W_EQ, B_SHADE)) blit(d, 254, 3, X, 1, 47, 9, 9);
            if (is_held(W_EQ, B_CLOSE)) blit(d, 264, 3, X, 11, 47, 9, 9);
        } else blit(d, 0, 0, E, 0, on ? 134 : 149, 275, 14);
        return;
    }
    blit(d, 0, 0, E, 0, 0, 275, 116);
    blit(d, 0, 0, E, 0, on ? 134 : 149, 275, 14);
    if (skin.eqex) blit(d, 254, 3, X, 1, 38, 9, 9);
    blit(d, 264, 3, E, 0, is_held(W_EQ, B_CLOSE) ? 125 : 116, 9, 9);
    blit(d, 14, 18, E, (is_held(W_EQ, B_ON) ? 128 : 10) + (eq_on_ ? 59 : 0), 119, 26, 12);
    blit(d, 40, 18, E, (is_held(W_EQ, B_AUTO) ? 154 : 36) + (eq_auto ? 59 : 0), 119, 32, 12);
    blit(d, 217, 18, E, 224, is_held(W_EQ, B_PRESET) ? 176 : 164, 44, 12);
    blit(d, 86, 17, E, 0, 294, 113, 19);
    blit(d, 86, 17 + (120 - eq[0]) * 18 / 240, E, 0, 314, 113, 1);
    for (x = 0; x < 109; x++) {
        int y = (int)((120 - curve(x * 9 / 108.f)) * 18 / 240 + .5f), a, b;
        y = y < 0 ? 0 : y > 18 ? 18 : y; if (last < 0) last = y;
        a = y < last ? y : last; b = y < last ? last : y;
        for (; a <= b; a++) blit(d, 88 + x, 17 + a, E, 115, 294 + a, 1, 1);
        last = y;
    }
    for (i = 0; i < 11; i++) {
        int px = i ? 60 + 18 * i : 21, f = (eq[i] + 120) * 27 / 240;
        blit(d, px, 38, E, 13 + 15 * (f % 14), 164 + 65 * (f / 14), 14, 63);
        blit(d, px + 1, 38 + (120 - eq[i]) * 51 / 240, E, 0, hold == H_EQ && hold_i == i ? 176 : 164, 11, 11);
    }
}
static void set_eq(int i, int v)
{
    static const char *n[11] = {"Preamp","60 hz","170 hz","310 hz","600 hz","1 khz","3 khz","6 khz","12 khz","14 khz","16 khz"};
    char b[60]; if (abs(v) < 6) v = 0;
    eq[i] = v < -120 ? -120 : v > 120 ? 120 : v; eq_apply();
    snprintf(b, sizeof b, "EQ: %s %+.1f db", n[i], eq[i] / 10.0); say(b);
}
static const struct { const char *n; signed char v[11]; } preset[] = {
    {"Flat",       {0, 0,0,0,0,0,0,0,0,0,0}},      {"Rock",       {-3, 5,4,3,1,-1,0,2,4,4,5}},
    {"Pop",        {-2, -1,1,3,4,3,1,0,-1,-1,-1}}, {"Dance",      {-4, 7,6,2,0,0,-2,1,3,4,4}},
    {"Metal",      {-4, 5,4,0,-2,-1,2,4,5,5,4}},   {"Hip-hop",    {-4, 7,6,3,1,-1,-1,1,1,2,3}},
    {"Jazz",       {-2, 3,2,1,2,-1,-1,0,1,2,3}},   {"Classical",  {-1, 0,0,0,0,0,0,-2,-3,-3,-4}},
    {"Electronic", {-4, 6,5,1,0,-2,1,1,2,5,6}},    {"Full bass",  {-6, 9,8,6,3,0,-2,-3,-3,-3,-3}},
    {"Full treble",{-6, -5,-4,-3,-1,1,4,7,9,9,9}}, {"Vocal",      {-3, -3,-2,0,3,5,5,3,1,0,-1}},
    {"Small speakers",{-5, 6,8,6,3,0,1,2,4,5,6}},  {"Late night", {0, -4,-3,-1,1,2,2,1,0,-1,-2}},
};
#define NPRE ((int)(sizeof preset / sizeof preset[0]))

/* ------------------------------------------------------------- playlist */
static int plm = -1, plm_hot;                      /* open button menu, row under the pointer */
static const struct { short x, n, sx, bar, row[4]; } PLM[5] = {
    {14, 3, 0, 48, {111,130,149,0}}, {43, 4, 54, 100, {168,111,130,149}}, {72, 3, 104, 150, {111,130,149,0}},
    {101, 3, 154, 200, {111,130,149,0}}, {-44, 3, 204, 250, {111,130,149,0}} };
static int plm_x(int i) { return PLM[i].x < 0 ? win[W_PL].w + PLM[i].x : PLM[i].x; }

static void draw_pl(Surf *d)
{
    const Surf *P = &skin.s[S_PL]; Win *w = &win[W_PL]; int on = focus == W_PL, x, y, i, n = rows(), W = w->w, H = w->h, m, s, neg; char b[64];
    if (w->shade) {
        for (x = 25; x < W - 50; x += 25) blit(d, x, 0, P, 72, 57, 25, 14);
        blit(d, 0, 0, P, 72, 42, 25, 14); blit(d, W - 50, 0, P, 99, on ? 42 : 57, 50, 14);
        if (pl_cur >= 0) { snprintf(b, sizeof b, "%.55s", title); skin_text(d, 5, 4, W - 80, b, 0); }
        if (is_held(W_PL, B_SHADE)) blit(d, W - 21, 3, P, 150, 42, 9, 9);
        if (is_held(W_PL, B_CLOSE)) blit(d, W - 11, 3, P, 52, 42, 9, 9);
        return;
    }
    y = on ? 0 : 21;
    for (x = 25; x < W - 25; x += 25) blit(d, x, 0, P, 127, y, 25, 20);
    blit(d, 0, 0, P, 0, y, 25, 20); blit(d, (W - 100) / 2, 0, P, 26, y, 100, 20); blit(d, W - 25, 0, P, 153, y, 25, 20);
    if (is_held(W_PL, B_SHADE)) blit(d, W - 21, 3, P, 62, 42, 9, 9);
    if (is_held(W_PL, B_CLOSE)) blit(d, W - 11, 3, P, 52, 42, 9, 9);
    for (y = 20; y < H - 38; y += 29) { blit(d, 0, y, P, 0, 42, 12, 29); blit(d, W - 20, y, P, 31, 42, 20, 29); }
    fill(d, 12, 20, W - 32, H - 58, skin.pl_bg);
    for (i = 0; i < n && pl_top + i < pl_n; i++) {
        Track *t = &pl[pl_top + i]; uint32_t c = pl_top + i == pl_cur ? skin.pl_cur : skin.pl_text; int tw = 0;
        y = 22 + i * TEXT_H;
        if (t->sel) fill(d, 12, y, W - 32, TEXT_H, skin.pl_sel);
        if (t->bad) c = ((c >> 1) & 0x7F7F7F) + ((skin.pl_bg >> 1) & 0x7F7F7F);
        if (t->len > 0) { snprintf(b, sizeof b, "%d:%02d", (int)t->len / 60, (int)t->len % 60); tw = text_width(b); text_draw(d, W - 23 - tw, y, 60, b, c); }
        { char l[700]; snprintf(l, sizeof l, "%d. %s", pl_top + i + 1, pl_name(pl_top + i)); text_draw(d, 15, y, W - 42 - tw, l, c); }
    }
    for (x = 125; x < W - 150; x += 25) blit(d, x, H - 38, P, 179, 0, 25, 38);
    blit(d, 0, H - 38, P, 0, 72, 125, 38); blit(d, W - 150, H - 38, P, 126, 72, 150, 38);
    i = pl_n > n ? pl_top * (H - 58 - 18) / (pl_n - n) : 0;
    blit(d, W - 15, 20 + i, P, hold == H_SCROLL ? 61 : 52, 53, 8, 18);
    {   double sel = 0, tot = 0; char a[24]; int q;
        for (i = 0; i < pl_n; i++) { tot += pl[i].len; if (pl[i].sel) sel += pl[i].len; }
        m = (int)sel; q = (int)tot;
#define HMS(o, v) ((v) >= 3600 ? snprintf(o, sizeof o, "%d:%02d:%02d", (v)/3600, (v)/60%60, (v)%60) : snprintf(o, sizeof o, "%d:%02d", (v)/60, (v)%60))
        HMS(a, m); HMS(b, q); { char ab[100]; snprintf(ab, sizeof ab, "%s/%s", a, b); 
        skin_text(d, W - 143, H - 28, 90, ab, 0); }
    }
    if (eng_state() != ST_STOP) { time_parts(&neg, &m, &s); snprintf(b, sizeof b, "%c%2d:%02d", neg ? '-' : ' ', m, s); skin_text(d, W - 86, H - 15, 30, b, 0); }
    if (plm >= 0) {
        int px = plm_x(plm), k = PLM[plm].n; y = H - 30 - 18 * (k - 1);
        blit(d, px - 3, y, P, PLM[plm].bar, 111, 3, k * 18);
        for (i = 0; i < k; i++) blit(d, px, y + 18 * i, P, PLM[plm].sx + (plm_hot == i ? 23 : 0), PLM[plm].row[i], 22, 18);
    }
}
const Surf *ui_draw(int i)
{
    if (surf[i].w != win[i].w || surf[i].h != wh(i)) surf_new(&surf[i], win[i].w, wh(i));
    win[i].dirty = 0;
    if (i == W_MAIN) draw_main(&surf[i]); else if (i == W_EQ) draw_eq(&surf[i]); else if (i == W_ABOUT) about_draw(&surf[i]); else draw_pl(&surf[i]);
    return &surf[i];
}

/* ---------------------------------------------------------------- menus */
static MenuItem mi[600]; static int mn, m_sx, m_sy;
static char *skins[500]; static int nskins;
static void item(const char *t, int id, int tick) { if (mn < 600) { mi[mn].text = t; mi[mn].id = id; mi[mn++].tick = tick; } }
static void pop(void) { plat_menu(mi, mn, m_sx, m_sy); }
static void main_menu(void)
{
    mn = 0;
    item("Open files...", M_OPEN, 0); item("Open folder...", M_DIR, 0); item(NULL, 0, 0);
    item("Skins...", M_SKINS, 0); item("Equalizer", M_EQ, win[W_EQ].open); item("Playlist", M_PL, win[W_PL].open); item(NULL, 0, 0);
    item("Size 1x", M_SCALE + 1, scale == 1); item("Size 2x", M_SCALE + 2, scale == 2); item("Size 3x", M_SCALE + 3, scale == 3);
    item("Size 4x", M_SCALE + 4, scale == 4); item("Always on top", M_TOP, ontop); item(NULL, 0, 0);
    item("Shuffle", M_SHUF, shuffle); item("Repeat", M_REP, repeat); item("Show time remaining", M_TIME, remaining);
    item("Change visualiser", M_VIS, 0); item(NULL, 0, 0);
    item("About " APP_NAME, M_ABOUT, 0); item("Quit", M_QUIT, 0);
    pop();
}
static void skin_dir(const char *dir)
{
    nskins = skin_scan(dir, skins, nskins, 500);
}
static int cmpname(const void *a, const void *b) { return strcasecmp(*(char *const *)a, *(char *const *)b); }
static void skin_menu(void)
{
    static char lab[500][64]; int i;
    for (i = 0; i < nskins; i++) free(skins[i]);
    nskins = 0; plat_skindirs(skin_dir);
    if (nskins) qsort(skins, (size_t)nskins, sizeof *skins, cmpname);
    mn = 0; item("Load skin file...", M_SKIN - 1, 0); item("Built-in skin", M_SKIN - 2, !skin_path[0]); if (nskins) item(NULL, 0, 0);
    for (i = 0; i < nskins; i++) {
        const char *b = strrchr(skins[i], '/'); char *e;
#ifdef __riscos__
        { const char *q = strrchr(skins[i], '.'); if (q) b = q; }
#endif
        snprintf(lab[i], sizeof lab[i], "%s", b ? b + 1 : skins[i]);
        e = strrchr(lab[i], '.'); if (!e) e = strrchr(lab[i], '/');
        if (e && (!strcasecmp(e + 1, "wsz") || !strcasecmp(e + 1, "zip"))) *e = 0;
        item(lab[i], M_SKIN + i, !strcmp(skins[i], skin_path));
    }
    pop();
}
static void info_menu(int i)
{
    static char l[4][700];
    if (i < 0 || i >= pl_n) { say("No file selected"); return; }
    snprintf(l[0], sizeof l[0], "%s", pl_name(i)); snprintf(l[1], sizeof l[1], "Length %d:%02d", (int)pl[i].len / 60, (int)pl[i].len % 60);
    snprintf(l[3], sizeof l[3], "%.690s", pl[i].path); mn = 0; item(l[0], 0, 0); item(l[1], 0, 0);
    if (i == pl_cur && eng_kbps()) { snprintf(l[2], sizeof l[2], "%d kbps, %d kHz, %s", eng_kbps(), eng_khz(), eng_channels() > 1 ? "stereo" : "mono"); item(l[2], 0, 0); }
    item(l[3], 0, 0); pop();
}
static void preset_menu(void) { int i; mn = 0; for (i = 0; i < NPRE; i++) item(preset[i].n, M_PRESET + i, 0); pop(); }
static void apply_skin(const char *p)
{
    if (!skin_load(p)) { ui_message("Not a usable skin"); return; }
    if (p != skin_path) snprintf(skin_path, sizeof skin_path, "%s", p);
    ui_relayout();
}
static void add_menu_pick(int which, int i)
{
    int k, first = -1;
    for (k = 0; k < pl_n; k++) if (pl[k].sel) { first = k; break; }
    if (which == 0) { if (i == 0) ui_message("Streaming is not supported yet"); else plat_ask(i == 1 ? ASK_DIR : ASK_ADD); }
    if (which == 1) {
        if (i == 0) pl_remove(2);
        if (i == 1) pl_clear();
        if (i == 2) pl_remove(1);
        if (i == 3) pl_remove(0);
    }
    if (which == 2) for (k = 0; k < pl_n; k++) pl[k].sel = i == 0 ? !pl[k].sel : i == 2;
    if (which == 3) {
        if (i == 0) { mn = 0; item("Sort by title", M_SORT0, 0); item("Sort by path and name", M_SORT1, 0); item("Reverse list", M_SORT2, 0); item("Randomize list", M_SORT3, 0); pop(); }
        if (i == 1) info_menu(first >= 0 ? first : pl_cur);
        if (i == 2) { mn = 0; item("Remove missing files", M_DEAD, 0); item("Clear list", M_CLEAR, 0); item(NULL, 0, 0); item("Skins...", M_SKINS, 0); pop(); }
    }
    if (which == 4) { if (i == 0) pl_clear(); if (i == 1) plat_ask(ASK_SAVE); if (i == 2) plat_ask(ASK_LIST); }
    show_row(pl_top);
}
static void toggle_scale(void) { set_scale(scale == 1 ? 2 : 1); }
static void set_ontop(int on) { ontop = on; plat_ontop(on); dirty(W_MAIN); }
static void toggle_about(void)                      /* opens centred over the main window */
{
    int W, H, w = ABOUT_W * scale, h = ABOUT_H * scale; Win *a = &win[W_ABOUT];
    plat_screen(&W, &H);
    if (!a->open) {
        a->x = win[0].x + (win[0].w * scale - w) / 2; a->y = win[0].y + 14 * scale;
        if (a->x + w > W) a->x = W - w;
        if (a->y + h > H) a->y = H - h;
        if (a->x < 0) a->x = 0;
        if (a->y < 0) a->y = 0;
    }
    toggle_win(W_ABOUT);
}
void ui_close(int w) { if (w == W_MAIN) plat_quit(); else if (win[w].open) toggle_win(w); }
void ui_menu_pick(int id)
{
    int i;
    if (id >= M_SKIN && id < M_SKIN + nskins) { apply_skin(skins[id - M_SKIN]); return; }
    if (id >= M_PRESET && id < M_PRESET + NPRE) {
        for (i = 0; i < 11; i++) eq[i] = preset[id - M_PRESET].v[i] * 10;
        eq_on_ = 1; eq_apply(); auto_save(); return;
    }
    if (id > M_SCALE && id <= M_SCALE + 4) { set_scale(id - M_SCALE); return; }
    switch (id) {
    case M_OPEN: plat_ask(ASK_PLAY); break;
    case M_DIR: plat_ask(ASK_DIR); break;
    case M_SKINS: skin_menu(); break;
    case M_SKIN - 1: plat_ask(ASK_SKIN); break;
    case M_SKIN - 2: apply_skin(""); break;
    case M_EQ: toggle_win(W_EQ); break;
    case M_PL: toggle_win(W_PL); break;
    case M_SHUF: shuffle = !shuffle; pl_shuffle_reset(); break;
    case M_REP: repeat = !repeat; break;
    case M_TIME: remaining = !remaining; break;
    case M_VIS: vis_mode = (vis_mode + 1) % 3; break;
    case M_TOP: set_ontop(!ontop); break;
    case M_SORT0: case M_SORT1: case M_SORT2: case M_SORT3: pl_sort(id - M_SORT0); break;
    case M_DEAD: pl_remove(2); show_row(pl_top); break;
    case M_CLEAR: pl_clear(); show_row(0); break;
    case M_ABOUT: toggle_about(); break;
    case M_QUIT: plat_quit(); break;
    default: return;
    }
    dirty(W_MAIN); dirty(W_PL);
}
void ui_files(int ask, char **p, int n)
{
    int i, got = 0, first = pl_n;
    if (ask == ASK_SKIN) { if (n) apply_skin(p[0]); return; }
    if (ask == ASK_SAVE) {
        char f[PATHMAX + 8]; const char *e;
        if (!n) return;
        e = strrchr(p[0], '.');
#ifndef __riscos__
        snprintf(f, sizeof f, "%s%s", p[0], e && !strncasecmp(e, ".m3u", 4) ? "" : ".m3u8");
#else
        (void)e; snprintf(f, sizeof f, "%s", p[0]);
#endif
        ui_message(pl_save(f) ? "Playlist saved" : "Could not save playlist"); return;
    }
    if (n == 1) {                                  /* a dropped skin is a skin */
        size_t l = strlen(p[0]); const char *e = l > 4 ? p[0] + l - 4 : "";
        if (!strcasecmp(e, ".wsz") || !strcasecmp(e, "/wsz") || !strcasecmp(e, ".zip") || !strcasecmp(e, "/zip")) { apply_skin(p[0]); return; }
    }
    if (ask == ASK_PLAY || ask == ASK_LIST) { eng_stop(); pl_clear(); first = 0; pl_top = 0; }
    for (i = 0; i < n; i++) got += pl_add(p[i]);
    if (!got) ui_message("Nothing playable there");
    if (ask == ASK_PLAY && got) play_index(first);
    show_row(pl_top); all_dirty();
}

/* -------------------------------------------------------------- pointer */
typedef struct { short id, x, y, w, h; } Hit;
static const Hit hit_main[] = {
    {B_MENU,6,3,9,9},{B_MIN,244,3,9,9},{B_SHADE,254,3,9,9},{B_CLOSE,264,3,9,9},{B_PREV,16,88,23,18},{B_PLAY,39,88,23,18},
    {B_PAUSE,62,88,23,18},{B_STOP,85,88,23,18},{B_NEXT,108,88,22,18},{B_EJECT,136,89,22,16},{B_SHUF,164,89,47,15},{B_REP,211,89,28,15},
    {B_EQ,219,58,23,12},{B_PL,242,58,23,12},{B_TIME,36,26,63,13},{B_VIS,24,43,76,16},
    {B_CLUT,10,25,8,8},{B_CLUT+1,10,33,8,7},{B_CLUT+2,10,40,8,7},{B_CLUT+3,10,47,8,8},{B_CLUT+4,10,55,8,7},{0,0,0,0,0} };
static const Hit hit_mainws[] = {
    {B_MENU,6,3,9,9},{B_MIN,244,3,9,9},{B_SHADE,254,3,9,9},{B_CLOSE,264,3,9,9},{B_PREV,169,3,8,9},{B_PLAY,177,3,10,9},{B_PAUSE,187,3,10,9},
    {B_STOP,197,3,9,9},{B_NEXT,206,3,8,9},{B_EJECT,216,3,9,9},{B_TIME,125,4,30,7},{B_VIS,79,5,38,5},{0,0,0,0,0} };
static const Hit hit_eq[] = { {B_SHADE,254,3,9,9},{B_CLOSE,264,3,9,9},{B_ON,14,18,26,12},{B_AUTO,40,18,32,12},{B_PRESET,217,18,44,12},{0,0,0,0,0} };
static const Hit hit_about[] = { {B_CLOSE,ABOUT_W-16,3,13,13},{0,0,0,0,0} };
static Hit hit_pl[12];
static const Hit *hits(int w)
{
    int W = win[W_PL].w, H = win[W_PL].h, i, n = 0; static const short tx[7] = {3,12,21,31,40,49,59};
    if (w == W_MAIN) return win[w].shade ? hit_mainws : hit_main;
    if (w == W_EQ) return hit_eq;
    if (w == W_ABOUT) return hit_about;
#define A(i_, x_, y_, w_, h_) do { Hit *h = &hit_pl[n++]; h->id = i_; h->x = (short)(x_); h->y = y_; h->w = w_; h->h = h_; } while (0)
    A(B_SHADE, W - 21, 3, 9, 9); A(B_CLOSE, W - 11, 3, 9, 9);
    if (!win[W_PL].shade) for (i = 0; i < 6; i++) A(B_PREV + i, W - 150 + tx[i], (short)(H - 17), (short)(tx[i+1] - tx[i]), 10);
    A(0, 0, 0, 0, 0);
    return hit_pl;
}
static const Hit *find(int w, int x, int y)
{
    const Hit *h;
    for (h = hits(w); h->id; h++) {
        if (w == W_EQ && win[w].shade && h->id > B_CLOSE) continue;
        if (w == W_EQ && h->id == B_SHADE && !skin.eqex && !win[w].shade) continue;
        if (x >= h->x && y >= h->y && x < h->x + h->w && y < h->y + h->h) return h;
    }
    return NULL;
}
static void press(int w, int id)
{
    if (id == B_SHADE) {
        if (w == W_PL) { if (!win[w].shade) pl_fullh = win[w].h; set_height(w, !win[w].shade, pl_fullh); }
        else set_height(w, !win[w].shade, 116);
        return;
    }
    if (id == B_CLOSE) { if (w == W_MAIN) plat_quit(); else toggle_win(w); return; }
    switch (id) {
    case B_MENU: case B_CLUT: main_menu(); break;
    case B_CLUT+1: set_ontop(!ontop); break;
    case B_CLUT+2: info_menu(pl_cur); break;
    case B_CLUT+3: toggle_scale(); break;
    case B_CLUT+4: case B_VIS: vis_mode = (vis_mode + 1) % 3; break;
    case B_MIN: plat_minimise(); break;
    case B_PREV: do_step(-1); break;
    case B_PLAY: do_play(); break;
    case B_PAUSE: eng_pause(eng_state() == ST_PLAY); blink_ms = 0; break;
    case B_STOP: do_stop(); break;
    case B_NEXT: do_step(1); break;
    case B_EJECT: plat_ask(ASK_PLAY); break;
    case B_SHUF: shuffle = !shuffle; pl_shuffle_reset(); say(shuffle ? "Shuffle on" : "Shuffle off"); break;
    case B_REP: repeat = !repeat; say(repeat ? "Repeat on" : "Repeat off"); break;
    case B_EQ: toggle_win(W_EQ); break;
    case B_PL: toggle_win(W_PL); break;
    case B_TIME: remaining = !remaining; break;
    case B_ON: eq_on_ = !eq_on_; eq_apply(); break;
    case B_AUTO: eq_auto = !eq_auto; say(eq_auto ? "Auto: EQ remembered per song" : "Auto EQ off"); break;
    case B_PRESET: preset_menu(); break;
    }
    dirty(w); dirty(W_MAIN);
}
static int clampi(int v, int a, int b) { return v < a ? a : v > b ? b : v; }
static void slide(int x, int y)
{
    int W = win[W_PL].w, H = win[W_PL].h, ws = win[W_MAIN].shade, r;
    (void)W;
    switch (hold) {
    case H_VOL: set_volume(hold_win == W_EQ ? (x - 61) * 100 / 94 : (x - 107 - 7) * 100 / 51); break;
    case H_BAL: set_balance(hold_win == W_EQ ? (x - 164) * 200 / 39 - 100 : (x - 177 - 7) * 200 / 24 - 100); break;
    case H_POS: {
        char b[60]; int l = (int)eng_len(), t;
        seek_to = clampi(ws ? (x - 228) * 1000 / 13 : (x - 16 - hold_dx) * 1000 / 219, 0, 1000); t = (int)(seek_to * eng_len() / 1000);
        snprintf(b, sizeof b, "Seek to: %d:%02d/%d:%02d (%d%%)", t / 60, t % 60, l / 60, l % 60, seek_to / 10); say(b); break; }
    case H_EQ: set_eq(hold_i, 120 - (y - 38 - 5) * 240 / 51); break;
    case H_SCROLL: r = pl_n - rows(); if (r > 0) pl_top = clampi(((y - 20 - hold_dy) * r + (H - 76) / 2) / (H - 76), 0, r); dirty(W_PL); break;
    }
}
static int row_at(int y) { int i = (y - 22) / TEXT_H; return y < 22 || i >= rows() ? -1 : pl_top + i; }

void ui_mouse(int w, int ev, int x, int y, int sx, int sy, int btn, int mods, int dbl)
{
    const Hit *h; int i;
    m_sx = sx; m_sy = sy;
    if (ev == EV_DOWN && btn == 3) { main_menu(); return; }
    if (btn != 1 && ev != EV_MOVE) return;
    if (ev == EV_DOWN) {
        hold = H_NONE; hold_win = w; over = 1; dirty(w);
        if (plm >= 0) { plm = -1; dirty(W_PL); }
        if ((h = find(w, x, y)) != NULL) { hold = H_BTN; hold_i = h->id; return; }
        if (w == W_MAIN && !win[w].shade) {
            if (y >= 57 && y < 70 && x >= 107 && x < 175) { hold = H_VOL; slide(x, y); return; }
            if (y >= 57 && y < 70 && x >= 177 && x < 215) { hold = H_BAL; slide(x, y); return; }
            if (y >= 72 && y < 82 && x >= 16 && x < 264) {
                if (eng_state() != ST_STOP && eng_len() > 0) {
                    int t = 16 + pos_px(219); hold_dx = x >= t && x < t + 29 ? x - t : 14; hold = H_POS; slide(x, y);
                }
                return;
            }
        }
        if (w == W_MAIN && win[w].shade && x >= 226 && x < 243) { if (eng_state() != ST_STOP && eng_len() > 0) { hold = H_POS; slide(x, y); } return; }
        if (w == W_EQ && win[w].shade && skin.eqex) {
            if (x >= 61 && x < 158) { hold = H_VOL; slide(x, y); return; }
            if (x >= 164 && x < 207) { hold = H_BAL; slide(x, y); return; }
        }
        if (w == W_EQ && !win[w].shade && y >= 38 && y < 101)
            for (i = 0; i < 11; i++) { int px = i ? 60 + 18 * i : 21; if (x >= px && x < px + 14) { hold = H_EQ; hold_i = i; slide(x, y); return; } }
        if (w == W_PL && !win[w].shade) {
            int W = win[w].w, H = win[w].h;
            if (x >= W - 20 && y >= H - 20) { hold = H_SIZE; drag_mx = sx; drag_my = sy; hold_dx = W; hold_dy = H; return; }
            for (i = 0; i < 5; i++) if (y >= H - 30 && y < H - 12 && x >= plm_x(i) && x < plm_x(i) + 22) { hold = H_PLMENU; plm = i; plm_hot = PLM[i].n - 1; return; }
            if (x >= W - 15 && x < W - 7 && y >= 20 && y < H - 38) {
                int t = 20 + (pl_n > rows() ? pl_top * (H - 76) / (pl_n - rows()) : 0);
                hold = H_SCROLL; hold_dy = y >= t && y < t + 18 ? y - t : 9; slide(x, y); return;
            }
            if (x >= 12 && x < W - 20 && y >= 20 && y < H - 38) {
                int r = row_at(y);
                if (r >= pl_n || r < 0) { if (!(mods & MOD_CTRL)) for (i = 0; i < pl_n; i++) pl[i].sel = 0; return; }
                if (dbl) { play_index(r); return; }
                if (mods & MOD_SHIFT) { int a = pl_anchor < r ? pl_anchor : r, b = pl_anchor < r ? r : pl_anchor; for (i = 0; i < pl_n; i++) pl[i].sel = i >= a && i <= b; }
                else if (mods & MOD_CTRL) { pl[r].sel ^= 1; pl_anchor = r; }
                else { if (!pl[r].sel) for (i = 0; i < pl_n; i++) pl[i].sel = i == r; pl_anchor = r; }
                hold = H_PLDRAG; hold_i = r; hold_dx = 0; return;
            }
        }
        if (dbl && y < 14 && w != W_ABOUT) { press(w, B_SHADE); return; }
        hold = H_MOVE; drag_mx = sx; drag_my = sy;
        if (w == W_MAIN) attached(w, drag_set); else { memset(drag_set, 0, sizeof drag_set); drag_set[w] = 1; }
        for (i = 0; i < W_COUNT; i++) { drag_x[i] = win[i].x; drag_y[i] = win[i].y; }
        return;
    }
    if (ev == EV_MOVE) {
        if (hold == H_BTN) { int o; h = find(hold_win, x, y); o = w == hold_win && h && h->id == hold_i; if (o != over) { over = o; dirty(hold_win); } }
        else if (hold == H_MOVE) drag_windows(sx, sy);
        else if (hold == H_SIZE) {
            int nw = 275 + clampi((hold_dx - 275 + (sx - drag_mx) / scale + 12) / 25, 0, 60) * 25;
            int nh = 116 + clampi((hold_dy - 116 + (sy - drag_my) / scale + 14) / 29, 0, 50) * 29;
            if (nw != win[W_PL].w || nh != win[W_PL].h) { win[W_PL].w = nw; pl_fullh = nh; set_height(W_PL, 0, nh); show_row(pl_top); }
        } else if (hold == H_PLMENU) {
            int k = PLM[plm].n, r = (y - (win[W_PL].h - 30 - 18 * (k - 1)));
            r = r < 0 || x < plm_x(plm) || x >= plm_x(plm) + 22 ? -1 : r / 18 < k ? r / 18 : -1;
            if (r != plm_hot) { plm_hot = r; dirty(W_PL); }
        } else if (hold == H_PLDRAG) {
            int r = pl_top + (y - 22) / TEXT_H;
            r = clampi(r, 0, pl_n - 1);
            while (r != hold_i) { int d = r > hold_i ? 1 : -1; pl_move(d); hold_i += d; hold_dx = 1; }
            if (hold_dx) show_row(hold_i);
        } else if (hold) slide(x, y);
        return;
    }
    /* button released */
    i = hold; hold = H_NONE; dirty(w); dirty(W_MAIN);
    if (i == H_BTN && over) press(hold_win, hold_i);
    if (i == H_POS) { eng_seek(seek_to * eng_len() / 1000); msg_ms = 0; }
    if (i == H_EQ) auto_save();
    if (i == H_PLDRAG && !hold_dx && !(mods & (MOD_CTRL | MOD_SHIFT))) for (i = 0; i < pl_n; i++) pl[i].sel = i == hold_i;
    if (plm >= 0) { int m = plm, r = plm_hot; plm = -1; dirty(W_PL); if (r >= 0) add_menu_pick(m, r); }
}
void ui_wheel(int w, int dir)
{
    if (w == W_PL && !win[w].shade) { int m = pl_n - rows(); pl_top = clampi(pl_top - dir * 3, 0, m < 0 ? 0 : m); dirty(W_PL); }
    else set_volume(volume + dir * 4);
}
void ui_focus(int w) { if (w != focus) { focus = w; all_dirty(); } }

static void key_row(int d, int mods)
{
    int i, r = -1;
    for (i = 0; i < pl_n; i++) if (pl[i].sel && (r < 0 || d > 0)) r = i;
    r = r < 0 ? (pl_cur < 0 ? 0 : pl_cur) : clampi(r + d, 0, pl_n - 1);
    if (!(mods & MOD_SHIFT)) for (i = 0; i < pl_n; i++) pl[i].sel = 0;
    if (pl_n) { pl[r].sel = 1; pl_anchor = r; show_row(r); }
}
void ui_key(int k, int mods)
{
    int i;
    if (k < 128) k = tolower(k);
    if (mods & MOD_CTRL) {
        if (k == 'd') toggle_scale();
        if (k == 'a') { for (i = 0; i < pl_n; i++) pl[i].sel = 1; dirty(W_PL); }
        if (k == 't') { remaining = !remaining; dirty(W_MAIN); }
        if (k == 'q') plat_quit();
        return;
    }
    if (mods & MOD_ALT) { if (k == 'g') toggle_win(W_EQ); if (k == 'e') toggle_win(W_PL); if (k == 's') skin_menu(); return; }
    if (focus == W_ABOUT && k == K_ESC) { toggle_win(W_ABOUT); return; }
    if (focus == W_PL) switch (k) {
        case K_UP: key_row(-1, mods); return;
        case K_DOWN: key_row(1, mods); return;
        case K_PGUP: key_row(-rows(), mods); return;
        case K_PGDN: key_row(rows(), mods); return;
        case K_HOME: key_row(-pl_n, mods); return;
        case K_END: key_row(pl_n, mods); return;
        case K_DEL: pl_remove(0); show_row(pl_top); return;
        case K_ENTER: for (i = 0; i < pl_n; i++) if (pl[i].sel) { play_index(i); break; } return;
    }
    switch (k) {
    case 'z': press(W_MAIN, B_PREV); break;
    case 'x': case K_ENTER: press(W_MAIN, B_PLAY); break;
    case 'c': case ' ': press(W_MAIN, B_PAUSE); break;
    case 'v': press(W_MAIN, B_STOP); break;
    case 'b': press(W_MAIN, B_NEXT); break;
    case 'l': plat_ask(ASK_PLAY); break;
    case 's': press(W_MAIN, B_SHUF); break;
    case 'r': press(W_MAIN, B_REP); break;
    case K_UP: set_volume(volume + 2); break;
    case K_DOWN: set_volume(volume - 2); break;
    case K_LEFT: case K_RIGHT: if (eng_state() != ST_STOP) eng_seek(eng_pos() + (k == K_LEFT ? -5 : 5)); break;
    }
}

/* ---------------------------------------------------------------- clock */
void ui_tick(unsigned ms)
{
    static int last_t = -1; int st = eng_state(), i, t;
    if (st == ST_PLAY && eng_finished()) {
        if ((i = pl_step(1, shuffle, repeat)) >= 0) play_index(i); else do_stop();
        st = eng_state();
    }
    if (msg_ms > 0) { if (hold == H_NONE || hold == H_BTN) msg_ms -= (int)ms; if (msg_ms <= 0) dirty(W_MAIN); }
    if (title[0] && skin_len(title) * 5 > 155) {
        scroll_ms += (int)ms; while (scroll_ms >= 40) { scroll_ms -= 40; scroll_px++; dirty(W_MAIN); }
    }
    if (st == ST_PLAY) {
        float v[19]; vis_ms += (int)ms;
        if (vis_mode == 0) {
            float k = ms / 1000.f; eng_spectrum(v, 19);
            for (i = 0; i < 19; i++) {
                bar[i] -= 2.2f * k; if (v[i] > bar[i]) bar[i] = v[i];
                peak_v[i] += 1.1f * k; peak[i] -= peak_v[i] * k; if (peak[i] < 0) peak[i] = 0;
                if (bar[i] < 0) bar[i] = 0;
                if (bar[i] > peak[i]) { peak[i] = bar[i]; peak_v[i] = 0; }
            }
        }
        if (vis_mode != 2) dirty(W_MAIN);
    } else if (st == ST_PAUSE) { blink_ms = (blink_ms + (int)ms) % 2000; dirty(W_MAIN); }
    else memset(peak, 0, sizeof peak), memset(bar, 0, sizeof bar);
    if (win[W_ABOUT].open) {
        static unsigned acc; acc += ms;
        if (acc >= ABOUT_MS) { about_tick(acc / 1000.f, st == ST_PLAY); acc = 0; dirty(W_ABOUT); }
    }
    t = (int)eng_pos(); if (t != last_t) { last_t = t; dirty(W_MAIN); dirty(W_PL); }
#ifdef __riscos__
    i = hold ? 0 : pl_probe_some(1);
#else
    i = hold ? 0 : pl_probe_some(4);
#endif
    if (i) dirty(W_PL);
}

/* ------------------------------------------------------------- settings */
#ifdef __riscos__
#define PLFILE "playlist/m3u8"
#else
#define PLFILE "playlist.m3u8"
#endif
static const char *cfg(const char *n) { static char f[PATHMAX]; snprintf(f, sizeof f, "%s%s", plat_config(), n); return f; }
static struct { const char *k; int *v, lo, hi; } opt[] = {
    {"scale",&scale,0,4},{"volume",&volume,0,100},{"balance",&balance,-100,100},{"shuffle",&shuffle,0,1},{"repeat",&repeat,0,1},
    {"remaining",&remaining,0,1},{"visualiser",&vis_mode,0,2},{"ontop",&ontop,0,1},{"eq_on",&eq_on_,0,1},{"eq_auto",&eq_auto,0,1},{"current",&pl_cur,-1,1<<30},
    {"main_x",&win[0].x,-9999,99999},{"main_y",&win[0].y,-9999,99999},{"main_shade",&win[0].shade,0,1},
    {"eq_x",&win[1].x,-9999,99999},{"eq_y",&win[1].y,-9999,99999},{"eq_open",&win[1].open,0,1},{"eq_shade",&win[1].shade,0,1},
    {"pl_x",&win[2].x,-9999,99999},{"pl_y",&win[2].y,-9999,99999},{"pl_open",&win[2].open,0,1},{"pl_shade",&win[2].shade,0,1},
    {"pl_w",&win[2].w,275,2000},{"pl_h",&pl_fullh,116,2000} };
#define NOPT ((int)(sizeof opt / sizeof opt[0]))

void ui_init(void)
{
    FILE *f = fopen(cfg("config"), "r"); char l[PATHMAX + 64]; int i, W, H, cur;
    if (f) {
        while (fgets(l, sizeof l, f)) {
            char *e = strchr(l, '='); int v;
            l[strcspn(l, "\r\n")] = 0; if (!e) continue;
            *e++ = 0; v = atoi(e);
            for (i = 0; i < NOPT; i++) if (!strcmp(l, opt[i].k)) *opt[i].v = clampi(v, opt[i].lo, opt[i].hi);
            if (!strcmp(l, "skin")) snprintf(skin_path, sizeof skin_path, "%s", e);
            if (!strcmp(l, "eq")) { char *q = e; for (i = 0; i < 11; i++) eq[i] = clampi((int)strtol(q, &q, 10), -120, 120); }
        }
        fclose(f);
    }
    plat_screen(&W, &H);
    if (!scale) { int k = scale = H >= 2000 ? 3 : H >= 1400 ? 2 : 1; for (i = 0; i < W_COUNT; i++) win[i].y = 60 + (win[i].y - 60) * k; }
    win[W_PL].w = 275 + (win[W_PL].w - 275) / 25 * 25; pl_fullh = 116 + (pl_fullh - 116) / 29 * 29; win[W_PL].h = pl_fullh;
    for (i = 0; i < W_COUNT; i++) {                /* never open off screen */
        win[i].x = clampi(win[i].x, 40 - win[i].w * scale, W - 40); win[i].y = clampi(win[i].y, 0, H - 14 * scale);
    }
    if (!skin_load(skin_path)) { skin_path[0] = 0; skin_load(NULL); ui_message("Saved skin is missing"); }
    cur = pl_cur; pl_cur = -1; pl_add(cfg(PLFILE)); if (cur < pl_n) pl_cur = cur;
    eng_volume(volume, balance); eng_eq(eq_on_, eq);
    if (ontop) plat_ontop(1);
    if (pl_cur >= 0) show_row(pl_cur);
}
void ui_shutdown(void)
{
    FILE *f = fopen(cfg("config"), "w"); int i;
    if (!win[W_PL].shade) pl_fullh = win[W_PL].h;
    if (f) {
        for (i = 0; i < NOPT; i++) fprintf(f, "%s=%d\n", opt[i].k, *opt[i].v);
        fprintf(f, "skin=%s\neq=", skin_path); for (i = 0; i < 11; i++) fprintf(f, "%d ", eq[i]);
        fputc('\n', f); fclose(f);
    }
    pl_save(cfg(PLFILE));
    eng_close();
}
