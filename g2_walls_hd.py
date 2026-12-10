"""
g2_walls_hd.py -- Gauntlet II's maze walls (styles 0-5) in HD for a "palette" graphics pack (user 2026-12-05).
Ghost draws the Gauntlet II walls from six sheets of 8x8 wall pieces (g2_sprites.bin pictures 180-185, 128 wide,
colour numbers); a pack replaces a sheet with g2pic_180.png .. g2pic_185.png (scale 4: 512 wide), coloured by each
maze's own wall colours. Every piece of 3+ colours is the SAME picture as an arcade Gauntlet tile (checked
2026-12-05: 428 of 428), so it takes the XBLA version's 4x picture of that tile (make_hd_pack.py's matching and
make()); the plain 1-2 colour pieces (match too many tiles to tell) and anything else are enlarged with Scale2x
twice, as the Upscaled pack does.
Usage: python3 -I g2_walls_hd.py <gauntlet4.bin> <XBLA package file> <g2_sprites.bin> <pack folder> [<pack folder> ...]
Needs make_hd_pack.py next to it. Made from the player's own copies: never share or upload the pack.
"""
import os, sys, struct
here = os.path.dirname(os.path.abspath(__file__))
src = open(os.path.join(here, "make_hd_pack.py")).read()
g2sp, packs = sys.argv[3], sys.argv[4:]
sys.argv = sys.argv[:3] + [packs[0]]
exec(compile(src[:src.index("os.makedirs(out, exist_ok=True)")], "make_hd_pack.py", "exec"))

d = open(g2sp, "rb").read()
if d[:4] != b"G2SP": raise SystemExit("not a g2_sprites.bin")
n = struct.unpack(">H", d[4:6])[0]; o = 6; pics = {}
for _ in range(n):
    pid, w, h = struct.unpack(">HBB", d[o:o + 4]); o += 4
    pics[pid] = (w, h, d[o:o + w * h * 4]); o += w * h * 4
for sid in range(180, 186):
    if sid not in pics: print("picture %d: not in %s (an old file? run make_data again)" % (sid, g2sp)); continue
    w, h, px = pics[sid]
    sheet = Image.new("RGBA", (w * 4, h * 4)); hd = up = 0
    for ty in range(h // 8):
        for tx in range(w // 8):
            p = [px[((ty * 8 + j) * w + tx * 8 + i) * 4] & 15 for j in range(8) for i in range(8)]
            hit = best_match(p)
            if hit: im = make(p, *hit[1:], raw=True); hd += 1
            else: im = make_up(p, raw=True); up += 1
            sheet.paste(im, (tx * 32, ty * 32))
    for pk in packs:
        sheet.save(os.path.join(pk, "g2pic_%d.png" % sid))
    print("wall style %d: %d pieces from the XBLA pictures, %d enlarged" % (sid - 180, hd, up))
