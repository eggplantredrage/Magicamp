/* Linux front end: X11 windows (also fine under XWayland) and ALSA sound. */
#define _GNU_SOURCE
#include "magicamp.h"
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/keysym.h>
#include <X11/extensions/shape.h>
#include <alsa/asoundlib.h>
#include <pthread.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static Display *dpy; static int scr; static Window xw[W_COUNT]; static GC gc;
static Visual *vis; static int depth; static int mapped[W_COUNT], ww[W_COUNT], wht[W_COUNT];
static volatile sig_atomic_t quit; static int on_top;
static pthread_mutex_t mtx = PTHREAD_MUTEX_INITIALIZER;
static Atom A_DEL, A_PROTO, A_MOTIF, A_STATE, A_ABOVE, A_SKIPT, A_AWARE, A_ENTER, A_POS, A_STATUS, A_DROP, A_FIN, A_SEL, A_LEAVE, A_COPY, A_URI, A_ICON;

static long now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000L + t.tv_nsec / 1000000; }
void plat_lock(void) { pthread_mutex_lock(&mtx); }
void plat_unlock(void) { pthread_mutex_unlock(&mtx); }
void plat_quit(void) { quit = 1; }
void plat_screen(int *w, int *h) { *w = DisplayWidth(dpy, scr); *h = DisplayHeight(dpy, scr); }
void plat_minimise(void)
{
    /* the other two are transient for the main window, so they follow it */
    XIconifyWindow(dpy, xw[W_MAIN], scr);
}

/* ---------------------------------------------------------------- sound */
static volatile int audio_run = 1, audio_fail;
static void *audio_main(void *u)
{
    static int16_t buf[1024 * 2]; snd_pcm_t *pcm = NULL; long idle = 0; int null_out = 0;
    (void)u;
    while (audio_run) {
        int playing = eng_state() == ST_PLAY; snd_pcm_sframes_t r, d = 0;
        if (!playing) {
            if (pcm && !idle) { snd_pcm_drop(pcm); snd_pcm_prepare(pcm); idle = now_ms(); }
            if (pcm && now_ms() - idle > 3000) { snd_pcm_close(pcm); pcm = NULL; }
            null_out = 0; usleep(10000); continue;
        }
        idle = 0;
        if (!pcm && !null_out) {
            if (snd_pcm_open(&pcm, "default", SND_PCM_STREAM_PLAYBACK, 0) < 0) { pcm = NULL; null_out = audio_fail = 1; }
            else if (snd_pcm_set_params(pcm, SND_PCM_FORMAT_S16, SND_PCM_ACCESS_RW_INTERLEAVED, 2, OUT_RATE, 1, 90000) < 0) {
                snd_pcm_close(pcm); pcm = NULL; null_out = audio_fail = 1;
            }
        }
        eng_render(buf, 1024);
        if (!pcm) { eng_latency(0); usleep(1024 * 1000000LL / OUT_RATE); continue; }
        for (d = 0; d < 1024; d += r) {
            r = snd_pcm_writei(pcm, buf + d * 2, (snd_pcm_uframes_t)(1024 - d));
            if (r < 0) {                           /* underrun, suspend, or device gone */
                if (snd_pcm_recover(pcm, (int)r, 1) < 0) { snd_pcm_close(pcm); pcm = NULL; break; }
                r = 0;
            }
        }
        if (pcm && snd_pcm_delay(pcm, &d) == 0) eng_latency((int)d);
    }
    if (pcm) snd_pcm_close(pcm);
    return NULL;
}

