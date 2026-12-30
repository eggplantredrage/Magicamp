/* RISC OS front end: Wimp windows drawn as 32bpp sprites, sound through
 * UnixLib's /dev/dsp (needs the DRenderer module, see !Run).
 *
 * The desktop is co-operatively multitasked, so there is no audio thread:
 * every null poll tops the device up to LEAD_CS centiseconds ahead, timed
 * against the monotonic clock. A task that hogs the machine for longer than
 * that will make the sound break up. */
#include "magicamp.h"
#include <kernel.h>
#include <swis.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/soundcard.h>
#include <sys/stat.h>
#include <unistd.h>
#include <time.h>

#define TASK 0x4B534154
#define LEAD_CS 30
static int task, quit, wnd[W_COUNT], shown[W_COUNT], wx[W_COUNT], wy[W_COUNT], ww[W_COUNT], wh_[W_COUNT], bar_icon;
static int xeig = 1, yeig = 1, scrw, scrh, l2bpp = 5, dirty_all, pressed, press_win = -1, have_focus = -1;
static int *spr[W_COUNT], sprw[W_COUNT], sprh[W_COUNT]; static void *trans;
static int menu_ids[600], menu_n, menu_kind; static int *menu_blk; static char *menu_txt;
enum { MENU_UI, MENU_BAR };
static int ask_what = -1;                          /* a menu asked for a file: next drop answers */

static _kernel_oserror *swi(int n, _kernel_swi_regs *r) { return _kernel_swi(n, r, r); }
void plat_lock(void) {}                            /* single threaded */
void plat_unlock(void) {}
void plat_quit(void) { quit = 1; }
static int now_cs(void) { _kernel_swi_regs r; swi(OS_ReadMonotonicTime, &r); return r.r[0]; }

/* UI coordinates are real pixels with y down; the Wimp uses OS units, y up */
static int to_ox(int x) { return x << xeig; }
static int to_oy(int y) { return (scrh - y) << yeig; }
static void read_mode(void)
{
    int v[6] = {4, 5, 9, 11, 12, -1}, o[5]; _kernel_swi_regs r;
    r.r[0] = (int)v; r.r[1] = (int)o; swi(OS_ReadVduVariables, &r);
    xeig = o[0]; yeig = o[1]; l2bpp = o[2]; scrw = o[3] + 1; scrh = o[4] + 1;
}
void plat_screen(int *w, int *h) { *w = scrw; *h = scrh; }

