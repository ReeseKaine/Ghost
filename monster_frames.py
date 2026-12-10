"""
monster_frames.py -- XBLA HD pictures for every MONSTER FRAME tile (ghost, grunt, demon, sorcerer, lobber, Death, thief),
keyed by the tile's cartridge ADDRESS, as hero_frames.py does for the heroes (user 2026-12-07, Hero/Monster Test with the
XBLA_HD pack: missing outlines on grunt hoods and Death, black squares and "garbage" on ghosts, stray pixels by demons,
heads cut on sorcerers, dislocated pixels on the thief).

Why: make_hd_pack.py keys pictures by tile SHAPE; one shape can sit in several monster frames that the arcade drew
differently, and the matcher may take a look-alike tile from another arcade frame -- the HD pieces then don't join.
Here each monster frame is matched to ITS arcade frame (the frame's tiles vote for the arcade base tile and flip) and
every tile takes the HD drawing of its own arcade tile.

Where the frames are (Gauntlet 4): a level loads the monster tiles as they are into VRAM 0x100.. (1233 tiles from
*(0x42BE)) and 0xA8.. (88 from *(0x42BA) + 40 tiles) with the plain copier 0x1FF12; each monster's picture routine
takes a look word from its table [direction * 8 + step * 2] (& 0x7FF = first VRAM tile; tiles column by column).
The thief's frames are streamed (longs [direction * 16 + step * 4] + *(0x42F2), 9 tiles). The game (g4host.cpp,
tile_key) knows the cartridge tile of each such VRAM tile and asks for CRC32("HERO" + address + 24 zero bytes + 0x48).

Usage: python3 -I monster_frames.py <gauntlet4.bin> <XBLA package file> <pack folder> [<pack folder> ...]
Needs make_hd_pack.py and hero_frames.py next to it. Made from the player's own copies: never share or upload the pack.
"""
import os, sys, zlib, collections
here = os.path.dirname(os.path.abspath(__file__))
src = open(os.path.join(here, "make_hd_pack.py")).read()
packs = sys.argv[3:]
sys.argv = sys.argv[:3] + [packs[0]]
exec(compile(src[:src.index("os.makedirs(out, exist_ok=True)")], "make_hd_pack.py", "exec"))
hsrc = open(os.path.join(here, "hero_frames.py")).read()
exec(compile(hsrc[hsrc.index("def make_hero"):hsrc.index("cache = {}")], "hero_frames.py", "exec"))   # make_hero()

L = lambda a: int.from_bytes(rom[a:a + 4], "big")
W = lambda a: int.from_bytes(rom[a:a + 2], "big")
MON, ITEMS = L(0x42BE), L(0x42BA) + 40 * 32
def vram_src(v):                                          # cartridge address of a level's sprite tile v
    if 0x100 <= v < 0x100 + 1233: return MON + 32 * (v - 0x100)
    if 0xA8 <= v < 0x100: return ITEMS + 32 * (v - 0xA8)
    return None
# (kind, table, w, h): the viewer's list (g4mods.cpp mv_subs)
TABLES = [("ghost", 0x20B68, 3, 3), ("grunt", 0x20CAA, 3, 3), ("grunt", 0x20DD2, 3, 3), ("demon", 0x20F0A, 3, 3),
          ("demon", 0x21028, 3, 3), ("demon", 0x21146, 3, 3), ("sorcerer", 0x212AC, 3, 3), ("sorcerer", 0x213CA, 3, 3),
          ("lobber", 0x21508, 3, 2), ("lobber", 0x2162C, 3, 2), ("death", 0x216EC, 3, 3), ("death", 0x21792, 3, 3)]
frames = {}                                               # first tile address -> (kind, w, h, [tile addresses])
for kind, tab, w, h in TABLES:
    for d in range(16):
        for s in range(4):
            look = W(tab + d * 8 + s * 2) & 0x7FF
            addrs = [vram_src(look + k) for k in range(w * h)]
            if None in addrs or addrs[0] in frames: continue
            if any(addrs[k + 1] != addrs[k] + 32 for k in range(len(addrs) - 1)): continue
            frames[addrs[0]] = (kind, w, h, addrs)
TB = L(0x42F2)
for tab in (0x21844, 0x2196C, 0x21A94):                   # the thief (streamed)
    for d in range(16):
        for s in range(4):
            a = L(tab + d * 16 + s * 4) + TB
            if 0 < a < len(rom) - 9 * 32 and a not in frames: frames[a] = ("thief", 3, 3, [a + 32 * k for k in range(9)])