/* -------------------------------------------------------------- windows */
static int shift_of(unsigned long m) { int s = 0; while (m && !(m & 1)) { m >>= 1; s++; } return s; }
static void put(Window w, const Surf *s, int k)
{
    static uint32_t *px; static size_t cap; int W = s->w * k, H = s->h * k, x, y; XImage *im;
    int rs = shift_of(vis->red_mask), gs = shift_of(vis->green_mask), bs = shift_of(vis->blue_mask);
    int swap = rs != 16 || gs != 8 || bs != 0; size_t n = (size_t)W * (size_t)H; uint32_t pad = depth == 32 ? 0xFF000000u : 0;
    if (n > cap) { free(px); px = malloc(n * 4); cap = n; if (!px) abort(); }
    for (y = 0; y < H; y++) {
        uint32_t *o = px + (size_t)y * (size_t)W; const uint32_t *i = s->px + y / k * s->w;
        if (y % k) { memcpy(o, o - W, (size_t)W * 4); continue; }
        for (x = 0; x < W; x++) {
            uint32_t c = i[x / k];
            if (swap) c = (c >> 16 & 255) << rs | (c >> 8 & 255) << gs | (c & 255) << bs;
            o[x] = c | pad;
        }
    }
    im = XCreateImage(dpy, vis, (unsigned)depth, ZPixmap, 0, (char *)px, (unsigned)W, (unsigned)H, 32, 0);
    if (!im) return;
    im->byte_order = LSBFirst;
    XPutImage(dpy, w, gc, im, 0, 0, 0, 0, (unsigned)W, (unsigned)H);
    im->data = NULL; XDestroyImage(im);
}
static void set_icon(Window w)
{
    static unsigned long ic[2 + 48 * 48]; int x, y; ic[0] = ic[1] = 48;
    for (y = 0; y < 48; y++) for (x = 0; x < 48; x++) {
        int dx = abs(2 * x - 47), dy = abs(2 * y - 47); unsigned long c = 0xFF3A2C60;
        if (dx + dy > 78) c = 0; else if (dx * dy < 110 && dx + dy < 66) c = 0xFFFFBE54;
        else if (dx + dy > 72) c = 0xFFB8A0FF;
        ic[2 + y * 48 + x] = c;
    }
    XChangeProperty(dpy, w, A_ICON, XA_CARDINAL, 32, PropModeReplace, (unsigned char *)ic, 2 + 48 * 48);
}
static void make_windows(void)
{
    static const char *nm[] = {"MagicAmp", "MagicAmp Equalizer", "MagicAmp Playlist", "About MagicAmp"}; int i;
    for (i = 0; i < W_COUNT; i++) {
        XSetWindowAttributes a; unsigned long mo[5] = {2, 0, 0, 0, 0}, five = 5; XClassHint ch = {(char *)"magicamp", (char *)"MagicAmp"};
        a.event_mask = ButtonPressMask | ButtonReleaseMask | PointerMotionMask | KeyPressMask | ExposureMask | FocusChangeMask | StructureNotifyMask;
        a.background_pixel = BlackPixel(dpy, scr); a.bit_gravity = NorthWestGravity;
        xw[i] = XCreateWindow(dpy, RootWindow(dpy, scr), 0, 0, 275, 116, 0, depth, InputOutput, vis, CWEventMask | CWBackPixel | CWBitGravity, &a);
        XStoreName(dpy, xw[i], nm[i]); XSetClassHint(dpy, xw[i], &ch); XSetWMProtocols(dpy, xw[i], &A_DEL, 1);
        XChangeProperty(dpy, xw[i], A_MOTIF, A_MOTIF, 32, PropModeReplace, (unsigned char *)mo, 5);
        XChangeProperty(dpy, xw[i], A_AWARE, XA_ATOM, 32, PropModeReplace, (unsigned char *)&five, 1);
        if (i) { XSetTransientForHint(dpy, xw[i], xw[0]); XChangeProperty(dpy, xw[i], A_STATE, XA_ATOM, 32, PropModeReplace, (unsigned char *)&A_SKIPT, 1); }
        set_icon(xw[i]);
    }
    gc = XCreateGC(dpy, xw[0], 0, NULL);
}
void plat_move(int i, int x, int y, int w, int h, int visible)
{
    XSizeHints z;
    if (!visible) { if (mapped[i]) XWithdrawWindow(dpy, xw[i], scr); mapped[i] = 0; return; }
    if (w != ww[i] || h != wht[i] || !mapped[i]) {
        memset(&z, 0, sizeof z); z.flags = USPosition | PPosition | PMinSize | PMaxSize | PWinGravity;
        z.x = x; z.y = y; z.min_width = z.max_width = w; z.min_height = z.max_height = h; z.win_gravity = StaticGravity;
        XSetWMNormalHints(dpy, xw[i], &z); ww[i] = w; wht[i] = h;
    }
    XMoveResizeWindow(dpy, xw[i], x, y, (unsigned)w, (unsigned)h);
    if (!mapped[i]) { mapped[i] = 1; XMapWindow(dpy, xw[i]); XMoveWindow(dpy, xw[i], x, y); }
}
void plat_shape(int i, const unsigned char *m, int w, int h)
{
    XRectangle *r; int n = 0, x, y, k = ui_scale();
    if (!m) { XShapeCombineMask(dpy, xw[i], ShapeBounding, 0, 0, None, ShapeSet); return; }
    if (!(r = malloc((size_t)(w * h) * sizeof *r))) return;
    for (y = 0; y < h; y++) for (x = 0; x < w; ) {
        int s;
        while (x < w && !m[y * w + x]) x++;
        for (s = x; x < w && m[y * w + x]; x++) {}
        if (x > s) { r[n].x = (short)(s * k); r[n].y = (short)(y * k); r[n].width = (unsigned short)((x - s) * k); r[n++].height = (unsigned short)k; }
    }
    XShapeCombineRectangles(dpy, xw[i], ShapeBounding, 0, 0, r, n, ShapeSet, Unsorted);
    free(r);
}
void plat_ontop(int on)
{
    int i; on_top = on;
    for (i = 0; i < W_COUNT; i++) if (mapped[i]) {
        XEvent e; memset(&e, 0, sizeof e); e.xclient.type = ClientMessage; e.xclient.window = xw[i]; e.xclient.message_type = A_STATE;
        e.xclient.format = 32; e.xclient.data.l[0] = on; e.xclient.data.l[1] = (long)A_ABOVE; e.xclient.data.l[3] = 1;
        XSendEvent(dpy, RootWindow(dpy, scr), False, SubstructureRedirectMask | SubstructureNotifyMask, &e);
    }
}

