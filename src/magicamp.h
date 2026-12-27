/* MagicAmp - shared declarations. The core (everything except plat_*.c) is
 * portable C99; a front end supplies the plat_* functions and feeds events. */
#ifndef MAGICAMP_H
#define MAGICAMP_H
#include <stdint.h>
#include <stddef.h>

#define APP_NAME "MagicAmp"
#define APP_VER  "0.1"
#define OUT_RATE 44100
#define PATHMAX  1024

/* ---- engine (engine.c) ---- */
enum { ST_STOP, ST_PLAY, ST_PAUSE };
enum { VIS_N = 512 };
void  eng_init(void);
int   eng_open(const char *path);          /* 1 = ok; does not start playback */
void  eng_play(void);
void  eng_pause(int on);
void  eng_stop(void);                      /* stop and rewind */
void  eng_close(void);
void  eng_seek(double sec);
int   eng_state(void);
int   eng_finished(void);                  /* track ran out */
double eng_pos(void);
double eng_len(void);
int   eng_kbps(void);
int   eng_khz(void);
int   eng_channels(void);
void  eng_volume(int vol, int bal);        /* 0..100, -100..100 */
void  eng_eq(int on, const int band[11]);  /* [0]=preamp, tenths of dB */
void  eng_latency(int frames);             /* frames queued in the device */
void  eng_vis(float out[VIS_N]);           /* what is audible now, mono */
void  eng_render(int16_t *out, int frames);/* called by the audio back end */
void  eng_spectrum(float bars[], int n);   /* 0..1 per bar */
int   eng_probe(const char *path, char *title, int cap, double *len);

/* ---- playlist (playlist.c) ---- */
typedef struct { char *path, *title; double len; unsigned char sel, probed, bad; } Track;
extern Track *pl; extern int pl_n, pl_cur;
int   pl_add(const char *path);            /* file, folder or playlist; count added */
void  pl_clear(void);
void  pl_remove(int which);                /* 0 selected, 1 all but selected, 2 dead */
void  pl_sort(int how);                    /* 0 title, 1 path, 2 reverse, 3 shuffle */
void  pl_move(int dir);                    /* move the selection up/down one */
int   pl_save(const char *path);
int   pl_probe_some(int max);              /* read tags for unprobed entries */
const char *pl_name(int i);
void  pl_shuffle_reset(void);
int   pl_step(int dir, int shuffle, int repeat); /* next index or -1 */
int   is_dir(const char *p);
char *xstrdup(const char *s);
#ifdef __riscos__   /* UnixLib's readdir() may swap / and . in leaf names; put them back */
#define NATIVE_LEAF(n) do { char *c_ = (n); for (; *c_; c_++) if (*c_ == '.') *c_ = '/'; } while (0)
#else
#define NATIVE_LEAF(n) ((void)0)
#endif

/* ---- surfaces, skins (skin.c) ---- */
typedef struct { int w, h; uint32_t *px; } Surf;     /* 0x00RRGGBB */
enum { S_MAIN, S_TITLE, S_CBUT, S_POS, S_VOL, S_BAL, S_MONO, S_PLAYP, S_NUM,
       S_TEXT, S_SHUF, S_EQ, S_EQEX, S_PL, S_COUNT };
enum { RG_MAIN, RG_MAINWS, RG_EQ, RG_EQWS, RG_COUNT };
typedef struct {
    Surf s[S_COUNT];
    int num_ex, eqex;               /* optional extended sheets present */
    uint32_t vis[24];
    uint32_t pl_text, pl_cur, pl_bg, pl_sel;
    unsigned char *region[RG_COUNT]; int rg_w[RG_COUNT], rg_h[RG_COUNT];
} Skin;
extern Skin skin;
int  skin_load(const char *path);          /* NULL/"" = built in. 1 = ok */
int  skin_scan(const char *dir, char **out, int n, int max);
void surf_new(Surf *s, int w, int h);
void blit(Surf *d, int dx, int dy, const Surf *s, int sx, int sy, int w, int h);
void fill(Surf *d, int x, int y, int w, int h, uint32_t c);
/* text.c: proportional font for the playlist and menus, UTF-8 */
int  text_width(const char *s);
void text_draw(Surf *d, int x, int y, int maxw, const char *s, uint32_t c);
#define TEXT_H 13
unsigned utf8_next(const char **p);
void to_utf8(char *out, int cap, const char *latin1, int n);

/* ---- user interface (ui.c) ---- */
enum { W_MAIN, W_EQ, W_PL, W_ABOUT, W_COUNT };
enum { EV_DOWN, EV_UP, EV_MOVE };
enum { MOD_SHIFT = 1, MOD_CTRL = 2, MOD_ALT = 4 };
enum { K_LEFT = 256, K_RIGHT, K_UP, K_DOWN, K_PGUP, K_PGDN, K_HOME, K_END,
       K_DEL, K_ENTER, K_ESC };
typedef struct { const char *text; int id, tick; } MenuItem;  /* text NULL = line */
enum { ASK_PLAY, ASK_ADD, ASK_DIR, ASK_SKIN, ASK_SAVE, ASK_LIST };

void ui_init(void);
void ui_shutdown(void);
void ui_tick(unsigned ms);                 /* call about 30 times a second */
int  ui_dirty(int win);
const Surf *ui_draw(int win);              /* render and return, unscaled */
int  ui_scale(void);
void ui_relayout(void);                    /* push all positions to the platform */
/* x,y are skin pixels inside the window; sx,sy real screen pixels */
void ui_mouse(int win, int ev, int x, int y, int sx, int sy, int btn, int mods, int dbl);
void ui_wheel(int win, int dir);
void ui_key(int key, int mods);
void ui_focus(int win);                    /* -1 = none */
void ui_menu_pick(int id);
void ui_files(int ask, char **paths, int n);
void ui_message(const char *s);

void ui_close(int win);                    /* the window manager closed it */

/* ---- about.c ---- */
enum { ABOUT_W = 320, ABOUT_H = 240 };
void about_tick(float dt, int playing);
void about_draw(Surf *s);

/* ---- supplied by the front end ---- */
void plat_move(int win, int x, int y, int w, int h, int visible);
void plat_shape(int win, const unsigned char *mask, int w, int h); /* NULL = rect */
void plat_menu(const MenuItem *it, int n, int sx, int sy);
void plat_ask(int what);                   /* answers through ui_files() */
void plat_screen(int *w, int *h);
void plat_minimise(void);
void plat_ontop(int on);
void plat_quit(void);
void plat_lock(void);                      /* guards the engine */
void plat_unlock(void);
const char *plat_config(void);             /* folder for settings, ends in separator */
void plat_skindirs(void (*cb)(const char *dir));
#endif
