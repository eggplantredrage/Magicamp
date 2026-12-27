#!/usr/bin/env python3
"""Draws the app icon: magicamp.png for Linux, !Sprites (32bpp + mask) for RISC OS."""
import struct
from PIL import Image
def icon(n):
    im = Image.new("RGBA", (n, n)); m = n - 1
    for y in range(n):
        for x in range(n):
            dx, dy = abs(2 * x - m) / m, abs(2 * y - m) / m; c = (0, 0, 0, 0)
            if dx + dy <= 1.66: c = (58, 44, 96, 255)
            if 1.53 < dx + dy <= 1.66: c = (184, 160, 255, 255)
            if dx * dy < .05 and dx + dy < 1.4: c = (255, 190, 84, 255)
            im.putpixel((x, y), c)
    return im
def sprite(name, im):
    w, h = im.size; px = im.tobytes("raw", "RGBA"); mw = (w + 31) // 32 * 4; mask = b""
    img = b"".join(bytes(px[i:i + 3]) + b"\0" for i in range(0, len(px), 4))
    for y in range(h):
        bits = sum(1 << x for x in range(w) if px[(y * w + x) * 4 + 3]); mask += bits.to_bytes(mw, "little")
    size = 44 + len(img) + len(mask)
    return struct.pack("<I12s8I", size, name.encode(), w - 1, h - 1, 0, 31, 44, 44 + len(img), 6 << 27 | 90 << 14 | 90 << 1 | 1, 0)[:44] + img + mask
icon(64).save("magicamp.png")
s = [sprite("!magicamp", icon(34)), sprite("sm!magicamp", icon(18))]
open("riscos/!MagicAmp/!Sprites,ff9", "wb").write(struct.pack("<3I", len(s), 16, 16 + sum(map(len, s))) + b"".join(s))