/* ----------------------------------------------------------- popup menu */
static struct { Window w; Surf s; MenuItem *it; int n, hot, top, k, h; long t; } menu;
static int mih(int i) { return menu.it[i].text ? 17 : 7; }
static void menu_close(void)
{
    int i; if (!menu.w) return;
    XUngrabPointer(dpy, CurrentTime); XUngrabKeyboard(dpy, CurrentTime); XDestroyWindow(dpy, menu.w); menu.w = 0;
    for (i = 0; i < menu.n; i++) free((char *)menu.it[i].text);
    free(menu.it); menu.it = NULL;
}
static void menu_draw(void)
{
    int i, y = 3 - menu.top, w = menu.s.w; Surf *s = &menu.s;
    fill(s, 0, 0, w, s->h, 0x08060E); fill(s, 1, 1, w - 2, s->h - 2, 0x2A243C);
    for (i = 0; i < menu.n; y += mih(i), i++) {
        MenuItem *m = &menu.it[i];
        if (!m->text) { fill(s, 6, y + 3, w - 12, 1, 0x54496E); continue; }
        if (i == menu.hot && m->id) fill(s, 2, y, w - 4, 17, 0x5C46A0);
        if (m->tick) { fill(s, 8, y + 6, 5, 5, 0xFFBE54); }
        text_draw(s, 20, y + 2, w - 28, m->text, m->id ? 0xECE6FA : 0xB8A8E0);
    }
    fill(s, 1, 1, w - 2, 2, 0x2A243C); fill(s, 1, s->h - 3, w - 2, 2, 0x2A243C);
    put(menu.w, s, menu.k);
}
void plat_menu(const MenuItem *it, int n, int sx, int sy)
{
    int i, w = 90, W, H, vh, tries; XSetWindowAttributes a;
    menu_close(); plat_screen(&W, &H);
    menu.k = ui_scale() > 1 ? ui_scale() > 2 ? 3 : 2 : 1;
    menu.it = calloc((size_t)n + 1, sizeof *it); if (!menu.it) return;
    menu.n = n; menu.hot = -1; menu.top = 0; menu.h = 6; menu.t = now_ms();
    for (i = 0; i < n; i++) {
        menu.it[i] = it[i]; if (it[i].text) { int t = text_width(it[i].text) + 34; menu.it[i].text = xstrdup(it[i].text); if (t > w) w = t; }
        menu.h += mih(i);
    }
    if (w > 420) w = 420;
    vh = menu.h; if (vh * menu.k > H - 20) vh = (H - 20) / menu.k;
    surf_new(&menu.s, w, vh);
    if (sx + w * menu.k > W) sx = W - w * menu.k;
    if (sy + vh * menu.k > H) sy = H - vh * menu.k;
    if (sx < 0) sx = 0;
    if (sy < 0) sy = 0;
    a.override_redirect = True; a.event_mask = ExposureMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask | KeyPressMask;
    menu.w = XCreateWindow(dpy, RootWindow(dpy, scr), sx, sy, (unsigned)(w * menu.k), (unsigned)(vh * menu.k), 0, depth, InputOutput, vis, CWOverrideRedirect | CWEventMask, &a);
    XMapRaised(dpy, menu.w); XSync(dpy, False);
    for (tries = 0; tries < 20; tries++) {
        if (XGrabPointer(dpy, menu.w, False, ButtonPressMask | ButtonReleaseMask | PointerMotionMask, GrabModeAsync, GrabModeAsync, None, None, CurrentTime) == GrabSuccess) break;
        usleep(5000);
    }
    XGrabKeyboard(dpy, menu.w, False, GrabModeAsync, GrabModeAsync, CurrentTime);
    menu_draw();
}
static int menu_at(int x, int y)
{
    int i, yy = 3 - menu.top;
    x /= menu.k; if (x < 0 || y < 0 || x >= menu.s.w || y / menu.k >= menu.s.h) return -1;
    for (i = 0; i < menu.n; yy += mih(i), i++) if (y / menu.k >= yy && y / menu.k < yy + mih(i)) return menu.it[i].text ? i : -1;
    return -1;
}
static void menu_pick(int i) { int id = i >= 0 ? menu.it[i].id : 0; menu_close(); if (id) ui_menu_pick(id); }
static void menu_scroll(int d)
{
    int m = menu.h - menu.s.h; menu.top += d; if (menu.top > m) menu.top = m; if (menu.top < 0) menu.top = 0; menu_draw();
}
static void menu_event(XEvent *e)
{
    int h, i;
    if (e->type == Expose) menu_draw();
    if (e->type == MotionNotify) { h = menu_at(e->xmotion.x, e->xmotion.y); if (h != menu.hot) { menu.hot = h; menu_draw(); } }
    if (e->type == ButtonPress) {
        if (e->xbutton.button == 4) menu_scroll(-51);
        else if (e->xbutton.button == 5) menu_scroll(51);
        else if (e->xbutton.x < 0 || e->xbutton.y < 0 || e->xbutton.x >= menu.s.w * menu.k || e->xbutton.y >= menu.s.h * menu.k) menu_close();
        else menu.t = 0;
    } else if (e->type == ButtonRelease && e->xbutton.button <= 3) {
        h = menu_at(e->xbutton.x, e->xbutton.y);
        if (h >= 0 && now_ms() - menu.t > 300) menu_pick(h);
    } else if (e->type == KeyPress) {
        KeySym k = XLookupKeysym(&e->xkey, 0); int d = k == XK_Down ? 1 : k == XK_Up ? -1 : 0;
        if (k == XK_Escape) { menu_close(); return; }
        if (k == XK_Return) { menu_pick(menu.hot); return; }
        if (d) {
            i = menu.hot < 0 ? (d > 0 ? -1 : menu.n) : menu.hot;
            do i += d; while (i >= 0 && i < menu.n && (!menu.it[i].text || !menu.it[i].id));
            if (i >= 0 && i < menu.n) {
                int y = 0, j; menu.hot = i; for (j = 0; j < i; j++) y += mih(j);
                if (y < menu.top) menu.top = y;
                if (y + 23 > menu.top + menu.s.h) menu.top = y + 23 - menu.s.h;
                menu_draw();
            }
        }
    }
}

