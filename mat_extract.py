#!/usr/bin/env python3
"""
mat_extract.py -- rebuild the arcade Gauntlet / Gauntlet II ROM files Ghost uses from your own
Midway Arcade Treasures disc, as an alternative to the MAME sets gauntlet.zip / gauntlet2.zip.

Midway Arcade Treasures (2003) has Gauntlet; Midway Arcade Treasures 2 (2004) has Gauntlet II.
Each game sits in one archive on the disc (Gaunt.sr / gaunt2.sr): a text directory, then
  fixedcpu.*   the 68010 program in MAME's memory layout (MAT1 carries two revisions:
               fixedcpu.ga4 = MAME "gauntlet" (rev 14), fixedcpu.ga2 = rev 2)
  pfmobrom.*   playfield/sprite tiles, one byte per pixel, 64 bytes per 8x8 tile, 1024-tile banks
               stored in the order 2,3,0,1 within every group of four
  anrom.*      the 2-bit text font, one byte per pixel (first 512 characters)
  *.wav        the sound effects and speech as recordings (the 6502 sound program is NOT on the disc)
This tool turns them back into the MAME ROM chips (byte-identical; checked against MAME CRCs) and
writes a zip holding them, which every other Ghost tool accepts in place of the MAME set.

Not on the disc: the sound board ROMs (136037-119/120, 136043-1119/1120) and the PROMs.  Ghost
only needs the sound ROMs for the Gauntlet II narration (g2_speech.py); everything else works.

Supported images: GameCube, Xbox and PSP .iso (PS2 .chd: ghost's launcher reads those, host/chd.cpp).
Usage: python3 -I mat_extract.py <disc image> <output folder>
       -> writes gauntlet.zip and/or gauntlet2.zip (whichever game the disc has)
"""
import os, struct, sys, zipfile, zlib

# ---------------------------------------------------------------- disc file systems
def gamecube_files(f):
    """(name, offset, size) of every file on a GameCube disc (FST at the offset in the boot block)."""
    f.seek(0x1C); magic = struct.unpack(">I", f.read(4))[0]
    if magic != 0xC2339F3D: return None
    f.seek(0x424); off, size = struct.unpack(">II", f.read(8))
    f.seek(off); d = f.read(size)
    n = struct.unpack(">I", d[8:12])[0]; st = n * 12; out = []
    for i in range(1, n):
        t, a, b = struct.unpack(">III", d[i * 12:i * 12 + 12])
        if t >> 24: continue
        o = st + (t & 0xFFFFFF); nm = d[o:d.index(b"\0", o)].decode("latin1")
        out.append((nm, a, b))
    return out

def xbox_files(f):
    for base in (0, 0x18300000, 0x30600000, 0xFD90000, 0x2080000):
        f.seek(base+0x10000)
        if f.read(20)==b'MICROSOFT*XBOX*MEDIA': break
    else: return None
    root,rsize=struct.unpack('<II',f.read(8)); out=[]
    def walk(sec,size,path):
        f.seek(base+sec*2048); d=f.read(size)
        stack=[0]
        seen=set()
        while stack:
            o=stack.pop()
            if o in seen or o*4+14>len(d): continue
            seen.add(o)
            l,r,s,n,a,nl=struct.unpack('<HHIIBB',d[o*4:o*4+14])
            if l==0xffff: continue
            nm=d[o*4+14:o*4+14+nl].decode('latin1')
            if l: stack.append(l)
            if r: stack.append(r)
            if a&0x10:
                if n: walk(s,n,path+'/'+nm)
            else: out.append((path+'/'+nm,base+s*2048,n))
    walk(root,rsize,'')
    return out
