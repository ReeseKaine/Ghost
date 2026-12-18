"""
make_hd_pack.py -- a "palette" graphics pack (4x, 32x32 per tile) from the player's own copies of
Gauntlet (Xbox Live Arcade) and Gauntlet 4 (Mega Drive).

The XBLA version redraws every arcade Gauntlet tile at 4x (sheets pf360 / lowerSprite360 /
upperSprite360 in classic/gaunt.sr). Gauntlet 4's tiles that are the SAME picture as an arcade tile
(up to flips and recolouring), or nearly the same (at most 8 of 64 pixels differ: those keep Gauntlet 4's pixel,
enlarged; only when one arcade tile fits best), get that HD picture. Plain tiles (1-2 colours) are left alone. Pack pictures of kind "palette" (pack.txt "colours = palette") are keyed by the tile's SHAPE and store
shape-colour numbers, so the game's current palette colours them as it draws (level colours, player colours,
recoloured walls, fades all keep working):
  shape of a tile = its 64 pixels with the colours renumbered 0, 1, 2... in order of first appearance;
  file tile_XXXXXXXX.png / sprite_XXXXXXXX.png, XXXXXXXX = CRC32(the shape packed like a tile, 32 bytes + byte 0);
  R = shape-colour number x 17, G = shade (128 normal, more = lighter, less = darker), B 255 = a see-through shadow
  (what is behind is darkened by G/128), A < 128 = the game's own pixel.
Usage: python3 -I make_hd_pack.py <gauntlet4.bin> <XBLA package file> <out folder, e.g. host/win/packs/xbla_hd> [--upscale] [--scale2x]
--upscale: every other cartridge tile is enlarged too (xBR to 4x, on the colour numbers: no colours are mixed, so they
still follow the game's palette) -- the pack then covers all of Gauntlet 4's cartridge tiles.
Tengen's changed pixels in near-matched tiles are always enlarged the same way (not as 4x4 blocks).
The enlarger is the game's own (host/g4upscale.cpp xbr, Hyllian's level-2 xBR corner rules; since 2026-12-16);
--scale2x: the old one (Scale2x twice), to compare.
The output is made from the player's own copies: never share or upload it.
"""
import os, struct, sys, zlib
import numpy as np
from PIL import Image

rom_path, xbla_path, out = sys.argv[1:4]
UPSCALE = "--upscale" in sys.argv[4:]
SCALE2X = "--scale2x" in sys.argv[4:]
rom = open(rom_path, "rb").read()