/* -------------------------------------------- file dialogs (kdialog/zenity) */
static int ask_fd = -1, ask_what; static pid_t ask_pid; static char *ask_buf; static size_t ask_n;
static int in_path(const char *c)
{
    char p[PATHMAX]; const char *e = getenv("PATH"); if (!e) e = "/usr/bin:/bin";
    while (*e) {
        int l = (int)strcspn(e, ":"); snprintf(p, sizeof p, "%.*s/%s", l, e, c);
        if (!access(p, X_OK)) return 1;
        e += l; if (*e) e++;
    }
    return 0;
}
void plat_ask(int what)
{
    const char *de = getenv("XDG_CURRENT_DESKTOP"), *home = getenv("HOME"), *v[14]; int n = 0, p[2], kd = in_path("kdialog"), ze = in_path("zenity"), kde;
    static const char *tt[] = {"Play files", "Add files", "Add folder", "Load skin", "Save playlist", "Load playlist"};
    static const char *pat[] = {"*.mp3 *.MP3 *.ogg *.oga *.flac *.FLAC *.wav *.WAV *.aif *.aiff *.m3u *.m3u8 *.pls", "*.wsz *.WSZ *.zip", "*.m3u *.m3u8 *.pls"};
    const char *f = what == ASK_SKIN ? pat[1] : what == ASK_LIST || what == ASK_SAVE ? pat[2] : pat[0]; static char zf[300], kf[300];
    if (ask_fd >= 0) return;
    if (!kd && !ze) { ui_message("Install kdialog or zenity, or drop files here"); return; }
    kde = kd && (!ze || (de && strstr(de, "KDE"))); if (!home) home = "/";
    if (kde) {
        snprintf(kf, sizeof kf, "%s|%s", f, what == ASK_SKIN ? "Skins" : what == ASK_LIST || what == ASK_SAVE ? "Playlists" : "Music");
        v[n++] = "kdialog"; v[n++] = "--title"; v[n++] = tt[what];
        if (what == ASK_PLAY || what == ASK_ADD) { v[n++] = "--multiple"; v[n++] = "--separate-output"; }
        v[n++] = what == ASK_DIR ? "--getexistingdirectory" : what == ASK_SAVE ? "--getsavefilename" : "--getopenfilename";
        v[n++] = home; if (what != ASK_DIR) v[n++] = kf;
    } else {
        v[n++] = "zenity"; v[n++] = "--file-selection"; v[n++] = "--title"; v[n++] = tt[what];
        if (what == ASK_DIR) v[n++] = "--directory";
        else { snprintf(zf, sizeof zf, "--file-filter=%s", f); v[n++] = zf; v[n++] = "--file-filter=*"; }
        if (what == ASK_SAVE) { v[n++] = "--save"; v[n++] = "--confirm-overwrite"; }
        if (what == ASK_PLAY || what == ASK_ADD) { v[n++] = "--multiple"; v[n++] = "--separator=\n"; }
    }
    v[n] = NULL;
    if (pipe2(p, O_CLOEXEC)) return;
    ask_pid = fork();
    if (ask_pid == 0) { dup2(p[1], 1); execvp(v[0], (char *const *)v); _exit(127); }
    close(p[1]); if (ask_pid < 0) { close(p[0]); return; }
    ask_fd = p[0]; ask_what = what; ask_n = 0;
}
static void split_files(int what, char *b, int uri)
{
    char **v = NULL, *s = strtok(b, "\r\n"); int n = 0;
    for (; s; s = strtok(NULL, "\r\n")) {
        if (uri) {
            char *o, *i;
            if (strncmp(s, "file://", 7)) continue;
            s += 7; if (*s != '/') { s = strchr(s, '/'); if (!s) continue; }
            for (o = i = s; *i; i++) { unsigned c; if (*i == '%' && sscanf(i + 1, "%2x", &c) == 1) { *o++ = (char)c; i += 2; } else *o++ = *i; }
            *o = 0;
        }
        v = realloc(v, (size_t)(n + 1) * sizeof *v); if (!v) abort(); v[n++] = s;
    }
    if (n) ui_files(what, v, n);
    free(v);
}
static void ask_read(void)
{
    char t[4096]; ssize_t r = read(ask_fd, t, sizeof t);
    if (r > 0) { ask_buf = realloc(ask_buf, ask_n + (size_t)r + 1); if (!ask_buf) abort(); memcpy(ask_buf + ask_n, t, (size_t)r); ask_n += (size_t)r; ask_buf[ask_n] = 0; return; }
    close(ask_fd); ask_fd = -1; waitpid(ask_pid, NULL, 0);
    if (ask_n) split_files(ask_what, ask_buf, 0);
}