/* ------------------------------------------------------------- sprites */
/* sprite area with one 32bpp sprite: 16-byte area header, 44-byte sprite header */
static void sprite_for(int i, int w, int h)
{
    int bytes = w * h * 4, *a, *s; if (spr[i] && sprw[i] == w && sprh[i] == h) return;
    free(spr[i]); a = spr[i] = calloc((size_t)(16 + 44 + bytes), 1); if (!a) abort();
    a[0] = 60 + bytes; a[1] = 1; a[2] = 16; a[3] = 60 + bytes;
    s = a + 4; s[0] = 44 + bytes; memcpy(&s[1], "magicamp", 8);
    s[4] = w - 1; s[5] = h - 1; s[6] = 0; s[7] = 31; s[8] = 44; s[9] = 44;
    s[10] = (int)(6u << 27 | 90 << 14 | 90 << 1 | 1);      /* 32bpp, 90 dpi */
    sprw[i] = w; sprh[i] = h; free(trans); trans = NULL;
}
static void update_sprite(int i)
{
    const Surf *s = ui_draw(i); uint32_t *o; int n = s->w * s->h, k;
    sprite_for(i, s->w, s->h); o = (uint32_t *)(spr[i] + 15);
    for (k = 0; k < n; k++) { uint32_t c = s->px[k]; o[k] = (c >> 16 & 255) | (c & 0xFF00) | (c & 255) << 16; }
}
static void make_trans(int i)
{
    _kernel_swi_regs r; if (trans || l2bpp >= 4) return;   /* only for 256 colours and fewer */
    r.r[0] = (int)spr[i]; r.r[1] = (int)(spr[i] + 4); r.r[2] = -1; r.r[3] = -1; r.r[4] = 0; r.r[5] = 1 | 2 | 16; r.r[6] = r.r[7] = 0;
    if (swi(ColourTrans_GenerateTable, &r) || !r.r[4]) return;
    trans = malloc((size_t)r.r[4]); if (!trans) return;
    r.r[0] = (int)spr[i]; r.r[1] = (int)(spr[i] + 4); r.r[2] = -1; r.r[3] = -1; r.r[4] = (int)trans; r.r[5] = 1 | 2 | 16; r.r[6] = r.r[7] = 0;
    swi(ColourTrans_GenerateTable, &r);
}
static void plot(int i, const int *b)              /* b: Wimp redraw block; +1 minx, +2 miny */
{
    int k = ui_scale(), sc[4]; _kernel_swi_regs r;
    if (!spr[i]) return;
    make_trans(i); sc[0] = sc[1] = k; sc[2] = sc[3] = 1;   /* one sprite pixel = k screen pixels */
    r.r[0] = 512 + 52; r.r[1] = (int)spr[i]; r.r[2] = (int)(spr[i] + 4); r.r[3] = b[1]; r.r[4] = b[2];
    r.r[5] = trans ? 32 : 0; r.r[6] = (int)sc; r.r[7] = (int)trans; swi(OS_SpriteOp, &r);
}
static int which(int h) { int i; for (i = 0; i < W_COUNT; i++) if (wnd[i] == h) return i; return -1; }
static void redraw(int *b)
{
    _kernel_swi_regs r; int i = which(b[0]); r.r[1] = (int)b; swi(Wimp_RedrawWindow, &r);
    while (r.r[0]) { if (i >= 0) plot(i, b); r.r[1] = (int)b; swi(Wimp_GetRectangle, &r); }
}
static void update_now(int i)
{
    int b[11]; _kernel_swi_regs r; if (!shown[i]) return;
    update_sprite(i);
    b[0] = wnd[i]; b[1] = 0; b[2] = -(wh_[i] << yeig); b[3] = ww[i] << xeig; b[4] = 0;
    r.r[1] = (int)b; if (swi(Wimp_UpdateWindow, &r)) return;
    while (r.r[0]) { plot(i, b); r.r[1] = (int)b; swi(Wimp_GetRectangle, &r); }
}

