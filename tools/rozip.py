#!/usr/bin/env python3
"""Zips a folder of name,xxx files with RISC OS filetypes. usage: rozip.py FOLDER OUT.zip"""
import os, struct, sys, time, zipfile
root, out = sys.argv[1].rstrip("/"), sys.argv[2]; base = os.path.dirname(root)
cs = int((time.time() + 2208988800) * 100)
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
    for d, _, fs in os.walk(root):
        for f in sorted(fs):
            n, t = f.rsplit(",", 1) if "," in f else (f, "ddc" if f.endswith((".wsz", ".zip")) else "fff")
            zi = zipfile.ZipInfo(os.path.relpath(os.path.join(d, n), base), time.localtime()[:6]); zi.compress_type = zipfile.ZIP_DEFLATED; zi.create_system = 13
            load = 0xFFF00000 | int(t, 16) << 8 | cs >> 32 & 255
            zi.extra = struct.pack("<HH4sIIII", 0x4341, 20, b"ARC0", load, cs & 0xFFFFFFFF, 3, 0)
            z.writestr(zi, open(os.path.join(d, f), "rb").read())