/* -------------------------------------------------------- drag and drop */
static Window dnd_src; static int dnd_win;
static void dnd(XClientMessageEvent *c, int i)
{
    XEvent e; memset(&e, 0, sizeof e); e.xclient.type = ClientMessage; e.xclient.format = 32;
    if (c->message_type == A_ENTER) dnd_src = (Window)c->data.l[0];
    else if (c->message_type == A_POS) {
        e.xclient.window = dnd_src = (Window)c->data.l[0]; e.xclient.message_type = A_STATUS;
        e.xclient.data.l[0] = (long)xw[i]; e.xclient.data.l[1] = 1; e.xclient.data.l[4] = (long)A_COPY;
        XSendEvent(dpy, dnd_src, False, NoEventMask, &e);
    } else if (c->message_type == A_DROP) { dnd_src = (Window)c->data.l[0]; dnd_win = i; XConvertSelection(dpy, A_SEL, A_URI, A_SEL, xw[i], (Time)c->data.l[2]); }
}
static void dnd_data(XSelectionEvent *s)
{
    Atom t; int f; unsigned long n, left; unsigned char *d = NULL; XEvent e;
    if (s->property && XGetWindowProperty(dpy, s->requestor, s->property, 0, 1 << 20, True, AnyPropertyType, &t, &f, &n, &left, &d) == Success && d && f == 8)
        split_files(dnd_win == W_PL ? ASK_ADD : ASK_PLAY, (char *)d, 1);
    if (d) XFree(d);
    memset(&e, 0, sizeof e); e.xclient.type = ClientMessage; e.xclient.format = 32; e.xclient.window = dnd_src; e.xclient.message_type = A_FIN;
    e.xclient.data.l[0] = (long)s->requestor; e.xclient.data.l[1] = 1; e.xclient.data.l[2] = (long)A_COPY;
    XSendEvent(dpy, dnd_src, False, NoEventMask, &e);
}