/* ------------------------------------------------------------- windows */
static void create_window(int i)
{
    int b[22]; _kernel_swi_regs r; memset(b, 0, sizeof b);
    b[0] = 0; b[1] = 0; b[2] = 550; b[3] = 232; b[6] = -1;
    b[7] = (int)(1u << 31 | 1 << 6 | 1 << 9);              /* new flags, off screen allowed, scroll events, no furniture */
    b[8] = 7 | 2 << 8 | 7 << 16 | (int)(255u << 24);       /* title colours unused, no background fill */
    b[9] = 3 | 1 << 8 | 12 << 16 | 2 << 24;                /* 2: extended scroll requests, for the wheel */
    b[10] = 0; b[11] = -20000; b[12] = 20000; b[13] = 0;   /* work area */
    b[14] = 0; b[15] = 10 << 12;                           /* button type 10: click/drag/double */
    b[16] = 1; b[17] = 1 | 1 << 16; b[18] = b[19] = b[20] = 0; b[21] = 0;
    r.r[1] = (int)b; if (!swi(Wimp_CreateWindow, &r)) wnd[i] = r.r[0];
}
static void open_at(int i, int behind)
{
    int b[8]; _kernel_swi_regs r;
    b[0] = wnd[i]; b[1] = to_ox(wx[i]); b[4] = to_oy(wy[i]); b[3] = b[1] + (ww[i] << xeig); b[2] = b[4] - (wh_[i] << yeig);
    b[5] = b[6] = 0; b[7] = behind; r.r[1] = (int)b; swi(Wimp_OpenWindow, &r);
}
static int behind_of(int i) { int b[9]; _kernel_swi_regs r; b[0] = wnd[i]; r.r[1] = (int)b; swi(Wimp_GetWindowState, &r); return b[7]; }
static void set_focus(int i)
{ _kernel_swi_regs r; r.r[0] = wnd[i]; r.r[1] = -1; r.r[2] = r.r[3] = 0; r.r[4] = 1 << 25; r.r[5] = 0; swi(Wimp_SetCaretPosition, &r); }
void plat_move(int i, int x, int y, int w, int h, int visible)
{
    _kernel_swi_regs r; int b[1], size = w != ww[i] || h != wh_[i];
    wx[i] = x; wy[i] = y; ww[i] = w; wh_[i] = h;
    if (!visible) { if (shown[i]) { b[0] = wnd[i]; r.r[1] = (int)b; swi(Wimp_CloseWindow, &r); } shown[i] = 0; return; }
    if (size || !shown[i]) update_sprite(i);
    {   int was = shown[i];
        open_at(i, was ? behind_of(i) : -1); shown[i] = 1;
        if (!was && i == W_ABOUT) set_focus(i); }          /* so that Escape closes it */
}
void plat_shape(int i, const unsigned char *m, int w, int h) { (void)i; (void)m; (void)w; (void)h; }  /* Wimp windows are rectangles */
static void to_front(void) { int i; for (i = W_COUNT - 1; i >= 0; i--) if (shown[i]) open_at(i, -1); }
void plat_ontop(int on) { if (on) to_front(); }
static void hide_all(void)
{ int i; _kernel_swi_regs r; for (i = 0; i < W_COUNT; i++) if (shown[i]) { int b = wnd[i]; r.r[1] = (int)&b; swi(Wimp_CloseWindow, &r); shown[i] = 0; } }
void plat_minimise(void) { hide_all(); }           /* click the icon bar icon to come back */

/* --------------------------------------------------------------- menus */
static void latin1(char *o, int cap, const char *s)
{ int n = 0; while (*s && n < cap - 1) { unsigned c = utf8_next(&s); o[n++] = (char)(c < 256 ? c : c == 0x2019 ? '\'' : '?'); } o[n] = 0; }
static void open_menu(const char *title, const MenuItem *it, int n, int kind, int ox, int oy)
{
    int i, k, w = 0, lines = 0; int *b; _kernel_swi_regs r;
    if (n > 600) n = 600;
    r.r[1] = -1; swi(Wimp_CreateMenu, &r);         /* the old block must not be on screen */
    free(menu_blk); free(menu_txt); menu_blk = calloc((size_t)(7 + 6 * n), 4); menu_txt = calloc((size_t)n + 1, 128);
    if (!menu_blk || !menu_txt) { free(menu_blk); free(menu_txt); menu_blk = NULL; menu_txt = NULL; return; }
    b = menu_blk + 7; menu_n = 0; menu_kind = kind;
    for (i = 0; i < n; i++) {
        char *t = menu_txt + menu_n * 128;
        if (!it[i].text) { if (menu_n) { b[(menu_n - 1) * 6] |= 2; lines++; } continue; }
        latin1(t, 64, it[i].text); k = (int)strlen(t); if (k > w) w = k;
        menu_ids[menu_n] = it[i].id;
        b[menu_n*6] = it[i].tick ? 1 : 0; b[menu_n*6+1] = -1;
        b[menu_n*6+2] = (int)(0x07000121u | (it[i].id ? 0u : 1u << 22));   /* text, filled, indirected; info lines shaded */
        b[menu_n*6+3] = (int)t; b[menu_n*6+4] = -1; b[menu_n*6+5] = k + 1; menu_n++;
    }
    if (!menu_n) return;
    b[(menu_n - 1) * 6] = (b[(menu_n - 1) * 6] & ~2) | 0x80;
    strncpy((char *)menu_blk, title, 12);
    ((char *)menu_blk)[12] = 7; ((char *)menu_blk)[13] = 2; ((char *)menu_blk)[14] = 7; ((char *)menu_blk)[15] = 0;
    menu_blk[4] = w * 16 + 32; menu_blk[5] = 44; menu_blk[6] = 0;
    r.r[1] = (int)menu_blk; r.r[2] = ox - 64; r.r[3] = kind == MENU_BAR ? 96 + 44 * menu_n + 24 * lines : oy; swi(Wimp_CreateMenu, &r);
}
void plat_menu(const MenuItem *it, int n, int sx, int sy) { open_menu(APP_NAME, it, n, MENU_UI, to_ox(sx), to_oy(sy)); }
static void bar_menu(int x)
{
    MenuItem m[3] = {{"Show windows", 1, 0}, {"Play/pause", 2, 0}, {"Quit", 3, 0}};
    open_menu(APP_NAME, m, 3, MENU_BAR, x, 0);
}
/* RISC OS has no file selector: files are dragged in from the Filer */
void plat_ask(int what)
{
    static const char *t[] = {"Drag files here to play", "Drag files to the playlist", "Drag a folder here", "Drag a skin here", "", "Drag a playlist here"};
    if (what == ASK_SAVE) { char *p = (char *)"<Choices$Write>.MagicAmp.Saved"; ui_files(ASK_SAVE, &p, 1); return; }
    ask_what = what; ui_message(t[what]);
}

