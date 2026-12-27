/* A pretend desktop, 1280x800 at eigenfactor 1, that plays back a script:
 *  down X Y | up X Y | move X Y | menu X Y | pick N | key N | drop WIN FILE | wait CS | shot FILE | bar | quit   (pixels, y down) */
#include "kernel.h"
#include "swis.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#define W 1280
#define H 800
static unsigned fb[W * H]; static struct { int open, b[9], inval; } w[8]; static int nw, z[8], nz, mx = 640, my = 400, btn, wait_until, focus = -1, bad;
static int now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (int)(t.tv_sec % 100000 * 100 + t.tv_nsec / 10000000); }
#define CHECK(c, m) do { if (!(c)) { printf("MOCK FAIL: %s\n", m); bad++; } } while (0)
static int at(int ox, int oy) { int i; for (i = nz - 1; i >= 0; i--) { int *b = w[z[i]].b; if (ox >= b[1] && ox < b[3] && oy >= b[2] && oy < b[4]) return z[i] + 100; } return -1; }
static void front(int k) { int i, j = 0; for (i = 0; i < nz; i++) if (z[i] != k) z[j++] = z[i]; z[j++] = k; nz = j; }
static void shot(const char *f) { FILE *o = fopen(f, "wb"); int i; fprintf(o, "P6 %d %d 255\n", W, H); for (i = 0; i < W * H; i++) { fputc(fb[i] & 255, o); fputc(fb[i] >> 8 & 255, o); fputc(fb[i] >> 16 & 255, o); } fclose(o); }
static void repaint(void) { int i; memset(fb, 0x60, sizeof fb); for (i = 0; i < nz; i++) w[z[i]].inval = 1; }
int _kernel_osfile(int o, const char *n, _kernel_osfile_block *b) { (void)o; (void)n; (void)b; return 0; }
int _kernel_oscli(const char *s) { printf("oscli %s\n", s); return 0; }
static int poll(int *b)
{
    static FILE *s; char c[16], f[300]; int i, x, y; static int fg = -2;
    if (!s) s = fopen(getenv("MOCK_SCRIPT"), "r");
    for (i = 0; i < nz; i++) if (w[z[i]].inval) { w[z[i]].inval = 0; b[0] = z[i] + 100; return 1; }
    if (fg != focus) { fg = focus; if (fg >= 0) { b[0] = fg; return 12; } }
    if (now() < wait_until) { struct timespec t = {0, 10000000}; nanosleep(&t, NULL); return 0; }
    if (fscanf(s, "%15s", c) != 1) return 0;
    if (!strcmp(c, "down") || !strcmp(c, "menu")) {
        if (fscanf(s, "%d %d", &x, &y) != 2) return 0;
        mx = x * 2; my = (H - 1 - y) * 2; b[0] = mx; b[1] = my; b[3] = at(mx, my); b[4] = -1; if (*c == 'm') b[2] = 2; else { btn = 4; b[2] = 0x400; } return 6;
    }
    if (!strcmp(c, "up") || !strcmp(c, "move")) { if (fscanf(s, "%d %d", &x, &y) != 2) return 0; mx = x * 2; my = (H - 1 - y) * 2; if (*c == 'u') btn = 0; return 0; }
    if (!strcmp(c, "pick")) { if (fscanf(s, "%d", b) != 1) return 0; b[1] = -1; return 9; }
    if (!strcmp(c, "key")) { if (fscanf(s, "%d", b + 6) != 1) return 0; b[0] = focus; return 8; }
    if (!strcmp(c, "wheel")) { if (fscanf(s, "%d %d", b, b + 9) != 2) return 0; b[0] += 100; b[8] = 0; return 10; }
    if (!strcmp(c, "wait")) { if (fscanf(s, "%d", &x) != 1) return 0; wait_until = now() + x; return 0; }
    if (!strcmp(c, "shot")) { if (fscanf(s, "%299s", f) != 1) return 0; shot(f); return 0; }
    if (!strcmp(c, "bar")) { b[0] = 900; b[1] = 20; b[2] = 4; b[3] = -2; return 6; }
    if (!strcmp(c, "drop")) { if (fscanf(s, "%d %299s", &x, f) != 2) return 0; b[0] = 256; b[1] = 77; b[2] = 55; b[3] = 0; b[4] = 3; b[5] = x + 100; b[10] = 0x1AD; strcpy((char *)&b[11], f); return 17; }
    if (!strcmp(c, "quit")) { b[4] = 0; return 17; }
    printf("script? %s\n", c); return 0;
}
_kernel_oserror *_kernel_swi(int n, _kernel_swi_regs *in, _kernel_swi_regs *r)
{
    int *b = (int *)in->r[1], k; if (in != r) *r = *in;
    switch (n) {
    case OS_ReadMonotonicTime: r->r[0] = now(); break;
    case OS_ReadVduVariables: { int *v = (int *)r->r[0], *o = (int *)r->r[1]; for (; *v >= 0; v++) *o++ = *v == 4 || *v == 5 ? 1 : *v == 9 ? 5 : *v == 11 ? W - 1 : H - 1; break; }
    case OS_Byte: r->r[1] = 0; break;
    case Wimp_Initialise: r->r[0] = 500; r->r[1] = 1234; memset(fb, 0x60, sizeof fb); break;
    case Wimp_CreateWindow: CHECK(b[21] == 0, "icon count"); CHECK(b[7] < 0, "new-format flag"); CHECK(((b[15] >> 12) & 15) == 10, "button type"); CHECK(b[12] >= 4000 && b[11] <= -4000, "work area"); r->r[0] = 100 + nw++; break;
    case Wimp_OpenWindow: k = b[0] - 100; CHECK(k >= 0 && k < nw, "open handle"); CHECK(b[3] > b[1] && b[4] > b[2], "window size");
        { int o = w[k].open, moved = memcmp(w[k].b, b, 20); memcpy(w[k].b, b, 32); w[k].open = 1; if (!o) nz++, z[nz - 1] = k; if (b[7] == -1) front(k); if (!o || moved) repaint(); else w[k].inval = 1; } break;
    case Wimp_CloseWindow: { int i, j = 0; k = b[0] - 100; w[k].open = 0; for (i = 0; i < nz; i++) if (z[i] != k) z[j++] = z[i]; nz = j; repaint(); break; }
    case Wimp_GetWindowState: k = b[0] - 100; memcpy(b + 1, w[k].b + 1, 28); b[7] = -3; b[8] = 0; break;
    case Wimp_RedrawWindow: case Wimp_UpdateWindow: k = b[0] - 100; CHECK(w[k].open, "redraw of closed window"); memcpy(b + 1, w[k].b + 1, 24); memcpy(b + 7, w[k].b + 1, 16); r->r[0] = 1; break;
    case Wimp_GetRectangle: r->r[0] = 0; break;
    case Wimp_GetPointerInfo: b[0] = mx; b[1] = my; b[2] = btn; b[3] = at(mx, my); b[4] = -1; break;
    case Wimp_SetCaretPosition: focus = r->r[0]; break;
    case Wimp_CreateMenu: if (r->r[1] == -1) break; { int *m = b + 7, i = 0; printf("menu:"); do { printf(" %d%s=%s", i++, m[0] & 1 ? "*" : "", (char *)m[3]); m += 6; } while (!(m[-6] & 0x80)); puts(""); } break;
    case Wimp_SendMessage: printf("message %d to %d ref %d\n", b[4], r->r[2], b[3]); break;
    case Wimp_Poll: case Wimp_PollIdle: r->r[0] = poll(b); break;
    case OS_SpriteOp: { int *a = (int *)r->r[1], *s = (int *)r->r[2], *sc = (int *)r->r[6], sw = s[4] + 1, sh = s[5] + 1, x, y, X = r->r[3] / 2, Y = H - r->r[4] / 2; unsigned *p = (unsigned *)((char *)s + s[8]);
        CHECK((r->r[0] & 255) == 52, "sprite op"); CHECK(s == a + 4 && a[2] == 16 && a[3] == a[0] && s[0] == 44 + sw * sh * 4, "sprite layout"); CHECK((unsigned)s[10] >> 27 == 6, "sprite type");
        for (y = 0; y < sh * sc[1]; y++) for (x = 0; x < sw * sc[0]; x++) { int px = X + x, py = Y - sh * sc[1] + y; if (px >= 0 && py >= 0 && px < W && py < H) fb[py * W + px] = p[y / sc[1] * sw + x / sc[0]]; } break; }
    case Wimp_CloseDown: printf("closed down, %d failures\n", bad); break;
    }
    return NULL;
}