/* ------------------------------------------------------------- folders */
const char *plat_config(void)
{
    static char d[PATHMAX]; const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
    if (!d[0]) {
        if (x && *x) snprintf(d, sizeof d, "%s", x); else snprintf(d, sizeof d, "%s/.config", h ? h : ".");
        mkdir(d, 0755); strncat(d, "/magicamp/", sizeof d - strlen(d) - 1); mkdir(d, 0755);
    }
    return d;
}
void plat_skindirs(void (*cb)(const char *))
{
    char p[PATHMAX], e[PATHMAX]; const char *h = getenv("HOME"), *x = getenv("XDG_DATA_HOME"); ssize_t n; char *s;
    if (x && *x) snprintf(p, sizeof p, "%s/magicamp/skins", x); else snprintf(p, sizeof p, "%s/.local/share/magicamp/skins", h ? h : ".");
    cb(p);
    if ((n = readlink("/proc/self/exe", e, sizeof e - 1)) > 0) {
        e[n] = 0; s = strrchr(e, '/'); if (s) *s = 0;
        snprintf(p, sizeof p, "%.900s/skins", e); cb(p);
        snprintf(p, sizeof p, "%.900s/../share/magicamp/skins", e); cb(p);
    }
    snprintf(p, sizeof p, "%s/.local/share/audacious/Skins", h ? h : "."); cb(p);
    snprintf(p, sizeof p, "%s/.xmms/Skins", h ? h : "."); cb(p);
}

