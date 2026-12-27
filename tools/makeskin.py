#!/usr/bin/env python3
"""Draws MagicAmp's built-in skin (original artwork) and packs it as a .wsz.
usage: makeskin.py OUT.wsz [OUT.h]     needs Pillow"""
import sys, io, zipfile
from PIL import Image, ImageDraw

F = """a 699F9|b E9E9E|c 78887|d E999E|e F8E8F|f F8E88|g 78B97|h 99F99|i 72227|j 11196|k 9ACA9|l 8888F|m 9FF99|n 9DDB9|o 69996
p E9E88|q 699A5|r E9EA9|s 78617|t 72222|u 99996|v 99966|w 99FF9|x 99699|y 55222|z F124F|" AA000|@ 69B87
0 69996|1 26227|2 E1687|3 E161E|4 99711|5 F8E1E|6 68E96|7 F1244|8 69696|9 69716|. 00004|: 04040|( 24442|) 42224|- 00E00|' 22000|! 22202
_ 0000F|+ 04E40|\\ 88421|/ 11248|[ 64446|] 62226|^ 4A000|& 4A4A5|% 91248|, 00024|= 0E0E0|$ 7A625|# 5F5F5|? 61202|* 0A4A0""".replace("\n", "|")
GL = {}
for g in F.split("|"):
    GL[g[0]] = [int(c, 16) for c in g[2:7]]

BODY1, BODY2 = (70, 62, 92), (38, 33, 54)
HI, LO, EDGE = (128, 116, 158), (22, 18, 34), (8, 6, 14)
LCD, LCDDOT = (6, 10, 14), (18, 28, 34)
MINT, DIM = (92, 255, 190), (26, 70, 62)
AMBER, LILAC, WHITE = (255, 190, 84), (196, 174, 255), (236, 230, 250)

def mix(a, b, t): return tuple(int(a[i] + (b[i] - a[i]) * t + .5) for i in range(3))
def new(w, h, c=BODY2): return Image.new("RGB", (w, h), c)
def text(im, x, y, s, c):
    for ch in s.lower():
        for r, bits in enumerate(GL.get(ch, [0] * 5)):
            for b in range(4):
                if bits >> (3 - b) & 1: im.putpixel((x + b, y + r), c)
        x += 5
def grad(im, x, y, w, h, a, b):
    d = ImageDraw.Draw(im)
    for i in range(h): d.line((x, y + i, x + w - 1, y + i), fill=mix(a, b, i / max(1, h - 1)))
def bevel(im, x, y, w, h, hi=HI, lo=LO):
    d = ImageDraw.Draw(im)
    d.line((x, y, x + w - 1, y), fill=hi); d.line((x, y, x, y + h - 1), fill=hi)
    d.line((x, y + h - 1, x + w - 1, y + h - 1), fill=lo); d.line((x + w - 1, y, x + w - 1, y + h - 1), fill=lo)
def button(im, x, y, w, h, down=False):
    a, b = ((112, 102, 140), (72, 64, 96)) if not down else ((48, 42, 66), (64, 56, 86))
    grad(im, x, y, w, h, a, b)
    ImageDraw.Draw(im).rectangle((x, y, x + w - 1, y + h - 1), outline=EDGE)
    bevel(im, x + 1, y + 1, w - 2, h - 2, *((172, 160, 206), (48, 42, 66)) if not down else (LO, (104, 94, 132)))
def well(im, x, y, w, h, c=LCD):
    d = ImageDraw.Draw(im)
    d.rectangle((x - 1, y - 1, x + w, y + h), fill=c)
    bevel(im, x - 1, y - 1, w + 2, h + 2, LO, (104, 94, 132))