def iso9660_files(f):
    f.seek(16*2048); v=f.read(2048)
    if v[1:6]!=b'CD001': return None
    out=[]
    def walk(lba,size,path):
        f.seek(lba*2048); d=f.read(size); o=0
        while o<len(d):
            L=d[o]
            if L==0: o=(o//2048+1)*2048; continue
            e=d[o:o+L]; lb,sz=struct.unpack('<I',e[2:6])[0],struct.unpack('<I',e[10:14])[0]
            nl=e[32]; nm=e[33:33+nl]
            if nm not in (b'\0',b'\1'):
                nm=nm.decode('latin1').split(';')[0]
                if e[25]&2: walk(lb,sz,path+'/'+nm)
                else: out.append((path+'/'+nm,lb*2048,sz))
            o+=L
    r=v[156:190]; walk(struct.unpack('<I',r[2:6])[0],struct.unpack('<I',r[10:14])[0],'')
    return out

# ---------------------------------------------------------------- the .sr archive
def sr_files(blob):
    """{name: bytes} from a Midway .sr archive: '<count> <line len> <header size>' then one line per file."""
    n, _, hs = map(int, blob[:64].split(b"\n")[0].split())
    out = {}
    for line in blob[:hs].split(b"\n")[1:n + 1]:
        p = line.split()
        o, s = int(p[0]) + hs, int(p[1])
        out[p[5].decode("latin1")] = blob[o:o + s]
    return out

# ---------------------------------------------------------------- ROM rebuilding
def split(p):                       # 16-bit words -> (even bytes, odd bytes)
    return bytes(p[0::2]), bytes(p[1::2])

def cont(prog, lo, hi):             # a ROM pair loaded with ROM_CONTINUE: first half at lo, second at hi
    a1, b1 = split(prog[lo:lo + 0x8000]); a2, b2 = split(prog[hi:hi + 0x8000])
    return a1 + a2, b1 + b2

def planes(pix, ntiles, blank=None):
    """one-byte-per-pixel tiles (disc order) -> the four inverted bit planes of MAME's gfx region."""
    q = ntiles * 8; g = [bytearray(q) for _ in range(4)]
    for c in range(ntiles):
        src = ((c // 1024) ^ 2) * 1024 + c % 1024       # banks of 1024: 2,3,0,1 within each group of 4
        t = pix[src * 64:src * 64 + 64]
        for r in range(8):
            row = t[r * 8:r * 8 + 8]
            for k in range(4):                          # plane k holds bit (3-k); stored at quarter 3-k
                v = 0
                for x in range(8): v |= ((row[x] >> (3 - k)) & 1) << (7 - x)
                g[3 - k][c * 8 + r] = 255 - v
    if blank:                                           # unused tiles: 0x00 in the real ROM (disc: colour 0)
        for p in g: p[blank[0] * 8:blank[1] * 8] = bytes((blank[1] - blank[0]) * 8)
    return [bytes(p) for p in g]

def alpha(font, blank):
    """one-byte-per-pixel 2-bit font (512 chars) -> the 16 KB alpha ROM (1024 chars, upper half = blank)."""
    out = bytearray()
    for c in range(1024):
        if c >= len(font) // 64: out += blank; continue
        t = font[c * 64:c * 64 + 64]
        for r in range(8):
            w = 0
            for i, x in enumerate((0, 1, 2, 3, 8, 9, 10, 11)):
                v = t[r * 8 + i]; w |= ((v >> 1) & 1) << (15 - x) | (v & 1) << (11 - x)
            out += bytes((w >> 8, w & 255))
    return bytes(out)

def gauntlet(sr):
    prog = sr["fixedcpu.ga4"]; roms = {}
    roms["136037-1307.9a"], roms["136037-1308.9b"] = cont(prog, 0x8000, 0x0)
    roms["136037-205.10a"], roms["136037-206.10b"] = split(prog[0x38000:0x40000])
    roms["136037-1409.7a"], roms["136037-1410.7b"] = cont(prog, 0x48000, 0x40000)
    q = planes(sr["pfmobrom.gau"], 8192, blank=(5888, 6144))
    names = ("111.1a", "112.1b", "113.1l", "114.1mn", "115.2a", "116.2b", "117.2l", "118.2mn")
    for i, n in enumerate(names): roms["136037-" + n] = q[i // 2][(i % 2) * 0x8000:(i % 2) * 0x8000 + 0x8000]
    roms["136037-104.6p"] = alpha(sr["anrom.gau"], bytes(16))
    return roms

def gauntlet2(sr):
    prog = sr["fixedcpu.gii"]; roms = {}
    roms["136037-1307.9a"], roms["136037-1308.9b"] = cont(prog, 0x8000, 0x0)
    roms["136043-1105.10a"], roms["136043-1106.10b"] = split(prog[0x38000:0x40000])
    roms["136043-1109.7a"], roms["136043-1110.7b"] = cont(prog, 0x48000, 0x40000)
    roms["136043-1121.6a"], roms["136043-1122.6b"] = cont(prog, 0x58000, 0x50000)
    q = planes(sr["pfmobrom.gii"], 12288)
    # each plane quarter (0x18000): 32K chip, 32K chip, 16K chip loaded twice
    for k, (a, b, c) in enumerate((("136043-1111.1a", "136037-112.1b", "136043-1123.1c"),
                                   ("136043-1113.1l", "136037-114.1mn", "136043-1124.1p"),
                                   ("136043-1115.2a", "136037-116.2b", "136043-1125.2c"),
                                   ("136043-1117.2l", "136037-118.2mn", "136043-1126.2p"))):
        roms[a], roms[b], roms[c] = q[k][:0x8000], q[k][0x8000:0x10000], q[k][0x10000:0x14000]
    roms["136043-1104.6p"] = alpha(sr["anrom.gii"], b"\xff" * 16)
    return roms

GAMES = {"gaunt.sr": ("gauntlet.zip", gauntlet), "gaunt2.sr": ("gauntlet2.zip", gauntlet2)}

def main():
    if len(sys.argv) != 3: sys.exit(__doc__)
    img, dst = sys.argv[1:3]
    f = open(img, "rb")
    files = gamecube_files(f) or xbox_files(f) or iso9660_files(f)
    if files is None: sys.exit("not a disc image this tool knows (GameCube, Xbox, PSP .iso)")
    os.makedirs(dst, exist_ok=True); made = 0
    for nm, off, size in files:
        g = GAMES.get(nm.lower().rsplit("/", 1)[-1])
        if not g: continue
        f.seek(off); roms = g[1](sr_files(f.read(size)))
        out = os.path.join(dst, g[0])
        with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
            for n in sorted(roms): z.writestr(n, roms[n])
        print(f"{out}: {len(roms)} ROM files"); made += 1
    if not made: sys.exit("no Gauntlet game found on this disc")

if __name__ == "__main__":
    main()
