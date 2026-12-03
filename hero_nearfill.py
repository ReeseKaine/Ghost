"""Fill holes in a palette pack's HERO frames: a hero tile with no sprite_*.png (any flip) gets one made from a
nearly identical hero tile that has one (<= MAXD of 64 pixels differ once colours are paired; differing pixels'
4x4 blocks become "the game's own pixel", alpha 0) -- as make_hd_pack.py does for near matches.
Usage: python3 -I hero_nearfill.py <gauntlet4.bin> <pack folder> [--dry]   (make_hd_pack.py runs it at the end)"""
import os, sys, zlib
from PIL import Image

rom = open(sys.argv[1], "rb").read(); pack = sys.argv[2]; DRY = "--dry" in sys.argv
MAXD = 4
L = lambda a: int.from_bytes(rom[a:a + 4], "big")
base = L(0x42F6)
frames = set()
for c in range(4):
    for f in range(8):
        for s in range(4): frames.add(L(0x35508 + c * 128 + f * 16 + s * 4) + base)
        for s in range(8): frames.add(L(0x34F08 + c * 256 + f * 32 + s * 4) + base)
        for s in range(4): frames.add(L(0x35308 + c * 128 + f * 16 + s * 4) + base)
    for s in range(16): frames.add(L(0x34E08 + c * 64 + s * 4) + base)
tiles = sorted({fr + 32 * t for fr in frames for t in range(9)})
def px(o):
    p = []
    for b in rom[o:o + 32]: p += [b >> 4, b & 15]
    return p
def flip(p, f): return [p[(7 - y if f & 2 else y) * 8 + (7 - x if f & 1 else x)] for y in range(8) for x in range(8)]
def shape(p):
    m = {}; return [m.setdefault(v, len(m)) for v in p]
def key(sh): return zlib.crc32(bytes(sh[k] << 4 | sh[k + 1] for k in range(0, 64, 2)) + b"\0")
have = {int(n[7:15], 16) for n in os.listdir(pack) if n.startswith("sprite_") and n.endswith(".png")}
def covered(p): return any(key(shape(flip(p, f))) in have for f in range(4))
donors = []                                           # (shape, key) of hero tiles with an HD picture
for o in tiles:
    p = px(o)
    for f in range(4):
        sh = shape(flip(p, f)); k = key(sh)
        if k in have: donors.append((sh, k))
made = 0
for o in tiles:
    p = px(o)
    if len(set(p)) < 3 or covered(p): continue
    best = None
    for fl in range(4):                                   # the tile in any flip vs the donors as the pack has them
        sh_f = shape(flip(p, fl))
        for dsh, dk in donors:
            votes = {}
            for a, b in zip(dsh, sh_f): votes.setdefault(a, {}).setdefault(b, 0); votes[a][b] += 1
            cmap = {a: max(v, key=v.get) for a, v in votes.items()}
            diff = sum(cmap[a] != b for a, b in zip(dsh, sh_f))
            if diff <= MAXD and (best is None or diff < best[0]): best = (diff, dsh, dk, cmap, sh_f)
    if not best: continue
    diff, dsh, dk, cmap, sh = best
    im = Image.open(os.path.join(pack, "sprite_%08x.png" % dk)).convert("RGBA"); S = im.width // 8
    out = im.copy(); pix = out.load()
    for y in range(im.height):
        for x in range(im.width):
            r, g, b, a = pix[x, y]
            if a >= 128 and b != 255: pix[x, y] = (cmap.get(r // 17, r // 17) * 17, g, b, a)
    for i, (a, b) in enumerate(zip(dsh, sh)):
        if cmap[a] != b and diff > 2:                   # Tengen's changed pixel: the game's own pixel there (1-2 stray
                                                        # pixels: the HD drawing as is -- a low-res dot showed in the hair)
            for yy in range(S):
                for xx in range(S): pix[(i % 8) * S + xx, (i // 8) * S + yy] = (0, 0, 0, 0)
    k = key(sh)
    print("tile %06x: from sprite_%08x (%d px differ) -> sprite_%08x.png" % (o, dk, diff, k))
    if not DRY: out.save(os.path.join(pack, "sprite_%08x.png" % k))
    have.add(k); made += 1
print(len(tiles), "hero tiles,", made, "pictures made")
