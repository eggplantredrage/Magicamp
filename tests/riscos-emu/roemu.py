#!/usr/bin/env python3
"""Runs MagicAmp's real RISC OS binary on an emulated ARM with a pretend RISC OS:
filing system, Wimp and sound DMA in Python, plus the real SharedUnixLibrary and
DigitalRenderer modules as ARM code. usage: roemu.py ROOT_DIR SCRIPT [args]"""
import fnmatch, os, struct, sys, time, collections
from unicorn import *
from unicorn.arm_const import *
ROOT, SCRIPT = sys.argv[1], sys.argv[2]; TRACE = os.environ.get("TRACE")
MODS = os.environ["MODS"].split(":"); HIMEM = 0x8000 + int(os.environ.get("SLOT", "10240")) * 1024
RMA, DA, SVC_SP, STUB, ENVT = 0x20000000, 0x30000000, 0x4FF00000, 0x4FF10000, 0x4FF20000
DASZ = 256 << 20; datop = [DA]; da_all = []
W, H = 1280, 800; V = 1 << 28; C = 1 << 29
u = Uc(UC_ARCH_ARM, UC_MODE_ARM); u.ctl_set_cpu_model(UC_CPU_ARM_1176)
u.mem_map(0x8000, HIMEM - 0x8000); u.mem_map(RMA, 16 << 20); u.mem_map(DA, DASZ); u.mem_map(SVC_SP - 0x40000, 0x80000)
R = [UC_ARM_REG_R0 + i for i in range(13)] + [UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC]
g = lambda n: u.reg_read(R[n]) & 0xFFFFFFFF
def s(n, v): u.reg_write(R[n], int(v) & 0xFFFFFFFF)
def i32(v): return v - (1 << 32) if v >> 31 else v
def rd(a): return struct.unpack("<I", u.mem_read(a, 4))[0]
def wr(a, *v): u.mem_write(a, b"".join(struct.pack("<I", int(x) & 0xFFFFFFFF) for x in v))
def st(a, term=32):
    b = bytearray()
    while True:
        c = u.mem_read(a, 1)[0]
        if c < term: return b.decode("latin-1")
        b.append(c); a += 1
def name(a): return st(a, 33) if a else ""
problems = []; log = lambda *a: print(*a, flush=True)
def bad(m): problems.append(m); log("PROBLEM:", m)
class RoErr(Exception):
    def __init__(self, n, m): self.n, self.m = n, m
class Halt(Exception): pass
# ---- memory
heap = [RMA + 0x100000]; blocks = {}
def claim(n): a = heap[0]; blocks[a] = n; heap[0] += (n + 63) & ~63; return a
da = {}; errbuf = claim(260); vclock = [100000]
# ---- system variables and files
V_ = {"MagicAmp$Dir": "HostFS::Test.$.!MagicAmp", "Choices$Write": "HostFS::Test.$.Choices", "System$Path": "HostFS::Test.$.!System.", "Obey$Dir": "HostFS::Test.$.!MagicAmp", "UnixFS$": ""}
del V_["UnixFS$"]
TYPES = {"mp3": 0x1AD, "wav": 0xFB1, "wsz": 0xDDC, "txt": 0xFFF}
used = collections.Counter()
def expand(p):
    while "<" in p:
        a = p.index("<"); b = p.find(">", a)
        if b < 0: break
        k = p[a + 1:b]; v = next((V_[x] for x in V_ if x.lower() == k.lower()), None)
        if v is None: raise RoErr(0x124, f"Unknown variable {k}")
        p = p[:a] + v + p[b + 1:]
    return p
def canon(p):
    p = expand(p.strip())
    if ":" in p and "::" not in p:
        pre, rest = p.split(":", 1)
        v = next((V_[x] for x in V_ if x.lower() == pre.lower() + "$path"), None)
        if v is not None: p = v + rest
        elif pre.lower() != "hostfs": raise RoErr(0xF8, f"Filing system or path {pre}: not present")
    if p.startswith("$"): p = "HostFS::Test." + p
    if not p.lower().startswith("hostfs:"): p = "HostFS::Test.$." + p.lstrip("@.")
    return p.rstrip(".")
def host(p, create=False):
    q = canon(p); parts = q.split("$", 1)[1].strip(".").split(".") if "$" in q else []; d = ROOT
    for k, c in enumerate([c for c in parts if c]):
        want = c.replace("/", ".").lower(); hit = None
        if os.path.isdir(d):
            for e in os.listdir(d):
                n = e.rsplit(",", 1)[0] if len(e) > 4 and e[-4] == "," else e
                if n.lower() == want: hit = e
        d = os.path.join(d, hit if hit else c.replace("/", "."))
        if not hit and k < len(parts) - 1: return d
    return d
