"""
hero_plainfill.py -- add XBLA HD pictures for the hero frame tiles make_hd_pack.py leaves out (user 2026-12-02, HERO
VIEWER: Elf FACING 1 hat/hair, FACING 8 bow tip cut off). make_hd_pack.py never matches PLAIN tiles (2 colours: they fit
too many arcade tiles by chance) nor tiles whose best match is ambiguous; in a hero frame the neighbours say which
arcade tile it is: an arcade frame is 3x3 tiles numbered row by row (base + 3*row + column), Gauntlet 4's frame is the
same 3x3, stored column by column. So: the frame's matched tiles vote for (flip, base); each tile without a picture is
compared with ITS arcade tile only, and taken when it agrees (plain tiles: at most 2 of 64 pixels differ; others: as
make_hd_pack.py, at most 8). Only pictures the pack lacks are written (any flip already there: left alone).
Usage: python3 -I hero_plainfill.py <gauntlet4.bin> <XBLA package file> <pack folder> [<pack folder> ...]
Needs make_hd_pack.py next to it (its loading and matching code is used). Run hero_nearfill.py after it.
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
        for s in range(4): frames.add(L(0x35508 + c * 128 + fc * 16 + s * 4) + B)
        for s in range(8): frames.add(L(0x34F08 + c * 256 + fc * 32 + s * 4) + B)
        for s in range(4): frames.add(L(0x35308 + c * 128 + fc * 16 + s * 4) + B)
    for s in range(16): frames.add(L(0x34E08 + c * 64 + s * 4) + B)
def keyof(q):
    sh = shape(q)[0]; return zlib.crc32(bytes(sh[k] << 4 | sh[k + 1] for k in range(0, 64, 2)) + b"\0")
def pos(k, f):                                            # G4 tile k (column-major) -> arcade offset under flip f
    tx, ty = k // 3, k % 3
    if f & 1: tx = 2 - tx
    if f & 2: ty = 2 - ty
    return 3 * ty + tx
haves = [{int(n[7:15], 16) for n in os.listdir(d) if n.startswith("sprite_") and n.endswith(".png")} for d in packs]
made = 0; cache = {}
for fr in sorted(frames):
    tl = [g4px(fr + 32 * k) for k in range(9)]
    votes = collections.Counter()
    for k, p in enumerate(tl):
        if len(set(p)) < 3: continue
        if fr + 32 * k not in cache: cache[fr + 32 * k] = best_match(p)
        m = cache[fr + 32 * k]
        if m and m[0] == 64: votes[(m[2], m[1] - pos(k, m[2]))] += 1   # exact matches vote
    if not votes: continue
    (f, base), n = votes.most_common(1)[0]
    if n < 3: continue                                     # too little to go on
    for k, p in enumerate(tl):
        if len(set(p)) < 2: continue
        if all(any(keyof(flip(p, g)) in h for g in range(4)) for h in haves): continue
        t = base + pos(k, f)
        if not (0 <= t < 8192) or hd_cell(t) is None: continue
        cmap, agree = pairing(flip(ref(t), f), p)
        if agree < (62 if len(set(p)) < 3 else 64 - MAX_DIFF): continue
        im = make(p, t, f, cmap)
        for g in range(4):                                 # as make_hd_pack.py: the picture for every flip of the tile
            q = flip(p, g); shq, mq = shape(q); kq = keyof(q)
            imq = im.transpose(Image.FLIP_LEFT_RIGHT) if g & 1 else im
            if g & 2: imq = imq.transpose(Image.FLIP_TOP_BOTTOM)
            mp = shape(p)[1]; lut = {mp[v] * 17: mq[v] * 17 for v in mp}
            px = bytearray(imq.tobytes())
            for i in range(0, len(px), 4):
                if px[i + 3] >= 128 and px[i + 2] < 128: px[i] = lut[px[i]]
            imq = Image.frombytes("RGBA", (32, 32), bytes(px))
            for d, h in zip(packs, haves):
                if kq in h: continue
                imq.save(os.path.join(d, f"sprite_{kq:08x}.png")); h.add(kq)
        made += 1
        print(f"frame {fr:06x} tile {k}: arcade {t:04x} flip {f} ({64 - agree} px differ){' plain' if len(set(p)) < 3 else ''}")
print(made, "hero tiles given XBLA pictures")