/* ----------------------------------------------------------- event loop */
static int mods_of(unsigned s) { return (s & ShiftMask ? MOD_SHIFT : 0) | (s & ControlMask ? MOD_CTRL : 0) | (s & Mod1Mask ? MOD_ALT : 0); }
static int which(Window w) { int i; for (i = 0; i < W_COUNT; i++) if (xw[i] == w) return i; return -1; }
static int sdiv(int v, int k) { return v < 0 ? -((-v + k - 1) / k) : v / k; }
static void key(XKeyEvent *e)
{
    static const struct { KeySym s; int k; } t[] = {{XK_Left,K_LEFT},{XK_Right,K_RIGHT},{XK_Up,K_UP},{XK_Down,K_DOWN},{XK_Prior,K_PGUP},{XK_Next,K_PGDN},
        {XK_Home,K_HOME},{XK_End,K_END},{XK_Delete,K_DEL},{XK_Return,K_ENTER},{XK_KP_Enter,K_ENTER},{XK_Escape,K_ESC},{0,0}};
    char b[8]; KeySym s; int i; XLookupString(e, b, sizeof b, &s, NULL);
    for (i = 0; t[i].k; i++) if (t[i].s == s) { ui_key(t[i].k, mods_of(e->state)); return; }
    if (s >= 0x20 && s < 0x7F) ui_key((int)s, mods_of(e->state));
}
static void event(XEvent *e)
{
    static long ct; static int cx, cy, cw; int i = which(e->xany.window), k = ui_scale();
    if (menu.w && (e->xany.window == menu.w || e->type == KeyPress)) { menu_event(e); return; }
    if (i < 0) return;
    switch (e->type) {
    case Expose: if (!e->xexpose.count) put(xw[i], ui_draw(i), k); break;
    case MotionNotify: {
        XEvent n; while (XCheckTypedWindowEvent(dpy, xw[i], MotionNotify, &n)) *e = n;    /* only the latest matters */
        ui_mouse(i, EV_MOVE, sdiv(e->xmotion.x, k), sdiv(e->xmotion.y, k), e->xmotion.x_root, e->xmotion.y_root, 0, mods_of(e->xmotion.state), 0); break; }
    case ButtonPress: {
        XButtonEvent *b = &e->xbutton; long t = now_ms(); int dbl;
        if (b->button == 4 || b->button == 5) { ui_wheel(i, b->button == 4 ? 1 : -1); break; }
        if (b->button > 3) break;
        dbl = b->button == 1 && t - ct < 400 && cw == i && abs(b->x_root - cx) < 5 && abs(b->y_root - cy) < 5;
        ct = dbl ? 0 : t; cx = b->x_root; cy = b->y_root; cw = i;
        ui_mouse(i, EV_DOWN, b->x / k, b->y / k, b->x_root, b->y_root, (int)b->button, mods_of(b->state), dbl); break; }
    case ButtonRelease:
        if (e->xbutton.button <= 3) ui_mouse(i, EV_UP, sdiv(e->xbutton.x, k), sdiv(e->xbutton.y, k), e->xbutton.x_root, e->xbutton.y_root, (int)e->xbutton.button, mods_of(e->xbutton.state), 0);
        break;
    case KeyPress: key(&e->xkey); break;
    case FocusIn: if (e->xfocus.mode != NotifyGrab && e->xfocus.mode != NotifyUngrab) ui_focus(i); break;
    case FocusOut: if (e->xfocus.mode != NotifyGrab && e->xfocus.mode != NotifyUngrab) ui_focus(-1); break;
    case MapNotify: if (on_top) plat_ontop(1); break;
    case SelectionNotify: dnd_data(&e->xselection); break;
    case ClientMessage:
        if (e->xclient.message_type == A_PROTO && (Atom)e->xclient.data.l[0] == A_DEL) ui_close(i);
        else dnd(&e->xclient, i);
        break;
    }
}
static int xerr(Display *d, XErrorEvent *e) { (void)d; (void)e; return 0; }     /* e.g. a drag source that vanished */
static void on_sig(int s) { (void)s; quit = 1; }