def info(h):
    if not os.path.exists(h): return None
    t = os.stat(h); ty = int(h[-3:], 16) if h[-4:-3] == "," else TYPES.get(h.rsplit(".", 1)[-1].lower(), 0xFFD)
    cs = int((t.st_mtime + 2208988800) * 100)
    return (2 if os.path.isdir(h) else 1, 0xFFF00000 | ty << 8 | cs >> 32 & 255, cs & 0xFFFFFFFF, 0 if os.path.isdir(h) else t.st_size, 0x33)
files = {}; nexth = [80]
# ---- module support: run ARM code as the kernel would, then come back
stack = []
def call(addr, regs, then, r12=0, r11=0):
    ctx = (u.context_save(), then); stack.append(ctx); irq = len(stack)
    cp = u.reg_read(UC_ARM_REG_CPSR); u.reg_write(UC_ARM_REG_CPSR, (cp & ~0xF000001F) | 0x13)
    s(13, SVC_SP - 0x4000 * irq); s(14, STUB)
    for k, v in regs.items(): s(k, v)
    s(11, r11); s(12, r12); s(15, addr)
def came_back():
    ctx, then = stack.pop(); regs = [g(k) for k in range(10)]; v = u.reg_read(UC_ARM_REG_CPSR) & V
    u.context_restore(ctx); then(regs, v)
mods = []
class Mod: pass
def load_mod(path):
    b = open(path, "rb").read(); m = Mod(); m.base = claim(len(b)); u.mem_write(m.base, b); h = struct.unpack("<13I", b[:52])
    m.title = b[h[4]:b.index(0, h[4])].decode(); m.chunk = h[7]; m.handler = m.base + h[8]; m.priv = claim(16); wr(m.priv, 0, 0, 0, 0); m.init = m.base + h[1]; mods.append(m); return m
# ---- sound DMA
snd = dict(size=512, handler=1, param=0, enable=1, vol=127, rate=3, t=0); RATES = [22050, 32000, 44100, 48000]; pcm = bytearray(); dma = claim(65536)
# ---- Wimp
wins = {}; order = []; icons = 0; fb = bytearray(b"\x60" * (W * H * 4)); q = collections.deque(); ptr = [640, 400, 0]; caret = [-1, None]; menu = [None]; script = open(SCRIPT).read().split("\n"); wait = [0]; stats = dict(polls=0, plots=0)
def topmost(x, y):
    for h in reversed(order):
        a = wins[h]["b"]
        if a[0] <= x < a[2] and a[1] <= y < a[3]: return h
    return -1
def repaint():
    fb[:] = b"\x60" * len(fb)
    for h in order: wins[h]["inval"] = True
def shot(f):
    from PIL import Image
    Image.frombytes("RGBX", (W, H), bytes(fb)).convert("RGB").save(f)
mark = [0, 0]
def step_script():
    global script
    while script:
        l = script.pop(0).split("#")[0].split()
        if not l: continue
        c, a = l[0], l[1:]
        if c == "wait": wait[0] = vclock[0] + int(a[0]); return None
        if c == "shot": shot(a[0]); continue
        if c == "mark": log(f"MARK {a[0]}: {(icount[0]-mark[0])/1e6:.0f}M instructions in {(vclock[0]-mark[1])/100:.2f}s"); mark[:] = [icount[0], vclock[0]]; continue
        if c in ("down", "menu"):
            x, y = int(a[0]) * 2, (H - 1 - int(a[1])) * 2; ptr[:] = [x, y, 4 if c == "down" else 2]
            return 6, [x, y, 0x400 if c == "down" else 2, topmost(x, y), -1]
        if c in ("up", "move"):
            ptr[0], ptr[1] = int(a[0]) * 2, (H - 1 - int(a[1])) * 2
            if c == "up": ptr[2] = 0
            return 0, []
        if c == "pick":
            want = " ".join(a); 
            if not menu[0]: bad("no menu open for " + want); continue
            if want not in menu[0]: bad(f"menu lacks {want}"); continue
            return 9, [menu[0].index(want), -1]
        if c == "key": return 8, [caret[0], 0, 0, 0, 0, 0, int(a[0])]
        if c == "wheel": return 10, [topmost(ptr[0], ptr[1]), 0, 0, 0, 0, 0, 0, 0, 0, int(a[0])]
        if c == "bar": return 6, [900, 20, 4, -2, 0]
        if c == "drop":
            x, y = int(a[0]) * 2, (H - 1 - int(a[1])) * 2; ty = info(host(a[2])); 
            if not ty: bad("drop: no " + a[2]); continue
            m = [0, 77, 55, 0, 3, topmost(x, y), 0, x, y, ty[3], ty[1] >> 8 & 0xFFF if ty[0] == 1 else 0x1000]
            n = canon(a[2]).encode("latin-1") + b"\0"; n += b"\0" * (-len(n) % 4); m[0] = 44 + len(n); return 17, m + list(struct.unpack(f"<{len(n)//4}I", n))
        if c == "quit": return 17, [20, 0, 1, 0, 0]
        bad("script? " + c)
    return None