# ---------------------------------------------------------------- the XBLA package (STFS "LIVE")
pkg = open(xbla_path, "rb").read()
if pkg[:4] not in (b"LIVE", b"PIRS", b"CON "): raise SystemExit("not an Xbox 360 package")
def fix(b): return b + ((b // 0xAA) + 1 if b >= 0xAA else 0) + ((b // 0x70E4) + 1 if b >= 0x70E4 else 0)
def blk(b): o = 0xC000 + fix(b) * 0x1000; return pkg[o:o + 0x1000]
files = {}
t = blk(0)
for i in range(0, 0x1000, 0x40):
    e = t[i:i + 0x40]
    if not e[0]: break
    nl = e[0x28] & 0x3F
    files[e[:nl].decode("latin1").lower()] = (e[0x28] >> 6, int.from_bytes(e[0x29:0x2C], "little"),
                                             int.from_bytes(e[0x2F:0x32], "little"), struct.unpack(">I", e[0x34:0x38])[0])
if "gaunt.sr" not in files: raise SystemExit("classic/gaunt.sr not found in the package")
fl, nb, sb, size = files["gaunt.sr"]
if not fl & 1: raise SystemExit("gaunt.sr is not stored in one piece (not supported)")
sr = b"".join(blk(sb + k) for k in range(nb))[:size]
n, _, hs = map(int, sr[:64].split(b"\n")[0].split()[:3])
member = {}
for line in sr[:hs].split(b"\n")[1:n + 1]:
    p = line.split()
    member[p[5].decode().lower()] = sr[hs + int(p[0]):hs + int(p[0]) + int(p[1])]
pm = member["pfmobrom.gau"]                               # arcade tiles, one byte a pixel, 8x8
SHEETS = {k: member[k + ".bin"] for k in ("pf360", "lowersprite360", "uppersprite360")}
ALPHA = member["alpha360.bin"]                            # the arcade's text font at 4x: 1024 wide, cells 0-0x1FF

def hd_cell(t):
    """HD 32x32 cell for arcade tile t (MAME chip order 111..118), or None"""
    if t < 0x800: s, c = "uppersprite360", t
    elif t < 0xC00: s, c = "pf360", t - 0x800
    elif 0x1000 <= t < 0x160F: s, c = "lowersprite360", t - 0x1000
    elif t >= 0x1800: s, c = "uppersprite360", 0x800 + t - 0x1800
    else: return None
    d = SHEETS[s]; cy, cx = divmod(c, 32)
    cell = [d[(cy * 32 + y) * 1024 + cx * 32 + x] for y in range(32) for x in range(32)]
    return cell if any(cell) else None
def ref(t): o = (t ^ 0x800) * 64; return list(pm[o:o + 64])   # XBLA's copy of arcade tile t (0 = see-through)

# ---------------------------------------------------------------- matching
# A Gauntlet 4 tile takes the arcade tile (any flip) whose pixels agree best once the colours are paired up (each
# arcade colour -> the Gauntlet 4 colour it most often sits under); at most MAX_DIFF of the 64 pixels may differ.
# A differing pixel (Tengen's own edit) keeps Gauntlet 4's pixel over its whole 4x4 block in the HD picture.
MAX_DIFF = 8
def flip(px, f, w=8):
    return [px[(w - 1 - y if f & 2 else y) * w + (w - 1 - x if f & 1 else x)] for y in range(w) for x in range(w)]
HI = [i for i in range(64) if i % 8 != 7]
def feat(p):                                              # see-through mask + "same as right/below neighbour"
    b = [1 if v else 0 for v in p] + [1 if p[i] == p[i + 1] else 0 for i in HI] + [1 if p[i] == p[i + 8] else 0 for i in range(56)]
    return np.packbits(np.array(b + [0] * 16, dtype=np.uint8)).view(">u8").astype(np.uint64)
cand = []; F = []
for t in range(8192):
    r = ref(t)
    if len(set(r)) < 2 or hd_cell(t) is None: continue
    for f in range(4):
        rf = flip(r, f); cand.append((t, f, rf)); F.append(feat(rf))
F = np.array(F)
def pairing(r, p):
    votes = {}
    for a, b in zip(r, p): votes.setdefault(a, {}).setdefault(b, 0); votes[a][b] += 1
    cmap = {a: max(v, key=v.get) for a, v in votes.items()}
    return cmap, sum(cmap[a] == b for a, b in zip(r, p))
def best_match(p):
    """the best arcade tile, or None: plain tiles (1-2 colours) match too many arcade tiles by chance, and a near
    match must have a single best arcade tile"""
    if len(set(p)) < 3: return None
    d = np.bitwise_count(F ^ feat(p)).sum(axis=1)
    best = None; ties = set()
    for k in np.argsort(d, kind="stable")[:24]:
        t, f, r = cand[k]
        cmap, agree = pairing(r, p)
        if best is None or agree > best[0]: best = (agree, t, f, cmap); ties = {t}
        elif agree == best[0]: ties.add(t)
    if not best or best[0] < 64 - MAX_DIFF: return None
    if best[0] < 64 and len(ties) > 1: return None
    return best

def g4px(o):
    p = []
    for b in rom[o:o + 32]: p += [b >> 4, b & 15]
    return p
def plaus(p):
    if len(set(p)) <= 1: return False
    eq = sum(p[i] == p[i + 1] for i in range(64) if i % 8 != 7) / 56
    return eq > 0.45 and sum(p[i] == p[i + 8] for i in range(56)) / 56 > 0.35
SHADE = [255, 192, 128, 77, 41]                           # XBLA shade steps 0-4 (measured from its palettes)

def shape(p):                                             # colours renumbered by first appearance
    m = {}; return [m.setdefault(v, len(m)) for v in p], m
def scale2x(px, w):
    """Scale2x (EPX) on colour numbers: w x w -> 2w x 2w, edges repeat"""
    out = [0] * (4 * w * w)
    g = lambda x, y: px[min(max(y, 0), w - 1) * w + min(max(x, 0), w - 1)]
    for y in range(w):
        for x in range(w):
            P, A, B, C, D = g(x, y), g(x, y - 1), g(x + 1, y), g(x - 1, y), g(x, y + 1)
            e0 = A if C == A and C != D and A != B else P
            e1 = B if A == B and A != C and B != D else P
            e2 = C if D == C and D != B and C != A else P
            e3 = D if B == D and B != A and D != C else P
            o = 2 * y * 2 * w + 2 * x
            out[o], out[o + 1], out[o + 2 * w], out[o + 2 * w + 1] = e0, e1, e2, e3
    return out
def xbr(px, w, n):
    """xBR (Hyllian's level-2 corner rules) on colour numbers: w x w -> wn x wn, edges repeat, no colours mixed.
    The same as host/g4upscale.cpp xbr() (the game's Upscaled pack), so both make the same pictures."""
    def at(x, y, r, dx, dy):
        ex, ey = ((dx, dy), (-dy, dx), (-dx, -dy), (dy, -dx))[r]
        x = min(max(x + ex, 0), w - 1); y = min(max(y + ey, 0), w - 1)
        return px[y * w + x]
    XD = lambda a, b: int(a != b)
    out = [0] * (w * n * w * n)
    for y in range(w):
        for x in range(w):
            E = px[y * w + x]; kind = [0] * 4; col = [0] * 4
            for r in range(4):                            # the window turned so that this corner is the bottom-right one
                B, C, D, F = at(x, y, r, 0, -1), at(x, y, r, 1, -1), at(x, y, r, -1, 0), at(x, y, r, 1, 0)
                G, H, I = at(x, y, r, -1, 1), at(x, y, r, 0, 1), at(x, y, r, 1, 1)
                F4, I4, H5, I5 = at(x, y, r, 2, 0), at(x, y, r, 2, 1), at(x, y, r, 0, 2), at(x, y, r, 1, 2)
                if E == F or E == H: continue
                e = XD(E, C) + XD(E, G) + XD(I, H5) + XD(I, F4) + 4 * XD(H, F)
                ii = XD(H, D) + XD(H, I5) + XD(F, I4) + XD(F, B) + 4 * XD(E, I)
                if not (e < ii and ((F != B and H != D) or (E == I and F != I4 and H != I5) or E == G or E == C)): continue
                col[r] = F if F == H else (F if XD(E, F) <= XD(E, H) else H)
                kind[r] = 1
                if 2 * XD(F, G) <= XD(H, C) and E != G and D != G: kind[r] |= 2
                if XD(F, G) >= 2 * XD(H, C) and E != C and B != C: kind[r] |= 4
            for j in range(n):
                for i in range(n):
                    cu = (i + .5) / n - .5; cv = (j + .5) / n - .5; v = E
                    for r in range(4):
                        if not kind[r]: continue
                        a, b = ((cu, cv), (cv, -cu), (-cu, -cv), (-cv, cu))[r]
                        a += .5; b += .5
                        if a + b > 1.49 or ((kind[r] & 2) and a / 2 + b > 1.01) or ((kind[r] & 4) and a + b / 2 > 1.01):
                            v = col[r]; break
                    out[(y * n + j) * (w * n) + x * n + i] = v
    return out
def scale4x(px):                                          # 8x8 -> 32x32
    return scale2x(scale2x(px, 8), 16) if SCALE2X else xbr(px, 8, 4)
def make_up(p, raw=False):
    """the upscaled picture of tile p (shape-colour numbers, or the cartridge's numbers when raw)"""
    lab = {v: v for v in range(16)} if raw else shape(p)[1]
    up = scale4x(p); img = bytearray(32 * 32 * 4)
    for i, v in enumerate(up):
        img[4 * i:4 * i + 4] = bytes((lab[v] * 17, 128, 0, 255))
    return Image.frombytes("RGBA", (32, 32), bytes(img))
def make(p, t, f, cmap, T=None, raw=False):
    """the HD picture for Gauntlet 4 tile p (arcade tile t, flip f, colour pairing cmap); T = the game's recolouring
    table when it copies the tile into video memory (floors, walls), so the labels are those of the recoloured tile"""
    if T is None: T = list(range(16))
    lab = shape([T[v] for v in p])[1]
    lab = {v: lab[T[v]] for v in range(16) if T[v] in lab}
    if raw: lab = {v: v for v in range(16)}               # the cartridge's own colour numbers (floors, walls)
    r = flip(ref(t), f)
    hd = flip(hd_cell(t), f, 32)
    up = scale4x(p)                                       # for Tengen's changed pixels
    img = bytearray(32 * 32 * 4)
    for i, v in enumerate(hd):
        j = (i // 32 // 4) * 8 + (i % 32) // 4           # the 8x8 pixel under this HD pixel
        g = p[j]
        if cmap.get(r[j]) != g:                           # Tengen changed this pixel: Gauntlet 4's own, enlarged
            img[4 * i:4 * i + 4] = bytes((lab[up[i]] * 17, 128, 0, 255))
            continue
        if not v: continue
        h, c = v >> 4, v & 15
        h = min(4, h + 1 if c == 1 else h)
        idx = cmap.get(c, g)
        if idx == 0:
            if c == 1 and r[j] == 0: img[4 * i:4 * i + 4] = bytes((0, 64, 255, 255))   # drop shadow
            continue
        img[4 * i:4 * i + 4] = bytes((lab[idx] * 17, SHADE[h], 0, 255))
    return Image.frombytes("RGBA", (32, 32), bytes(img))

os.makedirs(out, exist_ok=True)
done = set(); count = 0
for base in range(0, len(rom), 0x2000):
    phases = []                                           # tile data starts at either offset (both may occur in a block)
    for ph in (0, 0x16):
        r = [plaus(g4px(o)) for o in range(base + ph, base + 0x2000, 32) if len(set(g4px(o))) > 1]
        if r and sum(r) / len(r) >= 0.4: phases.append(ph)
    for o in [o for ph in phases for o in range(base + ph, min(base + 0x2000 + ph, len(rom) - 32), 32)]:
        p = g4px(o)
        if len(set(p)) < 2: continue
        sh = shape(p)[0]
        if max(sh) > 15: continue
        key = zlib.crc32(bytes(sh[k] << 4 | sh[k + 1] for k in range(0, 64, 2)) + b"\0")
        if key in done: continue
        hit = best_match(p)
        if not hit and not UPSCALE: done.add(key); continue
        im = make(p, *hit[1:]) if hit else make_up(p)
        # Gauntlet 4 mirrors some pictures in software as it copies them (the heroes facing right), so each picture
        # is also written for its mirrored / upside-down tile
        for f in range(4):
            q = flip(p, f); shq, mq = shape(q)
            kq = zlib.crc32(bytes(shq[k] << 4 | shq[k + 1] for k in range(0, 64, 2)) + b"\0")
            if kq in done: continue
            done.add(kq)
            imq = im.transpose(Image.FLIP_LEFT_RIGHT) if f & 1 else im
            if f & 2: imq = imq.transpose(Image.FLIP_TOP_BOTTOM)
            mp = shape(p)[1]; lut = {mp[v] * 17: mq[v] * 17 for v in mp}   # shape-colour numbers follow reading order
            px = bytearray(imq.tobytes())
            for i in range(0, len(px), 4):
                if px[i + 3] >= 128 and px[i + 2] < 128: px[i] = lut[px[i]]
            imq = Image.frombytes("RGBA", (32, 32), bytes(px))
            for kind in ("tile", "sprite"): imq.save(os.path.join(out, f"{kind}_{kq:08x}.png"))
        count += 1
# Floors and walls: Gauntlet 4 copies them into video memory through a 16-entry recolouring table per level look
# (0x1FF64, called from 0x1E094 / 0x1E0D8): floor type F (0-8) = tiles F*48.. (48) from 0x4AD56 with table
# 0x32950 + F*512 + colour*32; wall type W (0-5) = tiles 432 + W*40.. (38) with table 0x33B50 + W*512 + colour*32.
# The tables often merge colours (a wall top becomes one flat colour), so the game remembers each slot's cartridge
# tile and table (g4host.cpp ftile_hook): these pictures are keyed by the CARTRIDGE tile (CRC32 of its 32 bytes + 0x5A)
# and hold the cartridge's own colour numbers; the game sends them through the table, then the palette.
TILES = 0x4AD56
srcs = set()
for first, ntypes, stride, cnt in [(0, 9, 48, 48), (432, 6, 40, 38)]:
    for ty in range(ntypes):
        for k in range(cnt): srcs.add(TILES + (first + ty * stride + k) * 32)
for o in sorted(srcs):
    p = g4px(o)
    if len(set(p)) < 2: continue
    hit = best_match(p)
    if not hit and not UPSCALE: continue
    (make(p, *hit[1:], raw=True) if hit else make_up(p, raw=True)).save(os.path.join(out, f"tile_{zlib.crc32(rom[o:o + 32] + bytes([0x5A])):08x}.png"))
    count += 1
# The text font: Gauntlet 4 copies tiles 0-95 from 0x46D56 straight into VRAM 0x600 on (0x1FF12; g4host.cpp ptile_hook
# remembers the source). Each is matched against the XBLA's 4x arcade font (alpha360: cell i = arcade character i,
# values 0-3 = its pens), as the other tiles are, and keyed by its cartridge tile (+0x5A).
import collections
def acell(i):
    cy, cx = divmod(i, 32)
    return [ALPHA[(cy * 32 + y) * 1024 + cx * 32 + x] & 3 if ALPHA[(cy * 32 + y) * 1024 + cx * 32 + x] < 4 else 0
            for y in range(32) for x in range(32)]
fcand = []
for i in range(512):
    big = acell(i)
    small = [collections.Counter(big[(4 * y + j) * 32 + 4 * x + k] for j in range(4) for k in range(4)).most_common(1)[0][0]
             for y in range(8) for x in range(8)]
    if len(set(small)) < 2: continue
    for f in range(4): fcand.append((i, f, flip(small, f)))
def font_match(p):
    best = None; ties = set()
    for i, f, r in fcand:
        cmap, agree = pairing(r, p)
        if best is None or agree > best[0]: best = (agree, i, f, cmap); ties = {i}
        elif agree == best[0]: ties.add(i)
    if not best or best[0] < 64: return None             # letters: exact only (a near match left stray marks)
    return best
def make_font(p, i, f, cmap):
    r = [v for v in fcand_small(i, f)]
    hd = flip(acell(i), f, 32); up = scale4x(p); img = bytearray(32 * 32 * 4)
    for k, v in enumerate(hd):
        j = (k // 32 // 4) * 8 + (k % 32) // 4; g = p[j]
        c = up[k] if cmap.get(r[j]) != g else cmap.get(v, g)   # Tengen's changed pixels: enlarged
        img[4 * k:4 * k + 4] = bytes((c * 17, 128, 0, 255))
    return Image.frombytes("RGBA", (32, 32), bytes(img))
fsmall = {}
for i, f, r in fcand: fsmall[(i, f)] = r
def fcand_small(i, f): return fsmall[(i, f)]
fonts = 0
for k in range(96):
    o = 0x46D56 + k * 32; p = g4px(o)
    if len(set(p)) < 2: continue
    m = font_match(p)
    if not m: continue
    make_font(p, *m[1:]).save(os.path.join(out, f"tile_{zlib.crc32(rom[o:o + 32] + bytes([0x5A])):08x}.png"))
    fonts += 1
print(f"{fonts} font tiles from the XBLA font")
with open(os.path.join(out, "pack.txt"), "w") as fp:
    fp.write("name = XBLA HD (made from your own copies)\nscale = 4\ncolours = palette\n")
print(f"{count} tiles written to {out}")
# The heroes' frames (user 2026-12-02, HERO VIEWER): plain / ambiguous tiles matched through their frame's neighbours,
# then near-identical tiles (Tengen's 1-pixel edits) from their twins -- the two add-ons next to this script.
import subprocess
_here = os.path.dirname(os.path.abspath(__file__))
subprocess.run([sys.executable, "-I", os.path.join(_here, "hero_plainfill.py"), rom_path, xbla_path, out], check=False)
subprocess.run([sys.executable, "-I", os.path.join(_here, "hero_nearfill.py"), rom_path, out], check=False)
# ... and a picture per hero FRAME tile from its own arcade frame, looked up by cartridge address (user 2026-12-06)
subprocess.run([sys.executable, "-I", os.path.join(_here, "hero_frames.py"), rom_path, xbla_path, out], check=False)
# ... and the monsters' frames the same way (user 2026-12-07)
subprocess.run([sys.executable, "-I", os.path.join(_here, "monster_frames.py"), rom_path, xbla_path, out], check=False)
