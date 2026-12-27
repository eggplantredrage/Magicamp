/* Small anti-aliased proportional font, UTF-8 in. */
#include "magicamp.h"
#include "font.h"
#define NG ((int)(sizeof f_cp / sizeof f_cp[0]))

unsigned utf8_next(const char **p)
{
    const unsigned char *s = (const unsigned char *)*p; unsigned c = *s; int n, i;
    if (c < 0x80) { *p += 1; return c; }
    n = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    if (!n) { *p += 1; return c; }                 /* stray byte: treat as Latin-1 */
    c &= 0x3F >> n;
    for (i = 1; i <= n; i++) { if ((s[i] & 0xC0) != 0x80) { *p += 1; return s[0]; } c = c << 6 | (s[i] & 63); }
    *p += n + 1; return c;
}
static int glyph(unsigned c)
{
    int a = 0, b = NG - 1;
    while (a <= b) { int m = (a + b) / 2; if (f_cp[m] == c) return m; if (f_cp[m] < c) a = m + 1; else b = m - 1; }
    return '?' - 32;
}
int text_width(const char *s) { int w = 0; while (*s) w += f_adv[glyph(utf8_next(&s))]; return w; }
void text_draw(Surf *d, int x, int y, int maxw, const char *s, uint32_t c)
{
    int end = x + maxw, gx, gy, ell = text_width(s) > maxw ? f_adv[glyph(0x2026)] : 0;
    while (*s) {
        int g = glyph(utf8_next(&s)), w = f_adv[g], stop = 0; const unsigned char *px;
        if (ell && x + w > end - ell) { g = glyph(0x2026); w = f_adv[g]; stop = 1; }
        px = f_px + f_off[g];
        for (gy = 0; gy < 13; gy++) for (gx = 0; gx <= w; gx++) {
            unsigned a = px[gy * (w + 1) + gx]; int X = x + gx, Y = y + gy; uint32_t *o, b;
            if (!a || X < 0 || Y < 0 || X >= d->w || Y >= d->h) continue;
            o = &d->px[Y * d->w + X]; b = *o;
            *o = (((c >> 16 & 255) * a + (b >> 16 & 255) * (15 - a)) / 15) << 16
               | (((c >> 8 & 255) * a + (b >> 8 & 255) * (15 - a)) / 15) << 8
               | (((c & 255) * a + (b & 255) * (15 - a)) / 15);
        }
        if (stop) return;
        x += w;
    }
}