/* --------------------------------------------------------------- sound */
static int dsp = -1, dsp_fail, t0; static double sent;     /* frames written since t0 */
static void audio_close(void) { if (dsp >= 0) close(dsp); dsp = -1; }
static void audio_pump(void)
{
    static int16_t buf[1024 * 2]; static int idle; int n, t = now_cs();
    if (eng_state() != ST_PLAY) { sent = 0; if (dsp >= 0 && ++idle > 100) audio_close(); return; }
    idle = 0;
    if (dsp < 0 && !dsp_fail) {
        int frag = 8 << 16 | 13, fmt = AFMT_S16_LE, ch = 2, rate = OUT_RATE;       /* 8 x 8K */
        if ((dsp = open("/dev/dsp", O_WRONLY)) < 0) { dsp_fail = 1; ui_message("No sound - is DRenderer loaded?"); }
        else { ioctl(dsp, SNDCTL_DSP_SETFRAGMENT, &frag); ioctl(dsp, SNDCTL_DSP_SETFMT, &fmt); ioctl(dsp, SNDCTL_DSP_CHANNELS, &ch); ioctl(dsp, SNDCTL_DSP_SPEED, &rate); }
        sent = 0;
    }
    if (sent == 0) t0 = t;
    if (sent < (t - t0) * (OUT_RATE / 100.0)) { t0 = t; sent = 0; }                /* we fell behind: start again */
    for (n = 0; n < 24 && sent < (t - t0 + LEAD_CS) * (OUT_RATE / 100.0); n++) {
        eng_render(buf, 1024); sent += 1024;
        if (dsp >= 0 && write(dsp, buf, sizeof buf) < 0) { audio_close(); break; }
    }
    eng_latency((int)(sent - (t - t0) * (OUT_RATE / 100.0)));
}

/* ------------------------------------------------------------- folders */
const char *plat_config(void) { return "<Choices$Write>.MagicAmp."; }
void plat_skindirs(void (*cb)(const char *)) { cb("<MagicAmp$Dir>.Skins"); cb("<Choices$Write>.MagicAmp.Skins"); }