if TB + 0x120 not in frames: frames[TB + 0x120] = ("thief", 3, 3, [TB + 0x120 + 32 * k for k in range(9)])

def key(addr): return zlib.crc32(b"HERO" + addr.to_bytes(4, "big") + bytes(24) + b"\x48")
def pos(k, f, w, h):                                      # G4 tile k (column-major) -> arcade offset (row-major) under flip f
    tx, ty = k // h, k % h
    if f & 1: tx = w - 1 - tx
    if f & 2: ty = h - 1 - ty
    return w * ty + tx
cache = {}
def bm(o):
    if o not in cache:
        p = g4px(o); cache[o] = best_match(p) if len(set(p)) >= 3 else None
    return cache[o]
# the demon: Gauntlet 4 redrew it (dithered), so its frames follow no one arcade frame -- per tile, as make_hd_pack.py
PER_TILE = {"demon"}
plan = []
for fr, (kind, w, h, addrs) in sorted(frames.items()):
    votes = collections.Counter()
    for k, o in enumerate(addrs):
        m = bm(o)
        if m: votes[(m[2], m[1] - pos(k, m[2], w, h))] += 2 if m[0] == 64 else 1
    if kind in PER_TILE:                                  # each tile its own best match (as the shape pictures)
        for k, o in enumerate(addrs):
            m = bm(o)
            if m: plan.append((kind, (k, o, m[1], m[2], g4px(o))))
        continue
    if not votes: plan.append((kind, None)); continue
    (f, base), n = votes.most_common(1)[0]
    for k, o in enumerate(addrs):
        p = g4px(o)
        if len(set(p)) < 2: continue
        plan.append((kind, (k, o, base + pos(k, f, w, h), f, p)))
cvotes = collections.defaultdict(lambda: collections.defaultdict(collections.Counter))
for kind, e in plan:
    if not e: continue
    k, o, t, f, p = e
    if not (0 <= t < 8192) or hd_cell(t) is None: continue
    r = flip(ref(t), f)
    if 64 - pairing(r, p)[1] > MAX_DIFF: continue
    for a, b in zip(r, p): cvotes[kind][a][b] += 1