def poll_event(mask):
    for h in order:
        if wins[h]["inval"]: wins[h]["inval"] = False; return 1, [h]
    if caret[0] != caret[1]:
        o, caret[1] = caret[1], caret[0]
        if caret[0] in wins: return 12, [caret[0], -1, 0, 0, 0, 0]
    if vclock[0] >= wait[0]:
        e = step_script()
        if e: return e
        if not script and vclock[0] >= wait[0]: bad("script ran out without quit"); raise Halt()
    return 0, []
def do_poll(idle):
    mask, blk = g(0), g(1); stats["polls"] += 1; now = vclock[0]; vclock[0] = max(now + 1, min(g(2) if idle else now + 1, now + 20))
    def finish():
        r, d = poll_event(mask); 
        if d: wr(blk, *d)
        s(0, r)
    def pump(*_):
        rate = RATES[snd["rate"] - 1]
        if snd["handler"] > 1 and snd["enable"] == 2 and snd["t"] + snd["size"] * 100 / rate <= vclock[0]:
            snd["t"] += snd["size"] * 100 / rate; n = snd["size"] * 4; u.mem_write(dma, b"\0" * n)
            def filled(regs, v): pcm.extend(u.mem_read(dma, n)); pump()
            call(snd["handler"], {0: snd["param"], 1: dma, 2: dma + n, 3: 2, 4: rate}, filled)
        else: finish()
    pump()
def wimp(n):
    global icons
    b = g(1); x = n - 0x400C0
    if x == 0: ver = g(0); s(0, 548); s(1, 0x1234); log("Wimp_Initialise", ver, name(g(2)) if 0 else st(g(2)))
    elif x == 1:
        v = [i32(rd(b + 4 * k)) for k in range(22)]; h = 0x20001 + len(wins) * 0x100; wins[h] = dict(b=v[:4], inval=False, spec=v, open=False)
        if v[21] != 0: bad("icon count")
        s(0, h)
    elif x == 2: icons += 1; s(0, icons); log("icon:", st(b + 24))
    elif x == 5:
        h = rd(b); v = [i32(rd(b + 4 * k)) for k in range(1, 8)]; w = wins.get(h)
        if not w: raise RoErr(0x282, "Illegal window handle")
        if v[2] <= v[0] or v[3] <= v[1]: bad("window size")
        moved = w["b"] != v[:4]; w["b"] = v[:4]; new = not w["open"]; w["open"] = True
        if new: order.append(h)
        if v[6] == -1: order.remove(h); order.append(h)
        if moved or new or v[6] == -1: repaint()
    elif x == 6:
        h = rd(b)
        if h in order: order.remove(h); wins[h]["open"] = False; repaint()
    elif x in (7, 0x21): do_poll(x == 0x21)
    elif x in (8, 9):
        h = rd(b); w = wins[h]["b"]; 
        cur[0] = h
        if not wins[h]["open"]: bad("redraw of closed window")
        wr(b + 4, *w, 0, 0, *w); s(0, 1)
    elif x == 0xA: s(0, 0)
    elif x == 0xB: h = rd(b); wr(b + 4, *wins[h]["b"], 0, 0, order[-1], 0)
    elif x == 0xF: wr(b, ptr[0], ptr[1], ptr[2], topmost(ptr[0], ptr[1]), -1)
    elif x == 0x12: caret[0] = g(0)
    elif x == 0x14:
        if b == 0xFFFFFFFF: menu[0] = None; return
        t = []; a = b + 28
        while True:
            f = rd(a); 
            if not rd(a + 8) & 0x100: bad("menu item not indirected")
            t.append(st(rd(a + 12))); a += 24
            if f & 0x80: break
        menu[0] = t; log("menu:", " | ".join(t))
    elif x == 0x1C: log("key passed on", g(0))
    elif x == 0x1D: log("Wimp_CloseDown")
    elif x == 0x27: log(f"message: event {g(0)} action {rd(b+16)} to {g(2)} your_ref {rd(b+12)}")
    elif x == 0x32: k = g(0); s(0, {3: 1, 5: 0x1234, 7: 548}.get(k, 0))
    else: raise RoErr(0x1E6, f"Unknown Wimp SWI {n:X}")