int main(int argc, char **argv)
{
    pthread_t th; long last; int i, told = 0; XVisualInfo vi; char **files = NULL; int nf = 0;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--version")) { puts(APP_NAME " " APP_VER); return 0; }
        if (!strcmp(argv[i], "--help")) { puts("usage: magicamp [files, folders, playlists or a .wsz skin]"); return 0; }
    }
    if (!(dpy = XOpenDisplay(NULL))) { fputs("magicamp: cannot open X display\n", stderr); return 1; }
    scr = DefaultScreen(dpy); vis = DefaultVisual(dpy, scr); depth = DefaultDepth(dpy, scr);
    if (depth < 24) { if (!XMatchVisualInfo(dpy, scr, 24, TrueColor, &vi)) { fputs("magicamp: needs a 24-bit display\n", stderr); return 1; } }
    if (depth < 24) { fputs("magicamp: set the display to 24-bit colour\n", stderr); return 1; }
    XSetErrorHandler(xerr); signal(SIGINT, on_sig); signal(SIGTERM, on_sig); signal(SIGPIPE, SIG_IGN); srand((unsigned)time(NULL));
#define AT(v, n) v = XInternAtom(dpy, n, False)
    AT(A_DEL, "WM_DELETE_WINDOW"); AT(A_PROTO, "WM_PROTOCOLS"); AT(A_MOTIF, "_MOTIF_WM_HINTS"); AT(A_STATE, "_NET_WM_STATE"); AT(A_ABOVE, "_NET_WM_STATE_ABOVE");
    AT(A_SKIPT, "_NET_WM_STATE_SKIP_TASKBAR"); AT(A_AWARE, "XdndAware"); AT(A_ENTER, "XdndEnter"); AT(A_POS, "XdndPosition"); AT(A_STATUS, "XdndStatus");
    AT(A_DROP, "XdndDrop"); AT(A_FIN, "XdndFinished"); AT(A_SEL, "XdndSelection"); AT(A_LEAVE, "XdndLeave"); AT(A_COPY, "XdndActionCopy"); AT(A_URI, "text/uri-list"); AT(A_ICON, "_NET_WM_ICON");
    make_windows(); eng_init(); ui_init(); ui_relayout();
    pthread_create(&th, NULL, audio_main, NULL);
    for (i = 1; i < argc; i++) {                   /* saved playlists need absolute paths */
        char *r = realpath(argv[i], NULL);
        if (!r) { fprintf(stderr, "magicamp: %s not found\n", argv[i]); continue; }
        files = realloc(files, (size_t)(nf + 1) * sizeof *files); if (!files) abort(); files[nf++] = r;
    }
    if (nf) ui_files(ASK_PLAY, files, nf);
    while (nf) free(files[--nf]);
    free(files);
    last = now_ms();
    while (!quit) {
        struct pollfd p[2] = {{ConnectionNumber(dpy), POLLIN, 0}, {ask_fd, POLLIN, 0}}; long t; int wait = eng_state() == ST_STOP ? 50 : 25;
        if (!XPending(dpy)) poll(p, ask_fd >= 0 ? 2 : 1, wait);
        while (XPending(dpy)) { XEvent e; XNextEvent(dpy, &e); event(&e); }
        if (ask_fd >= 0 && p[1].revents) ask_read();
        t = now_ms();
        if (t - last >= 20) { ui_tick((unsigned)(t - last > 500 ? 500 : t - last)); last = t; }
        for (i = 0; i < W_COUNT; i++) if (ui_dirty(i) && mapped[i]) put(xw[i], ui_draw(i), ui_scale());
        if (audio_fail && !told) { told = 1; ui_message("No sound device - silent"); }
        XFlush(dpy);
    }
    menu_close(); audio_run = 0; pthread_join(th, NULL); ui_shutdown(); XCloseDisplay(dpy);
    return 0;
}