kmaps = {kind: {a: v.most_common(1)[0][0] for a, v in cv.items()} for kind, cv in cvotes.items()}
def make_mon(p, t, f, cmap, keep_hd, kmap, edge=None, ecol=0, grey=False, nr=None):
    """hero_frames.make_hero, with two changes for the monsters (user 2026-12-07: "GRUNT Walk 1 has most of its head
    missing its outline"): an arcade colour Gauntlet 4 turned black, as the outline is (the grunt's dark hood), gets a
    lighter shade -- dark grey, apart from its outline (g4host pal_px: black with shade s > 128 = grey (s - 128) / 3).
    edge (Death): pixels of the frame's outer edge, drawn in Gauntlet 4's outline colour (see below)."""
    r = flip(ref(t), f); hd = flip(hd_cell(t), f, 32)
    img = bytearray(32 * 32 * 4)
    for i, v in enumerate(hd):
        j = (i // 32 // 4) * 8 + (i % 32) // 4
        g = p[j]
        if not keep_hd and kmap.get(r[j], cmap.get(r[j])) != g and cmap.get(r[j]) != g:
            if g: img[4 * i:4 * i + 4] = bytes((g * 17, 128, 0, 255))
            continue
        if not v or (nr and not nr[j]): continue
        h, c = v >> 4, v & 15
        h = min(4, h + 1 if c == 1 else h)
        idx = cmap[c] if c in cmap else kmap.get(c, g)
        if idx == 0:
            if c == 1 and r[j] == 0: img[4 * i:4 * i + 4] = bytes((0, 64, 255, 255))   # drop shadow
            continue
        sh = 128 + 3 * max(8, 40 - 10 * h) if idx == 1 and grey else SHADE[h]                                # black fill: grey
        img[4 * i:4 * i + 4] = bytes((idx * 17, sh, 0, 255))
    if edge:
        for i in range(1024):
            if edge[i]: img[4 * i:4 * i + 4] = bytes((ecol * 17, 160, 0, 255))
    return Image.frombytes("RGBA", (32, 32), bytes(img))
# DEATH (user 2026-12-07: "outline missing on the left arm, right hand ..."): Gauntlet 4 draws Death hollow -- a line
# all round in colour 6, the body see-through -- while the XBLA drawing lights only some of its edges (the rest is its
# black, which maps to see-through). So Death's pictures get Gauntlet 4's line round the drawing's whole silhouette
# (2 HD pixels wide, worked out over the whole frame so it runs on across tile edges).
EDGE_KINDS = {"death": 6}
def frame_edges(addrs, w, h, picks):
    W_, H_ = 32 * w, 32 * h; sil = [0] * (W_ * H_)
    for k, o in enumerate(addrs):
        tx, ty = k // h, k % h
        if o in picks:
            t, f = picks[o]; hd = flip(hd_cell(t), f, 32)
            fill = [1 if v and (v & 15) != 1 else 0 for v in hd]     # (Death's colour 1 = its drop shadow)
        else:
            p = g4px(o); fill = [1 if p[(i // 32 // 4) * 8 + (i % 32) // 4] not in (0, 1) else 0 for i in range(1024)]
        for i in range(1024):
            if fill[i]: sil[(ty * 32 + i // 32) * W_ + tx * 32 + i % 32] = 1
    def inside(x, y): return 0 <= x < W_ and 0 <= y < H_ and sil[y * W_ + x]
    out = {}
    for k, o in enumerate(addrs):
        tx, ty = k // h, k % h; e = [0] * 1024
        for i in range(1024):
            x, y = tx * 32 + i % 32, ty * 32 + i // 32
            if not inside(x, y): continue
            e[i] = any(not inside(x + dx, y + dy) for dx in (-2, -1, 0, 1, 2) for dy in (-2, -1, 0, 1, 2) if abs(dx) + abs(dy) <= 2)
        out[o] = e
    return out
picks = {}
for kind, e in plan:
    if e and 0 <= e[2] < 8192 and hd_cell(e[2]) is not None and 64 - pairing(flip(ref(e[2]), e[3]), e[4])[1] <= MAX_DIFF:
        picks[e[1]] = (e[2], e[3])
# STRAYS (user 2026-12-07: "stray pixels in front of the face" (demon), "disembodied pixels to the right of the bag"
# (thief)): the arcade drawing can reach past Gauntlet 4's own shape (a tail, a claw the cartridge left out); such
# pixels float apart from the figure. An HD pixel is kept only on or beside (one game pixel) Gauntlet 4's opaque pixels.
near = {}
def frame_near(addrs, w, h):
    W_, H_ = 8 * w, 8 * h; op = [0] * (W_ * H_)
    for k, o in enumerate(addrs):
        tx, ty = k // h, k % h; p = g4px(o)
        for i in range(64): op[(ty * 8 + i // 8) * W_ + tx * 8 + i % 8] = 1 if p[i] else 0
    for k, o in enumerate(addrs):
        tx, ty = k // h, k % h; m = [0] * 64
        for i in range(64):
            x, y = tx * 8 + i % 8, ty * 8 + i // 8
            m[i] = any(0 <= x + dx < W_ and 0 <= y + dy < H_ and op[(y + dy) * W_ + x + dx] for dx in (-1, 0, 1) for dy in (-1, 0, 1))
        near[o] = m
for fr, (kind, w, h, addrs) in frames.items():
    if kind in PER_TILE:                                  # the demon: strictly inside its own pixels (its horn curls)
        for o in addrs: near[o] = [1 if v else 0 for v in g4px(o)]
    else: frame_near(addrs, w, h)
edges = {}
for fr, (kind, w, h, addrs) in frames.items():
    if kind in EDGE_KINDS: edges.update(frame_edges(addrs, w, h, picks))
made = 0; done = set(); skipped = collections.Counter()
for kind, e in plan:
    if not e: skipped["frame without a match"] += 1; continue
    k, o, t, f, p = e
    if o in done: continue
    if not (0 <= t < 8192) or hd_cell(t) is None: skipped["no arcade tile"] += 1; continue
    cmap, agree = pairing(flip(ref(t), f), p)
    d = 64 - agree
    if d > MAX_DIFF: skipped["too different"] += 1; continue
    im = make_mon(p, t, f, cmap, d <= 2, {} if kind in PER_TILE else kmaps.get(kind, {}), edges.get(o), EDGE_KINDS.get(kind, 0), kind == "grunt", near.get(o))
    for dd in packs: im.save(os.path.join(dd, f"sprite_{key(o):08x}.png"))
    made += 1; done.add(o)
print(f"monster frames: {len(frames)} frames, {made} tile pictures by address; left to the shape pictures: {dict(skipped)}")
