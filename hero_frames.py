"""
hero_frames.py -- XBLA HD pictures for every HERO FRAME tile, keyed by the tile's cartridge ADDRESS (user 2026-12-06,
HERO VIEWER: "black squares", "jagged / dislocated pixels", "garbled mess" in the Warrior, Wizard and Elf frames).

Why: make_hd_pack.py keys pictures by tile SHAPE. A shape often sits in several hero frames that the arcade drew
differently (145 hero shapes), and the matcher may take a look-alike tile from another arcade frame (same 8x8 pixels,
different HD drawing) -- the HD pieces then don't join. Here each Gauntlet 4 hero frame (3x3 tiles, stored column by
column) is matched to ITS arcade frame (3x3 tiles numbered row by row: base + 3*row + column, any flip; the frame's
tiles vote) and every tile takes the HD drawing of its own arcade tile. The game (g4host.cpp, hero_src_hook /
tile_key) knows which cartridge tile each hero VRAM tile was copied from and asks for the picture keyed by
CRC32("HERO" + address + 24 zero bytes + 0x48) first; the shape pictures stay as the fallback.

Tengen's edits: a tile whose pixels differ from its arcade tile in 1-2 places takes the HD drawing as it is (single
low-res pixels inside the HD art showed as black squares); 3-8 differing pixels: those 4x4 blocks are the game's own
pixel, enlarged (as make_hd_pack.py); more: no picture (the shape picture or the game's tile is used).
Colours: the pictures hold the game's own colour numbers (R = number x 17), not the shape numbers of other pictures.

Usage: python3 -I hero_frames.py <gauntlet4.bin> <XBLA package file> <pack folder> [<pack folder> ...]
Needs make_hd_pack.py next to it (its loading and matching code is used); make_hd_pack.py runs it at its end.
Made from the player's own copies: never share or upload the pack.
"""
import os, sys, zlib, collections
here = os.path.dirname(os.path.abspath(__file__))
src = open(os.path.join(here, "make_hd_pack.py")).read()
packs = sys.argv[3:]
sys.argv = sys.argv[:3] + [packs[0]]
exec(compile(src[:src.index("os.makedirs(out, exist_ok=True)")], "make_hd_pack.py", "exec"))

L = lambda a: int.from_bytes(rom[a:a + 4], "big"); B = L(0x42F6)
frames = set()
for c in range(4):
    for fc in range(8):
        for s in range(4): frames.add(L(0x35508 + c * 128 + fc * 16 + s * 4) + B)   # walk
        for s in range(8): frames.add(L(0x34F08 + c * 256 + fc * 32 + s * 4) + B)   # fight ($5C)
        for s in range(4): frames.add(L(0x35308 + c * 128 + fc * 16 + s * 4) + B)   # shoot ($5E)
    for s in range(16): frames.add(L(0x34E08 + c * 64 + s * 4) + B)                 # spin
def hero_key(addr): return zlib.crc32(b"HERO" + addr.to_bytes(4, "big") + bytes(24) + b"\x48")
def pos(k, f):                                            # G4 tile k (column-major) -> arcade offset under flip f
    tx, ty = k // 3, k % 3
    if f & 1: tx = 2 - tx
    if f & 2: ty = 2 - ty
    return 3 * ty + tx
def make_hero(p, t, f, cmap, keep_hd, cls_map):
    """the picture in the game's OWN colour numbers (R = colour x 17; g4host.cpp reads hero pictures that way): the HD
    drawing of arcade tile t; an arcade colour the 8x8 tile doesn't pair (the HD drawing is finer -- the Warrior's axe
    handle crosses a tile whose low-res pixels have none) takes the hero's usual partner for it (cls_map), not the
    game's see-through pixel beneath (that made holes: user 2026-12-06 "black squares"). Without keep_hd, pixels Tengen
    changed (3-8 of 64) keep the game's own pixel over their 4x4 block."""
    r = flip(ref(t), f); hd = flip(hd_cell(t), f, 32)
    img = bytearray(32 * 32 * 4)
    for i, v in enumerate(hd):
        j = (i // 32 // 4) * 8 + (i % 32) // 4
        g = p[j]
        if not keep_hd and cmap.get(r[j]) != g:           # Tengen's pixel: the game's own, as a 4x4 block
            if g: img[4 * i:4 * i + 4] = bytes((g * 17, 128, 0, 255))
            continue
        if not v: continue
        h, c = v >> 4, v & 15
        h = min(4, h + 1 if c == 1 else h)
        idx = cmap[c] if c in cmap else cls_map.get(c, g)
        if idx == 0:
            if c == 1 and r[j] == 0: img[4 * i:4 * i + 4] = bytes((0, 64, 255, 255))   # drop shadow
            continue
        img[4 * i:4 * i + 4] = bytes((idx * 17, SHADE[h], 0, 255))
    return Image.frombytes("RGBA", (32, 32), bytes(img))

cache = {}
def bm(o):
    if o not in cache:
        p = g4px(o); cache[o] = best_match(p) if len(set(p)) >= 3 else None
    return cache[o]
fclass = {}
for c in range(4):
    for fc in range(8):
        for s_ in range(4): fclass[L(0x35508 + c * 128 + fc * 16 + s_ * 4) + B] = c
        for s_ in range(8): fclass[L(0x34F08 + c * 256 + fc * 32 + s_ * 4) + B] = c
        for s_ in range(4): fclass[L(0x35308 + c * 128 + fc * 16 + s_ * 4) + B] = c
    for s_ in range(16): fclass[L(0x34E08 + c * 64 + s_ * 4) + B] = c
plan = []                                                  # (frame, tile k, address, arcade tile, flip, pixels)
for fr in sorted(frames):
    votes = collections.Counter()
    for k in range(9):
        m = bm(fr + 32 * k)
        if m: votes[(m[2], m[1] - pos(k, m[2]))] += 2 if m[0] == 64 else 1   # exact matches count double
    if not votes: plan.append((fr, None)); continue
    (f, base), n = votes.most_common(1)[0]
    for k in range(9):
        o = fr + 32 * k; p = g4px(o)
        if len(set(p)) < 2: continue                       # empty
        plan.append((fr, (k, o, base + pos(k, f), f, p)))
# per hero: each arcade colour's usual Gauntlet 4 colour (votes over all its frames' matching tiles; see-through 0 too)
cvotes = [collections.defaultdict(collections.Counter) for _ in range(4)]
for fr, e in plan:
    if not e: continue
    k, o, t, f, p = e
    if not (0 <= t < 8192) or hd_cell(t) is None: continue
    r = flip(ref(t), f)
    if 64 - pairing(r, p)[1] > MAX_DIFF: continue
    for a, b in zip(r, p): cvotes[fclass[fr]][a][b] += 1
cls_maps = [{a: v.most_common(1)[0][0] for a, v in cv.items()} for cv in cvotes]
made = 0; skipped = collections.Counter()
for fr, e in plan:
    if not e: skipped["frame without a match"] += 9; continue
    k, o, t, f, p = e
    if not (0 <= t < 8192) or hd_cell(t) is None: skipped["no arcade tile"] += 1; continue
    cmap, agree = pairing(flip(ref(t), f), p)
    d = 64 - agree
    if d > MAX_DIFF: skipped["too different"] += 1; continue
    im = make_hero(p, t, f, cmap, d <= 2, cls_maps[fclass[fr]])
    for dd in packs: im.save(os.path.join(dd, f"sprite_{hero_key(o):08x}.png"))
    made += 1
print(f"hero frames: {len(frames)} frames, {made} tile pictures by address; left to the shape pictures: {dict(skipped)}")