/* -------------------------------------------------------------- events */
static int mods(void)
{
    int m = 0; _kernel_swi_regs r; static const int k[3] = {0, 1, 2}; int i;       /* shift, ctrl, alt */
    for (i = 0; i < 3; i++) { r.r[0] = 121; r.r[1] = k[i] ^ 0x80; swi(OS_Byte, &r); if (r.r[1] == 0xFF) m |= 1 << i; }
    return m;
}
static void pointer(int *x, int *y, int *btn)
{ int b[5]; _kernel_swi_regs r; r.r[1] = (int)b; swi(Wimp_GetPointerInfo, &r); *x = b[0] >> xeig; *y = scrh - 1 - (b[1] >> yeig); *btn = b[2]; }
static int sdiv(int v, int k) { return v < 0 ? -((-v + k - 1) / k) : v / k; }
static void track(void)                            /* follow the mouse while a button is held */
{
    static int lx, ly; int x, y, b, i = press_win, k = ui_scale();
    if (i < 0) return;
    pointer(&x, &y, &b);
    if (x != lx || y != ly || !(b & 5)) { ui_mouse(i, EV_MOVE, sdiv(x - wx[i], k), sdiv(y - wy[i], k), x, y, 1, mods(), 0); lx = x; ly = y; }
    if (!(b & 5)) { press_win = -1; pressed = 0; pointer(&x, &y, &b); ui_mouse(i, EV_UP, sdiv(x - wx[i], k), sdiv(y - wy[i], k), x, y, 1, mods(), 0); }
}
static void click(const int *b)
{
    int i = which(b[3]), x, y, k = ui_scale(), btn = b[2]; static int ct, cw = -1, cx, cy; int t, dbl;
    if (b[3] == -2) { if (btn == 2) bar_menu(b[0]); else { ui_relayout(); to_front(); set_focus(W_MAIN); } return; }
    if (i < 0) return;
    x = b[0] >> xeig; y = scrh - 1 - (b[1] >> yeig);
    if (btn == 2) { ui_mouse(i, EV_DOWN, (x - wx[i]) / k, (y - wy[i]) / k, x, y, 3, 0, 0); return; }
    if (pressed || !(btn & 0x505)) return;         /* later drag/double codes of one press */
    t = now_cs(); dbl = cw == i && t - ct < 50 && abs(x - cx) < 5 && abs(y - cy) < 5; ct = dbl ? 0 : t; cw = i; cx = x; cy = y;
    if (have_focus != i) set_focus(i);
    if (btn & 0x404) open_at(i, -1);               /* Select raises, Adjust does not */
    pressed = 1; press_win = i; ui_mouse(i, EV_DOWN, (x - wx[i]) / k, (y - wy[i]) / k, x, y, 1, mods(), dbl);
}
static void key(int c)
{
    static const short m[][2] = {{0x18C,K_LEFT},{0x18D,K_RIGHT},{0x18E,K_DOWN},{0x18F,K_UP},{0x19E,K_PGDN},{0x19F,K_PGUP},{0x1E,K_HOME},{0x18B,K_END},{0x7F,K_DEL},{13,K_ENTER},{0x1B,K_ESC},{0,0}};
    int i, md = mods(); _kernel_swi_regs r;
    for (i = 0; m[i][0]; i++) if (m[i][0] == c) { ui_key(m[i][1], md); return; }
    if (c >= 0x20 && c < 0x7F) { ui_key(c, md & ~MOD_CTRL); return; }
    if (c >= 1 && c < 27 && (md & MOD_CTRL)) { ui_key('a' + c - 1, MOD_CTRL); return; }
    r.r[0] = c; swi(Wimp_ProcessKey, &r);          /* not ours: F12 and friends */
}
static void message(int *b)
{
    _kernel_swi_regs r;
    switch (b[4]) {
    case 0: quit = 1; break;
    case 3: case 5: {                              /* DataLoad: dropped here; DataOpen: double-clicked */
        char name[PATHMAX], *p = name; int i = which(b[5]), what, type = b[10];
        if (b[4] == 5 && type != 0x1AD) break;     /* only claim MP3 double-clicks */
        snprintf(name, sizeof name, "%.211s", (char *)&b[11]);
        b[3] = b[2]; b[4] = 4; r.r[0] = 17; r.r[1] = (int)b; r.r[2] = b[1]; r.r[3] = 0; swi(Wimp_SendMessage, &r);
        what = i == W_PL ? ASK_ADD : ASK_PLAY; if (ask_what >= 0) what = ask_what == ASK_DIR ? ASK_ADD : ask_what;
        ask_what = -1; ui_files(what, &p, 1); break; }
    case 0x400C1: read_mode(); free(trans); trans = NULL; dirty_all = 1; break;
    case 9: free(trans); trans = NULL; dirty_all = 1; break;
    }
}
static void menu_pick(const int *b)
{
    int i = b[0], id;
    if (i < 0 || i >= menu_n) return;
    id = menu_ids[i];
    if (menu_kind == MENU_UI) ui_menu_pick(id);
    else if (id == 1) { ui_relayout(); to_front(); }
    else if (id == 2) { if (eng_state() == ST_STOP) ui_key('x', 0); else ui_key('c', 0); }
    else if (id == 3) quit = 1;
}
static void bar(void)
{
    int b[9]; _kernel_swi_regs r; memset(b, 0, sizeof b);
    b[0] = -1; b[1] = 0; b[2] = 0; b[3] = 68; b[4] = 68; b[5] = 0x1700301A;        /* sprite, centred, click */
    strncpy((char *)&b[6], "!magicamp", 12); r.r[1] = (int)b; if (!swi(Wimp_CreateIcon, &r)) bar_icon = r.r[0];
}