def body(w, h):
    im = new(w, h); grad(im, 0, 0, w, h, BODY1, BODY2)
    for y in range(0, h, 2):
        for x in range(y // 2 % 2, w, 4):
            p = im.getpixel((x, y)); im.putpixel((x, y), tuple(v + 3 for v in p))
    ImageDraw.Draw(im).rectangle((0, 0, w - 1, h - 1), outline=EDGE)
    bevel(im, 1, 1, w - 2, h - 2)
    return im
def spark(im, x, y, c):                       # little four-point star
    for dx, dy in ((0, -2), (0, -1), (0, 0), (0, 1), (0, 2), (-2, 0), (-1, 0), (1, 0), (2, 0)):
        im.putpixel((x + dx, y + dy), c)
def titlebar(im, x, y, w, name, on, left=16, right=36):
    a, b = ((104, 80, 168), (48, 36, 88)) if on else ((62, 56, 80), (38, 33, 54))
    d = ImageDraw.Draw(im)
    grad(im, x, y, w, 14, a, b)
    d.line((x, y, x + w - 1, y), fill=EDGE); d.line((x, y + 13, x + w - 1, y + 13), fill=EDGE)
    d.line((x + 1, y + 1, x + w - 2, y + 1), fill=mix(a, WHITE, .35))
    d.line((x, y, x, y + 13), fill=EDGE); d.line((x + w - 1, y, x + w - 1, y + 13), fill=EDGE)
    tw = len(name) * 5 + 14; cx = x + w // 2; c = AMBER if on else (112, 104, 128)
    for i in range(x + left + 2, x + w - right - 2, 6):  # row of stitches
        if cx - tw // 2 - 4 < i < cx + tw // 2 + 2: continue
        d.line((i, y + 6, i + 2, y + 6), fill=mix(c, b, .35)); d.line((i, y + 7, i + 2, y + 7), fill=mix(c, b, .75))
    text(im, cx - len(name) * 5 // 2, y + 4, name, WHITE if on else (150, 142, 166))
    if on: spark(im, cx - tw // 2, y + 6, AMBER); spark(im, cx + tw // 2, y + 6, AMBER)
def tbtn(im, x, y, kind, down=False):
    button(im, x, y, 9, 9, down); d = ImageDraw.Draw(im); c = WHITE if not down else AMBER
    if kind == "menu": d.line((x + 2, y + 3, x + 6, y + 3), fill=c); d.line((x + 2, y + 5, x + 6, y + 5), fill=c)
    if kind == "min": d.line((x + 2, y + 6, x + 6, y + 6), fill=c)
    if kind == "shade": d.rectangle((x + 2, y + 2, x + 6, y + 3), fill=c)
    if kind == "unshade": d.rectangle((x + 2, y + 2, x + 6, y + 6), outline=c)
    if kind == "close": d.line((x + 2, y + 2, x + 6, y + 6), fill=c); d.line((x + 6, y + 2, x + 2, y + 6), fill=c)
def icon(im, k, x, y, c):
    d = ImageDraw.Draw(im)
    def tri(x, y, right=True):
        for i in range(4):
            xx = x + (i if right else 3 - i); d.line((xx, y + i, xx, y + 6 - i), fill=c)
    if k == "prev": d.rectangle((x, y, x + 1, y + 6), fill=c); tri(x + 2, y, False); tri(x + 6, y, False)
    if k == "next": tri(x, y); tri(x + 4, y); d.rectangle((x + 8, y, x + 9, y + 6), fill=c)
    if k == "play":
        for i in range(4): d.rectangle((x + 1 + i * 2, y + i, x + 2 + i * 2, y + 6 - i), fill=c)
    if k == "pause": d.rectangle((x + 1, y, x + 3, y + 6), fill=c); d.rectangle((x + 6, y, x + 8, y + 6), fill=c)
    if k == "stop": d.rectangle((x + 1, y, x + 7, y + 6), fill=c)
    if k == "eject":
        for i in range(4): d.line((x + 4 - i, y + i, x + 4 + i, y + i), fill=c)
        d.rectangle((x + 1, y + 5, x + 7, y + 6), fill=c)
def slidergroove(im, x, y, w, t):              # volume/balance groove; t = 0..1 lit
    grad(im, x, y, w, 13, *[mix(BODY1, BODY2, v) for v in (.45, .57)])
    d = ImageDraw.Draw(im); c = mix((56, 120, 130), AMBER, t)
    d.rectangle((x + 1, y + 4, x + w - 2, y + 8), fill=mix(LCD, c, .25 + .7 * t), outline=EDGE)
    d.line((x + 2, y + 9, x + w - 2, y + 9), fill=HI)
def thumb(im, x, y, w, h, down=False, vert=True):
    button(im, x, y, w, h, down); d = ImageDraw.Draw(im); c = AMBER if down else LILAC
    if vert:
        for i in (-2, 0, 2): d.line((x + w // 2 + i, y + 3, x + w // 2 + i, y + h - 4), fill=c if i == 0 else EDGE)
    else: d.line((x + 3, y + h // 2, x + w - 4, y + h // 2), fill=c)
def label(im, x, y, w, h, s, on, down):
    button(im, x, y, w, h, down)
    text(im, x + (w - len(s) * 5 + 1) // 2, y + (h - 5) // 2, s, AMBER if on else WHITE)
def lamp(im, x, y, w, h, s, on, down):
    button(im, x, y, w, h, down)
    ImageDraw.Draw(im).rectangle((x + 4, y + h // 2 - 1, x + 6, y + h // 2 + 1), fill=MINT if on else (30, 40, 44), outline=None)
    text(im, x + 9 + (w - 12 - len(s) * 5 + 1) // 2, y + (h - 5) // 2, s, WHITE)

S = {}
# ---- main window
m = body(275, 116)
well(m, 10, 22, 90, 43)
for y in range(24, 64, 2):
    for x in range(20, 99, 2): m.putpixel((x, y), (10, 16, 21))
well(m, 111, 24, 154, 12); well(m, 111, 41, 16, 10); well(m, 156, 41, 11, 10)
text(m, 130, 43, "kbps", LILAC); text(m, 170, 43, "khz", LILAC)
well(m, 16, 72, 248, 10, (20, 17, 30))
for y in (30, 35): ImageDraw.Draw(m).rectangle((73, y, 74, y + 1), fill=MINT)
spark(m, 254, 97, AMBER); spark(m, 259, 92, LILAC); spark(m, 260, 102, MINT)
S["main"] = m
t = new(344, 87)
titlebar(t, 27, 0, 275, "MagicAmp", True); titlebar(t, 27, 15, 275, "MagicAmp", False)
for i, y in enumerate((29, 42)):
    titlebar(t, 27, y, 275, "", not i, 80, 60)
    ImageDraw.Draw(t).rectangle((27 + 78, y + 3, 27 + 78 + 39, y + 9), fill=LCD); ImageDraw.Draw(t).rectangle((27 + 124, y + 3, 27 + 157, y + 9), fill=LCD)
    for k, x in zip(("prev", "play", "pause", "stop", "next", "eject"), (168, 177, 187, 196, 205, 215)): 
        d = ImageDraw.Draw(t); X = 27 + x + 1; Y = y + 4; c = WHITE
        if k == "prev": d.line((X, Y, X, Y + 4), fill=c); [d.line((X + 2 + j, Y + 2 - j, X + 2 + j, Y + 2 + j), fill=c) for j in range(3)]
        if k == "next": d.line((X + 5, Y, X + 5, Y + 4), fill=c); [d.line((X + 1 + j, Y + j, X + 1 + j, Y + 4 - j), fill=c) for j in range(3)]
        if k == "play": [d.line((X + 1 + j, Y + j, X + 1 + j, Y + 4 - j), fill=c) for j in range(3)]
        if k == "pause": d.line((X + 1, Y, X + 1, Y + 4), fill=c); d.line((X + 4, Y, X + 4, Y + 4), fill=c)
        if k == "stop": d.rectangle((X, Y, X + 4, Y + 4), fill=c)
        if k == "eject": d.line((X + 2, Y, X + 2, Y), fill=c); d.line((X + 1, Y + 1, X + 3, Y + 1), fill=c); d.line((X, Y + 2, X + 4, Y + 2), fill=c); d.line((X, Y + 4, X + 4, Y + 4), fill=c)
titlebar(t, 27, 57, 275, "Abracadabra", True); titlebar(t, 27, 72, 275, "Abracadabra", False)
for i, (k, x, y) in enumerate((("menu", 0, 0), ("min", 9, 0), ("close", 18, 0))): tbtn(t, x, y, k); tbtn(t, x, y + 9, k, True)
tbtn(t, 0, 18, "shade"); tbtn(t, 9, 18, "shade", True); tbtn(t, 0, 27, "unshade"); tbtn(t, 9, 27, "unshade", True)
ImageDraw.Draw(t).rectangle((0, 36, 16, 42), fill=LCD, outline=EDGE)
for i in range(3): ImageDraw.Draw(t).rectangle((17 + 3 * i, 36, 19 + 3 * i, 42), fill=AMBER)
def clutter(x, y, lit=-1):
    ImageDraw.Draw(t).rectangle((x, y, x + 7, y + 42), fill=LCD)
    for i, ch in enumerate("oaidv"): text(t, x + 2, y + 3 + i * 8, ch, AMBER if i == lit else (96, 88, 122))
clutter(304, 0)
ImageDraw.Draw(t).rectangle((312, 0, 319, 42), fill=LCD)
for i in range(5): clutter(304 + 8 * i, 44, i)
S["titlebar"] = t
c = new(136, 36)
for k, x, w in (("prev", 0, 23), ("play", 23, 23), ("pause", 46, 23), ("stop", 69, 23), ("next", 92, 22), ("eject", 114, 22)):
    h = 16 if k == "eject" else 18
    button(c, x, 0, w, h); icon(c, k, x + (w - 10) // 2 + (k in "stop pause eject"), (h - 7) // 2, WHITE)
    button(c, x, h, w, h, True); icon(c, k, x + (w - 10) // 2 + (k in "stop pause eject") + 1, h + (h - 7) // 2 + 1, AMBER)
S["cbuttons"] = c
p = new(307, 10); grad(p, 0, 0, 248, 10, (18, 15, 28), (34, 29, 48))
for x in range(4, 246, 8): p.putpixel((x, 5), (90, 80, 116)); p.putpixel((x, 4), (60, 52, 80))
thumb(p, 248, 0, 29, 10); thumb(p, 278, 0, 29, 10, True); S["posbar"] = p
v = new(68, 433); b = new(68, 433)
for i in range(28): slidergroove(v, 0, 15 * i, 68, i / 27); slidergroove(b, 9, 15 * i, 38, i / 27)
for im in (v, b): thumb(im, 15, 422, 14, 11); thumb(im, 0, 422, 14, 11, True)
S["volume"], S["balance"] = v, b
o = new(56, 24, mix(BODY1, BODY2, .4))
for y, on in ((0, 1), (12, 0)):
    text(o, 0, y + 3, "stereo"[:5] and "stereo", MINT if on else (100, 92, 124)) if False else None
    # "stereo" is 6 characters = 29 px: exactly the cell
    text(o, 0, y + 3, "stereo", MINT if on else (100, 92, 124)); text(o, 31, y + 3, "mono", MINT if on else (100, 92, 124))
S["monoster"] = o
pp = new(42, 9, LCD); d = ImageDraw.Draw(pp)
for i in range(4): d.line((2 + i, 1 + i, 2 + i, 7 - i), fill=MINT)
d.rectangle((11, 1, 12, 7), fill=AMBER); d.rectangle((15, 1, 16, 7), fill=AMBER); d.rectangle((20, 2, 25, 7), fill=(150, 140, 170))
d.rectangle((36, 2, 38, 3), fill=MINT); d.rectangle((39, 2, 41, 3), fill=AMBER)
S["playpaus"] = pp
n = new(108, 13, LCD); d = ImageDraw.Draw(n)
SEG = {"0": "abcdef", "1": "bc", "2": "abged", "3": "abgcd", "4": "fgbc", "5": "afgcd", "6": "afgedc", "7": "abc", "8": "abcdefg", "9": "abcdfg", " ": "", "-": "g"}
P = {"a": (2, 0, 6, 1), "b": (7, 1, 8, 5), "c": (7, 7, 8, 11), "d": (2, 11, 6, 12), "e": (0, 7, 1, 11), "f": (0, 1, 1, 5), "g": (2, 5, 6, 7)}
for i, ch in enumerate("0123456789 -"):
    for s in P:
        x0, y0, x1, y1 = P[s]
        if s in SEG[ch]: 
            if s == "g": y0 = 6; y1 = 6; d.rectangle((i * 9 + x0, 5, i * 9 + x1, 7), fill=mix(MINT, LCD, .55))
            d.rectangle((i * 9 + x0, y0, i * 9 + x1, y1), fill=MINT)
S["nums_ex"] = n
x = new(155, 74, LCD)
for r, row in enumerate(('abcdefghijklmnopqrstuvwxyz"@  ', "0123456789\u2026.:()-'!_+\\/[]^&%,=$#", "   ?*")):
    for i, ch in enumerate(row):
        if ch == "\u2026":
            for k in (0, 2, 4): x.putpixel((i * 5 + k - (k == 4), r * 6 + 4), MINT)
        else: text(x, i * 5, r * 6, ch, MINT)
for i, (g, ring) in enumerate((("a", 1), ("o", 0), ("a", 0))):  # Å Ö Ä
    text(x, i * 5, 12, g, MINT); 
S["text"] = x
s = new(92, 85)
for j, (on, dn) in enumerate(((0, 0), (0, 1), (1, 0), (1, 1))):
    lamp(s, 0, 15 * j, 28, 15, "rep", on, dn); lamp(s, 28, 15 * j, 47, 15, "shuffle"[:7], on, dn)
for y, on in ((61, 0), (73, 1)):
    for x0, dn in ((0, 0), (46, 1)): label(s, x0, y, 23, 12, "eq", on, dn); label(s, x0 + 23, y, 23, 12, "pl", on, dn)
S["shufrep"] = s
# ---- equalizer
e = new(275, 315); q = body(275, 116); d = ImageDraw.Draw(q)
well(q, 86, 17, 113, 19); 
for y, l in ((40, "+12db"), (67, " +0db"), (94, "-12db")): text(q, 44, y, l, LILAC); 
for y in (42, 69, 96): d.line((70, y, 252, y), fill=mix(BODY1, BODY2, .8))
text(q, 17, 104, "preamp"[:6], LILAC)
for i, l in enumerate("60 170 310 600 1k 3k 6k 12k 14k 16k".split()): text(q, 78 + 18 * i + 7 - len(l) * 5 // 2, 104, l, LILAC)
e.paste(q, (0, 0)); tbtn(e, 0, 116, "close"); tbtn(e, 0, 125, "close", True)
for x0, on, dn in ((10, 0, 0), (69, 1, 0), (128, 0, 1), (187, 1, 1)): lamp(e, x0, 119, 26, 12, "on", on, dn); lamp(e, x0 + 26, 119, 32 + (x0 != 10) * 0, 12, "auto", on, dn)
titlebar(e, 0, 134, 275, "MagicAmp Equalizer", True, 4, 26); titlebar(e, 0, 149, 275, "MagicAmp Equalizer", False, 4, 26)
for i in range(28):
    x0, y0 = 13 + 15 * (i % 14), 164 + 65 * (i // 14); d = ImageDraw.Draw(e); t_ = i / 27
    d.rectangle((x0, y0, x0 + 13, y0 + 62), fill=mix(BODY1, BODY2, .65))
    col = mix((70, 110, 230), MINT, t_ * 2) if t_ < .5 else mix(MINT, AMBER, t_ * 2 - 1)
    d.rectangle((x0 + 4, y0, x0 + 9, y0 + 62), fill=mix(col, LCD, .35), outline=EDGE); d.line((x0 + 10, y0, x0 + 10, y0 + 62), fill=HI)
    d.line((x0 + 6, y0 + 1, x0 + 6, y0 + 61), fill=col)
thumb(e, 0, 164, 11, 11, False, False); thumb(e, 0, 176, 11, 11, True, False)
label(e, 224, 164, 44, 12, "presets", 0, 0); label(e, 224, 176, 44, 12, "presets", 0, 1)
d.rectangle((0, 294, 112, 312), fill=LCD)
for x0 in range(4, 113, 11): d.line((x0, 294, x0, 312), fill=LCDDOT)
d.line((0, 303, 112, 303), fill=(34, 50, 58)); d.line((0, 314, 112, 314), fill=(110, 96, 160))
for i in range(19): e.putpixel((115, 294 + i), mix(AMBER, MINT, i / 9) if i < 10 else mix(MINT, (90, 130, 255), (i - 9) / 9))
S["eqmain"] = e
ex = new(275, 82)
for y, on in ((0, 1), (15, 0)):
    titlebar(ex, 0, y, 275, "", on, 212, 26); text(ex, 6, y + 4, "Magic EQ", WHITE if on else (150, 142, 166))
    for x0, w in ((61, 97), (164, 43)): ImageDraw.Draw(ex).rectangle((x0, y + 5, x0 + w - 1, y + 8), fill=LCD, outline=EDGE)
for i in range(3): ImageDraw.Draw(ex).rectangle((1 + 3 * i, 30, 3 + 3 * i, 36), fill=(WHITE, LILAC, WHITE)[i])
for i in range(3): ImageDraw.Draw(ex).rectangle((11 + 3 * i, 30, 13 + 3 * i, 36), fill=WHITE)
tbtn(ex, 1, 38, "shade"); tbtn(ex, 11, 38, "close"); tbtn(ex, 1, 47, "unshade"); tbtn(ex, 11, 47, "close", True)
S["eq_ex"] = ex
# ---- playlist
k = new(280, 190)
def plbar(y, on):
    a, z_ = ((104, 80, 168), (40, 32, 66)) if on else ((62, 56, 80), (38, 33, 54)); d = ImageDraw.Draw(k)
    strip = new(300, 20); grad(strip, 0, 0, 300, 20, a, z_); sd = ImageDraw.Draw(strip)
    sd.line((0, 0, 299, 0), fill=EDGE); sd.line((0, 1, 299, 1), fill=mix(a, WHITE, .35)); sd.line((0, 19, 299, 19), fill=EDGE)
    col = AMBER if on else (112, 104, 128)
    tile = strip.crop((0, 0, 25, 20)); td = ImageDraw.Draw(tile)
    for i in range(1, 25, 6): td.line((i, 8, i + 2, 8), fill=mix(col, z_, .35)); td.line((i, 9, i + 2, 9), fill=mix(col, z_, .75))
    l = tile.copy(); ImageDraw.Draw(l).rectangle((0, 2, 6, 17), fill=None); l.paste(strip.crop((0, 0, 7, 20)), (0, 0)); ImageDraw.Draw(l).line((0, 0, 0, 19), fill=EDGE)
    r = strip.crop((0, 0, 25, 20)); ImageDraw.Draw(r).line((24, 0, 24, 19), fill=EDGE); tbtn(r, 4, 3, "shade"); tbtn(r, 14, 3, "close")
    ti = strip.crop((0, 0, 100, 20)); text(ti, 8, 6, "MagicAmp Playlist", WHITE if on else (150, 142, 166))
    if on: spark(ti, 3, 8, AMBER); spark(ti, 96, 8, AMBER)
    k.paste(l, (0, y)); k.paste(ti, (26, y)); k.paste(tile, (127, y)); k.paste(r, (153, y))
plbar(0, 1); plbar(21, 0); d = ImageDraw.Draw(k); fc = mix(BODY1, BODY2, .5)
d.rectangle((0, 42, 11, 70), fill=fc); d.line((0, 42, 0, 70), fill=EDGE); d.line((1, 42, 1, 70), fill=HI); d.line((10, 42, 10, 70), fill=LO); d.line((11, 42, 11, 70), fill=EDGE)
d.rectangle((31, 42, 50, 70), fill=fc); d.line((50, 42, 50, 70), fill=EDGE); d.line((49, 42, 49, 70), fill=LO); d.line((31, 42, 31, 70), fill=EDGE); d.line((32, 42, 32, 70), fill=HI)
d.rectangle((36, 42, 43, 70), fill=(20, 17, 30))
tbtn(k, 52, 42, "close", True); tbtn(k, 62, 42, "shade", True); tbtn(k, 150, 42, "unshade", True)
thumb(k, 52, 53, 8, 18, False, False); thumb(k, 61, 53, 8, 18, True, False)
for y, on in ((42, 1), (57, 0)):              # rolled-up playlist
    q = new(300, 14); titlebar(q, 0, 0, 300, "", on, 0, 0); mid = mix((104, 80, 168), (48, 36, 88), .5) if on else BODY2
    base = q.crop((6, 0, 7, 14))
    def flat(w): 
        im = new(w, 14)
        for i in range(w): im.paste(base, (i, 0))
        return im
    r = flat(50); ImageDraw.Draw(r).line((49, 0, 49, 13), fill=EDGE); tbtn(r, 29, 3, "unshade"); tbtn(r, 39, 3, "close"); k.paste(r, (99, y))
    if on: l = flat(25); ImageDraw.Draw(l).line((0, 0, 0, 13), fill=EDGE); k.paste(l, (72, 42)); k.paste(flat(25), (72, 57))
def panel(w):
    im = new(w, 38); grad(im, 0, 0, w, 38, fc, BODY2); d = ImageDraw.Draw(im); d.line((0, 0, w - 1, 0), fill=EDGE); d.line((0, 1, w - 1, 1), fill=HI)
    d.line((0, 36, w - 1, 36), fill=LO); d.line((0, 37, w - 1, 37), fill=EDGE); return im
L = panel(125); d = ImageDraw.Draw(L); d.line((0, 0, 0, 37), fill=EDGE); d.line((1, 1, 1, 36), fill=HI)
for x0, s_ in ((14, "add"), (43, "rem"), (72, "sel"), (101, "misc")): label(L, x0 - 1 * 0, 8, 22, 18, s_, 0, 0)
R = panel(150); d = ImageDraw.Draw(R); d.line((149, 0, 149, 37), fill=EDGE); d.line((148, 1, 148, 36), fill=LO)
well(R, 5, 8, 92, 10); well(R, 63, 22, 34, 10); label(R, 106, 8, 22, 18, "list", 0, 0)
for k_, x0 in zip(("prev", "play", "pause", "stop", "next", "eject"), (4, 13, 22, 32, 41, 50)):
    X, Y, c = x0 + 1, 24, WHITE
    if k_ == "prev": d.line((X, Y, X, Y + 4), fill=c); [d.line((X + 2 + j, Y + 2 - j, X + 2 + j, Y + 2 + j), fill=c) for j in range(3)]
    if k_ == "next": d.line((X + 5, Y, X + 5, Y + 4), fill=c); [d.line((X + 1 + j, Y + j, X + 1 + j, Y + 4 - j), fill=c) for j in range(3)]
    if k_ == "play": [d.line((X + 1 + j, Y + j, X + 1 + j, Y + 4 - j), fill=c) for j in range(3)]
    if k_ == "pause": d.line((X + 1, Y, X + 1, Y + 4), fill=c); d.line((X + 4, Y, X + 4, Y + 4), fill=c)
    if k_ == "stop": d.rectangle((X, Y, X + 4, Y + 4), fill=c)
    if k_ == "eject": d.point((X + 2, Y), fill=c); d.line((X + 1, Y + 1, X + 3, Y + 1), fill=c); d.line((X, Y + 2, X + 4, Y + 2), fill=c); d.line((X, Y + 4, X + 4, Y + 4), fill=c)
for i in range(3):
    for j in range(3 - i): R.putpixel((145 - 3 * i, 33 - 3 * j), LILAC)
k.paste(L, (0, 72)); k.paste(R, (126, 72)); k.paste(panel(25), (179, 0)); k.paste(panel(75), (205, 0))
MENUS = {0: ("url", "dir", "file"), 54: ("all", "crop", "sel", "misc"), 104: ("inv", "none", "all"), 154: ("sort", "info", "opts"), 204: ("new", "save", "load")}
for x0, names in MENUS.items():
    for i, s_ in enumerate(names): label(k, x0, 111 + 19 * i, 22, 18, s_, 0, 0); label(k, x0 + 23, 111 + 19 * i, 22, 18, s_, 1, 1)
for x0, h in ((48, 54), (100, 73), (150, 54), (200, 54), (250, 54)): ImageDraw.Draw(k).rectangle((x0, 111, x0 + 2, 110 + h), fill=AMBER)
S["pledit"] = k

vis = [LCD, LCDDOT] + [mix((255, 96, 160), AMBER, i / 5) if i < 6 else mix(AMBER, MINT, (i - 5) / 10) for i in range(16)] + [mix(WHITE, MINT, i / 4) for i in range(5)] + [LILAC]
with zipfile.ZipFile(sys.argv[1], "w", zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
    def put(name, data):
        zi = zipfile.ZipInfo(name, (2026, 1, 1, 0, 0, 0)); zi.compress_type = zipfile.ZIP_DEFLATED; zf.writestr(zi, data)
    for name, im in S.items():
        bio = io.BytesIO(); im.save(bio, "BMP"); put(name + ".bmp", bio.getvalue())
    put("viscolor.txt", "".join("%d,%d,%d,\n" % c for c in vis))
    put("pledit.txt", "[Text]\nNormal=#B8A8E8\nCurrent=#FFFFFF\nNormalBG=#0C0A14\nSelectedBG=#4A3A7C\nFont=Arial\n")
    put("readme.txt", "MagicAmp default skin. Original artwork, free to modify and share.\n")
if len(sys.argv) > 2:
    raw = open(sys.argv[1], "rb").read()
    with open(sys.argv[2], "w") as f:
        f.write("/* generated by tools/makeskin.py */\nstatic const unsigned char defskin[] = {\n")
        for i in range(0, len(raw), 20): f.write(",".join(map(str, raw[i:i + 20])) + ",\n")
        f.write("};\n")