cur = [None]
def sprite():
    keep = []                                        # clip to the visible part, like the Wimp
    for h in order[order.index(cur[0]) + 1:]:
        a = wins[h]["b"]; x0, x1 = max(0, a[0] // 2), min(W, a[2] // 2)
        for y in range(max(0, H - a[3] // 2), min(H, H - a[1] // 2)):
            if x1 > x0: o = (y * W + x0) * 4; keep.append((o, bytes(fb[o:o + (x1 - x0) * 4])))
    plot()
    for o, d in keep: fb[o:o + len(d)] = d
def plot():
    op, a, sp = g(0) & 255, g(1), g(2)
    if op != 52: raise RoErr(1, "sprite op")
    stats["plots"] += 1; hd = struct.unpack("<IIII", u.mem_read(a, 16)); f = struct.unpack("<I12s7I", u.mem_read(sp, 44)); sw, sh = f[2] + 1, f[3] + 1
    if hd[2] != 16 or hd[3] != hd[0] or f[0] != 44 + sw * sh * 4 or f[8] >> 27 != 6 or sp != a + 16: bad("sprite layout")
    k = rd(g(6)); px = bytes(u.mem_read(sp + f[6], sw * sh * 4)); X = i32(g(3)) // 2; Y = H - i32(g(4)) // 2 - sh * k
    for y in range(sh):
        row = px[y * sw * 4:(y + 1) * sw * 4]
        if k > 1: row = b"".join(row[i:i + 4] * k for i in range(0, len(row), 4))
        x0 = max(0, -X); x1 = min(sw * k, W - X)
        for j in range(k):
            yy = Y + y * k + j
            if 0 <= yy < H and x1 > x0: o = (yy * W + X + x0) * 4; fb[o:o + (x1 - x0) * 4] = row[x0 * 4:x1 * 4]
def cli(c):
    c = c.strip(); l = c.split(); k = l[0].lower() if l else ""
    if k == "rmensure": 
        if not any(m.title.lower() == l[1].lower() for m in mods):
            if len(l) > 3 and l[3].lower() == "error": raise RoErr(0x100, " ".join(l[4:]))
            raise RoErr(0xD6, "not found")
    elif k == "cdir": os.makedirs(host(l[1]), exist_ok=True); log("*" + c)
    else: raise RoErr(0xFE, f"Bad command {c}")
def swi(n):
    if n == 0x0F1A5: came_back(); return
    if n == 0x6F: return swi(g(10) & ~0x20000)
    if n == 0x71: return swi(g(12) & ~0x20000)
    used[n] += 1
    if TRACE == '2': log(f'SWI {n:X} from {g(15):X} lr {g(14):X} ' + ' '.join(f'{g(k):X}' for k in range(5)))
    for m in mods:
        if m.chunk <= n < m.chunk + 64:
            def done(regs, v):
                for k in range(10): s(k, regs[k])
                flags(v)
            return call(m.handler, {k: g(k) for k in range(10)}, done, m.priv, n - m.chunk)
    if 0x400C0 <= n < 0x40100: return wimp(n)
    if n == 0x00: sys.stdout.write(chr(g(0) & 255))
    elif n == 0x02: log("OUT:", st(g(0), 1)); 
    elif n == 0x03: log("")
    elif n == 0x05: cli(st(g(0)))
    elif n == 0x06:
        a, x, y = g(0), g(1), g(2)
        if a == 129 and x == 0 and y == 255: s(1, 0xAA)
        elif a == 121: s(1, 0)
        elif a in (229, 124, 126, 200, 138, 21, 4, 219, 221, 225): s(1, 0)
        else: log("OS_Byte", a, x, y); s(1, 0)
    elif n == 0x08:
        op, h = g(0), None; p = st(g(1)); h = host(p); i = info(h)
        if op in (5, 17, 13, 15, 20, 21, 23):
            if i:
                s(0, i[0]); s(2, i[1]); s(3, i[2]); s(4, i[3]); s(5, i[4])
                if op >= 20: s(6, i[1] >> 8 & 0xFFF if i[0] == 1 else 0x1000)
            else: s(0, 0)
        elif op == 8: os.makedirs(h, exist_ok=True)
        elif op in (11, 0x0B): open(h, "wb").close()
        elif op == 6: 
            if i: os.remove(h); s(0, 1)
            else: s(0, 0)
        elif op in (1, 2, 3, 4, 9, 18): pass
        else: raise RoErr(1, f"OS_File {op}")
        if TRACE: log("OS_File", op, p, "->", g(0))
    elif n == 0x09:
        op, h = g(0), g(1)
        if op == 254 or op == 255: s(0, 0 if op == 255 else 0) ; 
        elif h == 0 and op == 0: s(0, 105)
        else:
            f = files.get(h)
            if not f: raise RoErr(0xDE, "Channel")
            if op == 0: s(2, f.tell())
            elif op == 1: f.seek(g(2))
            elif op == 2: p = f.tell(); f.seek(0, 2); s(2, f.tell()); f.seek(p)
            elif op == 3: f.truncate(g(2))
            elif op == 5: p = f.tell(); f.seek(0, 2); s(2, 1 if p >= f.tell() else 0); f.seek(p)
            elif op == 7: 
                nm = canon_of[h].encode("latin-1") + b"\0"
                if g(2) and i32(g(5)) >= len(nm): u.mem_write(g(2), nm)
                s(5, i32(g(5)) - len(nm) + (1 if not g(2) else 1))
            elif op in (4, 6, 9): s(2, 1 << 20)
            else: raise RoErr(1, f"OS_Args {op}")
    elif n == 0x0C:
        op = g(0); f = files.get(g(1)); k = g(3)
        if op in (1, 2, 3, 4):
            if not f: raise RoErr(0xDE, "Channel")
            if op in (1, 3): f.seek(g(4))
            if op in (3, 4): d = f.read(k); u.mem_write(g(2), d); s(2, g(2) + len(d)); s(3, k - len(d)); s(4, f.tell()); flags(C if len(d) < k else 0); return
            f.write(bytes(u.mem_read(g(2), k))); s(2, g(2) + k); s(3, 0); s(4, f.tell())
        elif op in (9, 10, 11, 12):
            h = host(st(g(1))); 
            if not os.path.isdir(h): raise RoErr(0xD6, "Not found")
            es = sorted(os.listdir(h), key=str.lower); at = i32(g(4)); a = g(2); end = a + g(5); c = 0
            while at < len(es) and c < k:
                e = es[at]; i = info(os.path.join(h, e)); nm = (e[:-4] if len(e) > 4 and e[-4] == "," else e).replace(".", "/").encode("latin-1", "replace") + b"\0"
                hd = b"" if op == 9 else struct.pack("<5I", i[1], i[2], i[3], i[4], i[0]) if op == 10 else struct.pack("<6I", i[1], i[2], i[3], i[4], i[0], i[1] >> 8 & 0xFFF)
                r = hd + nm; 
                if op != 9: r += b"\0" * (-len(r) % 4)
                if a + len(r) > end: break
                u.mem_write(a, r); a += len(r); at += 1; c += 1
            s(3, c); s(4, -1 if at >= len(es) else at)
        else: raise RoErr(1, f"OS_GBPB {op}")
    elif n == 0x0D:
        op = g(0) 
        if op == 0:
            f = files.pop(g(1), None)
            if f: f.close()
        else:
            p = st(g(1)); h = host(p); i = info(h)
            if TRACE: log("OS_Find", hex(op), p, "->", h, i and i[0])
            if op & 0xC0 in (0x40, 0xC0) and not i or i and i[0] == 2:
                if op & 8: raise RoErr(0x100D6, f"File '{p}' not found")
                s(0, 0); return
            if op & 0xC0 == 0x80 and not os.path.isdir(os.path.dirname(h)): raise RoErr(0xD6, f"Not found: {p}")
            f = open(h, {0x40: "rb", 0x80: "w+b", 0xC0: "r+b"}[op & 0xC0]); nexth[0] += 1; files[nexth[0]] = f; canon_of[nexth[0]] = canon(p); s(0, nexth[0])
    elif n == 0x10: s(0, ENVT); s(1, HIMEM); s(2, ENVT + 0x800)
    elif n == 0x11: log("OS_Exit code", g(2) if g(1) == 0x58454241 else 0); raise Halt()
    elif n in (0x13, 0x14, 0x40): pass
    elif n == 0x16:
        u.reg_write(UC_ARM_REG_CPSR, (u.reg_read(UC_ARM_REG_CPSR) & ~0x1F) | 0x13); s(13, SVC_SP); s(15, pc_after[0])
    elif n == 0x1E:
        op = g(0)
        if op == 6: a = claim(g(3)); s(2, a)
        elif op == 7: 
            if g(2) not in blocks: raise RoErr(1, "bad RMA free")
        elif op == 13: a = claim(g(3)); u.mem_write(a, bytes(u.mem_read(g(2), min(blocks.get(g(2), 0), g(3))))); s(2, a)
        elif op == 18:
            t = name(g(1)); m = next((m for m in mods if m.title.lower() == t.lower()), None)
            if not m: raise RoErr(0x102, f"Module {t} not found")
            s(1, 1); s(2, 0); s(3, m.base); s(4, rd(m.priv))
        else: raise RoErr(1, f"OS_Module {op}")
    elif n == 0x21: raise RoErr(1, "OS_ReadUnsigned")
    elif n == 0x23:
        nm = name(g(0)).lower(); keys = sorted(V_, key=str.lower)
        if "*" in nm or "#" in nm:
            if g(3): keys = [k for k in keys if k.lower() > st(g(3)).lower()]
            m = next((k for k in keys if fnmatch.fnmatchcase(k.lower(), nm.replace("#", "?"))), None)
        else: m = next((k for k in keys if k.lower() == nm), None)
        if m is None: s(2, 0); s(3, 0); raise RoErr(0x124, "System variable not found")
        if m not in vnames: vnames[m] = claim(len(m) + 1); u.mem_write(vnames[m], m.encode() + b"\0")
        v = V_[m].encode("latin-1"); s(3, vnames[m]); s(4, 0)
        if i32(g(2)) < len(v):
            neg = i32(g(2)) < 0; k = 0 if neg else g(2)
            u.mem_write(g(1), v[:k]) if k else None; s(2, ~len(v) if neg else k); raise RoErr(0x1E4, "Buffer overflow")
        u.mem_write(g(1), v); s(2, len(v))
    elif n == 0x24: V_[name(g(0))] = st(g(1)) if i32(g(2)) >= 0 else ""
    elif n == 0x29:
        op = g(0)
        if op == 37:
            c = canon(st(g(1))).encode("latin-1"); sz = i32(g(5))
            if g(2) and sz > len(c): u.mem_write(g(2), c + b"\0")
            s(5, sz - len(c))
        elif op in (0, 10, 25): 
            if op == 0: log("dir", st(g(1)))
        else: raise RoErr(1, f"OS_FSControl {op}")
    elif n == 0x2E: sprite()
    elif n == 0x31:
        a, b = g(0), g(1); t = {4: 1, 5: 1, 9: 5, 11: W - 1, 12: H - 1}
        while i32(rd(a)) >= 0: wr(b, t[rd(a)]); a += 4; b += 4
    elif n == 0x33: pass
    elif n == 0x43056:                                # Territory character tables
        f = [lambda c: c < 32 or c == 127, lambda c: chr(c).isupper(), lambda c: chr(c).islower(), lambda c: chr(c).isalpha(), lambda c: 32 < c < 127 and not chr(c).isalnum(), lambda c: c == 32 or 9 <= c <= 13, lambda c: 48 <= c <= 57, lambda c: chr(c) in "0123456789abcdefABCDEF"]
        k = g(1); b = bytearray(32)
        for c in range(256):
            if k < 8 and f[k](c): b[c >> 3] |= 1 << (c & 7)
        a = claim(32); u.mem_write(a, bytes(b)); s(0, a)
    elif n in (0x43057, 0x43058):
        a = claim(256); t = [chr(c).lower() if n == 0x43057 else chr(c).upper() for c in range(256)]
        u.mem_write(a, bytes(ord(x) if len(x) == 1 and ord(x) < 256 else c for c, x in enumerate(t))); s(0, a)
    elif n == 0x5E: s(0, 0); s(1, 0)
    elif n == 0x5C: a = g(0); d = da.get(a, [0, 0]); s(0, d[0]); s(1, d[1]); s(2, d[2] if a in da else 0)
    elif n == 0x3A: flags(0)
    elif n == 0x42: s(0, vclock[0])
    elif n == 0x51: s(0, 4096); s(1, 262144)
    elif n == 0x56: pass
    elif n == 0x2B: e = g(0); raise RoErr(rd(e), st(e + 4))
    elif n == 0x66:
        op = g(0)
        if op == 0:
            mx = i32(g(5)); mx = 32 << 20 if mx < 0 else mx; mx = (max(mx, g(2)) + 0xFFFF) & ~0xFFFF; num = 200 + len(da_all); da_all.append(num); base = datop[0]; datop[0] += mx + 0x10000
            if datop[0] > DA + DASZ: raise RoErr(1, "no address space")
            da[num] = [base, g(2), mx]; s(1, num); s(3, base); s(5, mx)
            if TRACE: log("dynamic area", st(g(8)), g(2), mx)
        elif op == 1: da.pop(g(1), None)
        elif op == 2: d = da[g(1)]; s(2, d[1]); s(3, d[0]); s(4, 0x80); s(5, d[2])
        else: raise RoErr(1, f"OS_DynamicArea {op}")
    elif n == 0x2A:
        d = da[g(0)]; ch = (abs(i32(g(1))) + 4095 & ~4095) * (1 if i32(g(1)) >= 0 else -1)
        if not 0 <= d[1] + ch <= d[2]: raise RoErr(1, "Unable to move memory")
        d[1] += ch; s(1, abs(ch))
    elif n == 0x07:
        op = u.mem_read(g(1), 1)[0]
        if g(0) == 14 and op == 3: u.mem_write(g(1), struct.pack("<Q", int((time.time() + 2208988800) * 100))[:5])
        else: log("OS_Word", g(0), op)
    elif n == 0x6D:
        if g(0): raise RoErr(1, "OS_PlatformFeatures")
        s(0, 0); s(1, 0)
    elif n == 0x6C: raise RoErr(1, "OS_Hardware")
    elif n == 0x58EC0: s(0, 0x3A)                     # VFPSupport_Version etc.
    elif n == 0x58EC1: 0
    elif n == 0x41506: pass
    elif 0x40140 <= n < 0x401C0:
        x = n - 0x40140
        if x == 0: o = snd["size"]; snd["size"] = g(1) or o; log("Sound_Configure", snd["size"]); s(0, 1); s(1, o); s(2, 48); s(3, 0); s(4, 0)
        elif x == 1: o = snd["enable"]; snd["enable"] = g(0) or o; s(0, o); snd["t"] = vclock[0]
        elif x == 4: s(0, 1); s(1, 1)
        elif x == 5: o = snd["handler"], snd["param"]; 
        if x == 5 and g(0) == 1: snd["handler"], snd["param"] = g(1), g(2); s(1, o[0]); s(2, o[1])
        if x == 6:
            op = g(0)
            if op == 0: s(1, 4)
            elif op == 1: s(1, snd["rate"]); s(2, RATES[snd["rate"] - 1] << 10)
            elif op == 2: s(2, RATES[g(1) - 1] << 10)
            elif op == 3: snd["rate"] = g(1); log("Sound rate", RATES[g(1) - 1])
        if x == 0x40: o = snd["vol"]; s(0, o)
    elif n in VFP: VFP[n]()
    else:
        m = f"Unknown SWI &{n:X} at {g(15):X}"
        if n not in seen: seen.add(n); log(m)
        raise RoErr(0x1E6, m)
vnames = {}; canon_of = {}; seen = set(); VFP = {}
VS = 0x58EC0
def feat(): s(0, 0); s(1, 0x10110222); s(2, 0x11111111 & 0xFFF0FFFF)
VFP[VS + 0] = lambda: s(0, 280)
def flags(v): u.reg_write(UC_ARM_REG_CPSR, (u.reg_read(UC_ARM_REG_CPSR) & ~(V | C)) | v)
def hook(uc, intno, _):
    pc = g(15); pc_after[0] = pc
    if intno != 2: bad(f"CPU exception {intno} at {pc:X}"); dump(); uc.emu_stop(); return
    n = rd(pc - 4) & 0xFFFFFF; x = n & 0x20000; n &= ~0x20000
    if n not in (0x6F, 0x71, 0xF1A5) : flags(0)
    if n in (0x6F, 0x71): flags(0); x = 1
    try: swi(n)
    except RoErr as e:
        
        if hasattr(e, "block"): s(0, e.block)
        else: wr(errbuf, e.n); u.mem_write(errbuf + 4, e.m.encode("latin-1", "replace")[:250] + b"\0"); s(0, errbuf)
        flags(V)
        if TRACE: log(f"  error from {n:X}: {e.m}")
        if not x: bad(f"unhandled error from SWI &{n:X}: {e.m}"); dump(); uc.emu_stop()
    except Halt: uc.emu_stop()
    except Exception as e:
        import traceback; traceback.print_exc(); bad(f"emulator bug in SWI &{n:X}"); dump(); uc.emu_stop()
def dump(): log(" ".join(f"r{k}={g(k):X}" for k in range(16)), f"cpsr={u.reg_read(UC_ARM_REG_CPSR):X}")
def badmem(uc, acc, addr, size, val, _): bad(f"bad memory access {acc} at {addr:X} from {g(15):X}"); dump(); return False
u.hook_add(UC_HOOK_INTR, hook); u.hook_add(UC_HOOK_MEM_INVALID, badmem)
wr(STUB, 0xEF00F1A5)
if os.environ.get("ALIGN"):
    v = u.reg_read(UC_ARM_REG_CP_REG, (15, 0, 0, 1, 0, 0, 0)); u.reg_write(UC_ARM_REG_CP_REG, (15, 0, 0, 1, 0, 0, 0, v | 2 | 1 << 22)); log("alignment checking on", hex(u.reg_read(UC_ARM_REG_CP_REG, (15, 0, 0, 1, 0, 0, 0))))
icount = [0]
if os.environ.get("COUNT"): u.hook_add(UC_HOOK_BLOCK, lambda uc, a, size, d: icount.__setitem__(0, icount[0] + size // 4))
u.reg_write(UC_ARM_REG_C1_C0_2, u.reg_read(UC_ARM_REG_C1_C0_2) | 0xF << 20); u.reg_write(UC_ARM_REG_FPEXC, 1 << 30)
def changeenv():
    k = g(0); o = env.get(k, (HIMEM if k == 14 else 0, 0, 0)); 
    if g(1): env[k] = (g(1), g(2) or o[1], g(3) or o[2])
    s(1, o[0]); s(2, o[1]); s(3, o[2])
env = {}; pc_after = [0]
VFP[0x40] = changeenv
_swi = swi
def swi(n):
    if n == 0x40: used[n] += 1; return changeenv()
    if n == 0x12: return None
    if n == 0x2B:
        e = RoErr(rd(g(0)), st(g(0) + 4)); e.block = g(0); raise e
    if n >= 0x58EC0 and n < 0x58F00:
        used[n] += 1; x = n - 0x58EC0; 
        if x == 0: s(0, 280)
        elif x in (1, 3): s(0, g(2) if x == 1 else 0)
        elif x == 6: s(0, 0)
        elif x == 7: s(0, 5)
        elif x == 8: feat()
        elif x != 2: log(f'VFPSupport {x} r0={g(0):X} r1={g(1):X} r2={g(2):X} from {g(14):X}')
        return
    return _swi(n)
# ---- start modules, then the program
def run_mod(path):
    m = load_mod(path); ok = []
    if m.init != m.base:
        cs = u.context_save(); s(15, 0x8000); call(m.init, {10: ENVT + 0x900}, lambda r, v: (ok.append(v), u.emu_stop()), m.priv, 0); u.emu_start(m.init, 0xFFFFFFFC); u.context_restore(cs)
        if not ok or ok[0]: bad("module init failed: " + m.title)
    log("module", m.title, "loaded")
if __name__ == "__main__":
    args = "HostFS::Test.$.!MagicAmp.!RunImage " + " ".join(sys.argv[3:])
    u.mem_write(ENVT, args.strip().encode("latin-1") + b"\0"); u.mem_write(ENVT + 0x800, b"\0" * 8)
    for p in MODS: run_mod(p)
    img = open(host("<MagicAmp$Dir>.!RunImage"), "rb").read(); u.mem_write(0x8000, img); u.reg_write(UC_ARM_REG_CPSR, 0x10)
    s(13, 0); t0 = time.time()
    try: u.emu_start(0x8000, 0xFFFFFFFC)
    except UcError as e: bad(f"CPU stopped: {e}"); dump()
    log(f"polls {stats['polls']}, plots {stats['plots']}, virtual {(vclock[0]-100000)/100:.1f}s, host {time.time()-t0:.1f}s, sound {len(pcm)/176400:.2f}s"); open("/tmp/ro.pcm", "wb").write(pcm)
    log("RESULT:", "OK" if not problems else f"{len(problems)} problems")