int main(int argc, char **argv)
{
    static int b[64], msgs[] = {3, 5, 8, 9, 0x400C1, 0}; _kernel_swi_regs r; _kernel_oserror *e; int i, last, t;
    r.r[0] = 380; r.r[1] = TASK; r.r[2] = (int)APP_NAME; r.r[3] = (int)msgs;
    if ((e = swi(Wimp_Initialise, &r)) != NULL) { fprintf(stderr, "MagicAmp: %s\n", e->errmess); return 1; }
    task = r.r[1]; srand((unsigned)time(NULL)); read_mode(); bar();
    _kernel_oscli("CDir <Choices$Write>.MagicAmp");
    for (i = 0; i < W_COUNT; i++) create_window(i);
    eng_init(); ui_init(); ui_relayout();
    for (i = 1; i < argc; i++) ui_files(i == 1 ? ASK_PLAY : ASK_ADD, &argv[i], 1);
    last = now_cs();
    while (!quit) {
        r.r[0] = 1 << 4 | 1 << 5; r.r[1] = (int)b; r.r[3] = 0;                     /* no pointer enter/leave */
        t = now_cs();
        if (press_win >= 0 || eng_state() == ST_PLAY) { r.r[2] = t + 2; swi(Wimp_PollIdle, &r); }
        else { r.r[2] = t + 5; swi(Wimp_PollIdle, &r); }
        switch (r.r[0]) {
        case 0: break;
        case 1: redraw(b); break;
        case 2: if ((i = which(b[0])) >= 0) open_at(i, b[7]); else { r.r[1] = (int)b; swi(Wimp_OpenWindow, &r); } break;
        case 3: if ((i = which(b[0])) >= 0) hide_all(); break;
        case 6: click(b); break;
        case 8: key(b[6]); break;
        case 9: menu_pick(b); break;
        case 10: if ((i = which(b[0])) >= 0 && b[9]) ui_wheel(i, b[9] > 0 ? 1 : -1); break;
        case 11: if (which(b[0]) >= 0) { have_focus = -1; ui_focus(-1); } break;
        case 12: if ((i = which(b[0])) >= 0) { have_focus = i; ui_focus(i); } break;
        case 17: case 18: message(b); break;
        }
        audio_pump(); track();
        t = now_cs();
        if (t - last >= 3) { ui_tick((unsigned)(t - last > 50 ? 500 : (t - last) * 10)); last = t; audio_pump(); }
        if (dirty_all) { dirty_all = 0; ui_relayout(); }
        for (i = 0; i < W_COUNT; i++) if (shown[i] && ui_dirty(i)) update_now(i);
    }
    audio_close(); ui_shutdown(); r.r[0] = task; r.r[1] = TASK; swi(Wimp_CloseDown, &r);
    return 0;
}
