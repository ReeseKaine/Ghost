/* matdisc.cpp -- the arcade ROM files from the player's own Midway Arcade Treasures disc
   (user, 2026-11-25: "more ways of extracting the games other than from the MAME ROMs").

   Midway Arcade Treasures (GameCube, Xbox; Extended Play on PSP) carries Gauntlet and Midway Arcade
   Treasures 2 (GameCube, Xbox) carries Gauntlet II, each in one archive on the disc (Gaunt.sr /
   gaunt2.sr): a text directory ("<count> <line length> <header size>", then "<offset> <size> ...
   <name>" per file) followed by the files:
     fixedcpu.ga4 / fixedcpu.gii  the 68010 program, already in MAME's memory layout
                                  (MAT1 also has fixedcpu.ga2, an older revision -- not used)
     pfmobrom.gau / .gii          playfield + sprite tiles, one byte per pixel, 64 bytes per 8x8 tile,
                                  banks of 1024 tiles stored in the order 2,3,0,1 in every group of 4
     anrom.gau / .gii             the text font, one byte per pixel, 512 characters
     *.wav                        recordings of the sounds (the sound board's 6502 program is NOT there)
   This file turns them back into the MAME ROM chips (checked: every one byte-identical, same CRC32,
   from all five disc images the user has) and hands them out like zip members: the launcher's
   scan lists them by name + CRC32, and zip_read() (g4data.cpp) reads a disc image through
   mat_disc_read(). Disc formats: GameCube (FST), Xbox (XDVDFS, with or without the video
   partition in front), ISO 9660 (PSP; PS2 inside a .chd, read by chd.cpp). Python twin: mat_extract.py. */
#define _FILE_OFFSET_BITS 64
#ifndef _WIN32
#define _XOPEN_SOURCE 700
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#ifdef _WIN32
#define strcasecmp _stricmp
#else
#include <strings.h>
#endif
#include <stdint.h>
#include "matdisc.h"
#include "chd.h"
#include "g4data.h"                                   /* inflate_raw (the .qz files) */

#ifdef _WIN32
#define fseek64 _fseeki64
#else
#define fseek64 fseeko
#endif

typedef struct { FILE *f; chd *c; } disc;          /* a plain image (.iso/.gcm) or a CHD (.chd) */
static disc *disc_open(const char *path)
{
    disc *d = (disc *)calloc(1, sizeof *d); size_t l = strlen(path);
    if (!d) return NULL;
    if (l > 4 && !strcasecmp(path + l - 4, ".chd")) d->c = chd_open(path);
    else d->f = fopen(path, "rb");
    if (!d->c && !d->f) { free(d); return NULL; }
    return d;
}
static void disc_close(disc *d) { if (!d) return; if (d->f) fclose(d->f); chd_close(d->c); free(d); }
static int rd_at(disc *d, uint64_t off, void *buf, size_t n)
{
    if (d->c) return chd_read(d->c, off, buf, n);
    return fseek64(d->f, (int64_t)off, SEEK_SET) == 0 && fread(buf, 1, n, d->f) == n;
}
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0]; }
static unsigned le16(const uint8_t *p) { return (unsigned)p[1] << 8 | p[0]; }

/* ------------------------------------------------------------------ finding the archives */
typedef struct { uint64_t off; uint32_t size; } span;
typedef struct { span g1, g2, l_prog, l_pix, l_font; } found_t;   /* l_*: Gauntlet's files loose on the disc (Dreamcast) */

static void consider(found_t *fd, const char *name, size_t nl, uint64_t off, uint32_t size)
{
    char low[16]; size_t i;
    if (nl >= sizeof low) return;
    for (i = 0; i < nl; i++) low[i] = (char)tolower((unsigned char)name[i]);
    low[nl] = 0;
    if ((!strcmp(low, "gaunt.sr") || !strcmp(low, "gauntlet.sr")) && !fd->g1.size) { fd->g1.off = off; fd->g1.size = size; }
    if ((!strcmp(low, "gaunt2.sr") || !strcmp(low, "gauntlet2.sr")) && !fd->g2.size) { fd->g2.off = off; fd->g2.size = size; }
    if (!strcmp(low, "fixedcpu.ga4") && !fd->l_prog.size) { fd->l_prog.off = off; fd->l_prog.size = size; }
    if (!strcmp(low, "pfmobrom.gau") && !fd->l_pix.size) { fd->l_pix.off = off; fd->l_pix.size = size; }
    if (!strcmp(low, "anrom.gau") && !fd->l_font.size) { fd->l_font.off = off; fd->l_font.size = size; }
}

static int gamecube(disc *f, found_t *fd)
{
    uint8_t h[8], *d; uint32_t off, size, n, i, st;
    if (!rd_at(f, 0x1C, h, 4) || be32(h) != 0xC2339F3Du) return 0;
    if (!rd_at(f, 0x424, h, 8)) return 0;
    off = be32(h); size = be32(h + 4);
    if (size < 12 || size > 0x1000000 || !(d = (uint8_t *)malloc(size))) return 0;
    if (!rd_at(f, off, d, size)) { free(d); return 0; }
    n = be32(d + 8); st = n * 12;
    if (st > size) { free(d); return 0; }
    for (i = 1; i < n; i++) {
        const uint8_t *e = d + i * 12; uint32_t no = st + (be32(e) & 0xFFFFFF); size_t nl = 0;
        if (e[0] || no >= size) continue;                  /* directories / bad names */
        while (no + nl < size && d[no + nl]) nl++;
        consider(fd, (const char *)d + no, nl, be32(e + 4), be32(e + 8));
    }
    free(d);
    return 1;
}

static void xbox_dir(disc *f, uint64_t base, uint32_t sec, uint32_t size, found_t *fd, int depth)
{
    uint8_t *d; uint32_t stack[512]; int sp = 0;
    if (depth > 8 || !size || size > 0x100000 || !(d = (uint8_t *)malloc(size))) return;
    if (!rd_at(f, base + (uint64_t)sec * 2048, d, size)) { free(d); return; }
    stack[sp++] = 0;
    while (sp) {                                           /* each entry: left, right, sector, size, attr, name */
        uint32_t o = stack[--sp] * 4; unsigned l, r, nl; uint8_t a;
        if (o + 14 > size) continue;
        l = le16(d + o); r = le16(d + o + 2); a = d[o + 12]; nl = d[o + 13];
        if (l == 0xFFFF || o + 14 + nl > size) continue;
        if (l && sp < 511) stack[sp++] = l;
        if (r && sp < 511) stack[sp++] = r;
        if (a & 0x10) { if (le32(d + o + 8)) xbox_dir(f, base, le32(d + o + 4), le32(d + o + 8), fd, depth + 1); }
        else consider(fd, (const char *)d + o + 14, nl, base + (uint64_t)le32(d + o + 4) * 2048, le32(d + o + 8));
    }
    free(d);
}
static int xbox(disc *f, found_t *fd)
{
    static const uint64_t bases[] = {0, 0x18300000, 0x30600000, 0xFD90000, 0x2080000};
    uint8_t h[28]; unsigned k;
    for (k = 0; k < sizeof bases / sizeof bases[0]; k++)
        if (rd_at(f, bases[k] + 0x10000, h, 28) && !memcmp(h, "MICROSOFT*XBOX*MEDIA", 20)) {
            xbox_dir(f, bases[k], le32(h + 20), le32(h + 24), fd, 0);
            return 1;
        }
    return 0;
}

static void iso_dir(disc *f, uint32_t lba, uint32_t size, found_t *fd, int depth)
{
    uint8_t *d; uint32_t o = 0;
    if (depth > 8 || !size || size > 0x100000 || !(d = (uint8_t *)malloc(size))) return;
    if (!rd_at(f, (uint64_t)lba * 2048, d, size)) { free(d); return; }
    while (o < size) {
        unsigned len = d[o], nl;
        if (!len) { o = (o / 2048 + 1) * 2048; continue; }
        if (o + len > size || len < 34) break;
        nl = d[o + 32];
        if (!(nl == 1 && d[o + 33] <= 1) && 33 + nl <= len) {
            const char *nm = (const char *)d + o + 33; size_t l = nl;
            if (d[o + 25] & 2) iso_dir(f, le32(d + o + 2), le32(d + o + 10), fd, depth + 1);
            else {
                const char *semi = (const char *)memchr(nm, ';', l); if (semi) l = (size_t)(semi - nm);
                consider(fd, nm, l, (uint64_t)le32(d + o + 2) * 2048, le32(d + o + 10));
            }
        }
        o += len;
    }
    free(d);
}
static int iso9660(disc *f, found_t *fd)
{
    uint8_t v[2048];
    int any = 0;
    if (rd_at(f, 16 * 2048, v, 2048) && !memcmp(v + 1, "CD001", 5)) { iso_dir(f, le32(v + 156 + 2), le32(v + 156 + 10), fd, 0); any = 1; }
    if (rd_at(f, (uint64_t)(45000 + 16) * 2048, v, 2048) && !memcmp(v + 1, "CD001", 5)) {   /* Dreamcast GD-ROM: track 1 has its own
                                                           small file system; the game's is on track 3, at sector 45000 */
        iso_dir(f, le32(v + 156 + 2), le32(v + 156 + 10), fd, 0); any = 1; }
    return any;
}

/* ------------------------------------------------------------------ the .sr archive */
/* one file of the archive (not the recordings: only what is asked for), malloc'd; NULL = absent */
static uint8_t *sr_file_ex(disc *f, span s, const char *want, uint32_t *size, unsigned *chans, unsigned *rate);
static uint8_t *sr_file(disc *f, span s, const char *want, uint32_t *size) { return sr_file_ex(f, s, want, size, NULL, NULL); }
static uint8_t *sr_file_ex(disc *f, span s, const char *want, uint32_t *size, unsigned *chans, unsigned *rate)
{
    char hd[64], *dir, *line; unsigned n, ll, hs, k; uint8_t *out = NULL;
    if (s.size < 64 || !rd_at(f, s.off, hd, 63)) return NULL;
    hd[63] = 0;
    if (sscanf(hd, "%u %u %u", &n, &ll, &hs) != 3 || hs > s.size || hs > 0x100000) return NULL;
    if (!(dir = (char *)malloc(hs + 1))) return NULL;
    if (!rd_at(f, s.off, dir, hs)) { free(dir); return NULL; }
    dir[hs] = 0;
    line = strchr(dir, '\n');
    for (k = 0; line && k < n; k++, line = strchr(line + 1, '\n')) {
        unsigned long o, sz; unsigned c, r; char name[64];   /* offset, size, channels, rate, bits, name */
        if (sscanf(line + 1, "%lu %lu %u %u %*s %63s", &o, &sz, &c, &r, name) != 5) break;
        if (!strcasecmp(name, want)) {
            if (chans) *chans = c;
            if (rate) *rate = r;
            if ((uint64_t)hs + o + sz <= s.size && (out = (uint8_t *)malloc(sz ? sz : 1)) && !rd_at(f, s.off + hs + o, out, sz)) { free(out); out = NULL; }
            if (out) *size = (uint32_t)sz;
            break;
        }
    }
    free(dir);
    return out;
}

/* Midway Arcade Origins (Xbox 360; user 2026-11-30): its archives gauntlet.SR / gauntlet2.SR hold the chips' contents
   as "<name>.qz" = 4 bytes + a zlib stream: gauntlet.68k (program 0x00000-0x0FFFF), gauntlet.2.68k (0x38000 on),
   gauntlet.6502 (sound board $4000-$FFFF: 1120.16r then 1119.16s), gauntlet.1.grom (text font chip, first 8 KB),
   gauntlet.2.grom (playfield/sprite chips in MAME's order) -- Gauntlet II's are gauntlet2_4a.* / gauntlet2.*. Checked:
   every chip CRC32-identical to MAME's (the PS3 discs' archives are encrypted on the disc: not used). */
static uint8_t *sr_qz(disc *f, span s, const char *want, uint32_t *size)
{
    uint32_t n; size_t outn = 0; uint8_t *raw = sr_file(f, s, want, &n), *out;
    if (!raw) return NULL;
    if (n < 8 || raw[4] != 0x78) { free(raw); return NULL; }   /* 4 bytes, then zlib (78 xx), deflate after its 2 bytes */
    out = inflate_raw(raw + 6, n - 6, &outn);
    free(raw);
    if (out) *size = (uint32_t)outn;
    return out;
}
static uint8_t *mao_prog(disc *f, span s, const char *lo, const char *hi, uint32_t *size)   /* the 68010 program, MAME layout */
{
    uint32_t na, nb; uint8_t *a = sr_qz(f, s, lo, &na), *b = sr_qz(f, s, hi, &nb), *p = NULL;
    if (a && b && na <= 0x38000 && (p = (uint8_t *)calloc(1, 0x38000 + nb))) { memcpy(p, a, na); memcpy(p + 0x38000, b, nb); *size = 0x38000 + nb; }
    free(a); free(b);
    return p;
}
static void add(const char *name, const uint8_t *src, uint32_t size, int step, int phase);
static void mao_font(const char *name, const uint8_t *g, uint32_t n, uint8_t blank)   /* 8 KB on the disc, a 16 KB chip */
{
    uint8_t *o = (uint8_t *)malloc(0x4000);
    if (!o) return;
    memset(o, blank, 0x4000); memcpy(o, g, n < 0x4000 ? n : 0x4000);
    add(name, o, 0x4000, 1, 0);
    free(o);
}

/* ------------------------------------------------------------------ rebuilding the chips */
#define MAX_ROMS 48                                     /* (Midway Arcade Origins: both games on one disc) */
typedef struct { char name[24]; uint8_t *data; uint32_t size; } rom_t;
static char cache_path[1100];
static rom_t roms[MAX_ROMS];
static int n_roms;

static void add(const char *name, const uint8_t *src, uint32_t size, int step, int phase)   /* every step-th byte */
{
    uint32_t i; rom_t *r;
    if (n_roms >= MAX_ROMS) return;
    r = &roms[n_roms];
    if (!(r->data = (uint8_t *)malloc(size))) return;
    for (i = 0; i < size; i++) r->data[i] = src[(size_t)i * step + phase];
    snprintf(r->name, sizeof r->name, "%s", name); r->size = size; n_roms++;
}
static void add_cont(const char *even, const char *odd, const uint8_t *prog, uint32_t lo, uint32_t hi)
{   /* a pair loaded with ROM_CONTINUE: first half at lo, second at hi */
    uint8_t *a = (uint8_t *)malloc(0x10000);
    if (!a) return;
    memcpy(a, prog + lo, 0x8000); memcpy(a + 0x8000, prog + hi, 0x8000);
    add(even, a, 0x8000, 2, 0); add(odd, a, 0x8000, 2, 1);
    free(a);
}

/* one-byte-per-pixel tiles -> MAME's gfx region: four inverted bit planes of ntiles*8 bytes each */
static uint8_t *planes(const uint8_t *pix, uint32_t pix_size, uint32_t ntiles, uint32_t blank_lo, uint32_t blank_hi)
{
    uint32_t q = ntiles * 8, c; uint8_t *g;
    if (pix_size < ntiles * 64 || !(g = (uint8_t *)malloc((size_t)q * 4))) return NULL;
    for (c = 0; c < ntiles; c++) {
        const uint8_t *t = pix + (size_t)((((c >> 10) ^ 2) << 10) | (c & 1023)) * 64;
        int r, k, x;
        for (r = 0; r < 8; r++)
            for (k = 0; k < 4; k++) {                      /* plane k = bit 3-k, stored in quarter 3-k */
                unsigned v = 0;
                for (x = 0; x < 8; x++) v |= ((t[r * 8 + x] >> (3 - k)) & 1u) << (7 - x);
                g[(size_t)(3 - k) * q + c * 8 + r] = (uint8_t)(255 - v);
            }
    }
    for (c = 0; c < 4 && blank_hi; c++) memset(g + (size_t)c * q + blank_lo * 8, 0, (blank_hi - blank_lo) * 8);   /* unused: 0x00 in the chip */
    return g;
}

/* the 2-bit font (one byte per pixel) -> the 16 KB alpha chip: 1024 chars, those past the disc's blank */
static void add_alpha(const char *name, const uint8_t *font, uint32_t font_size, uint8_t blank)
{
    uint8_t *o = (uint8_t *)malloc(0x4000); uint32_t c; int r, i;
    static const int xs[8] = {0, 1, 2, 3, 8, 9, 10, 11};
    if (!o) return;
    for (c = 0; c < 1024; c++) {
        if (c >= font_size / 64) { memset(o + c * 16, blank, 16); continue; }
        for (r = 0; r < 8; r++) {
            unsigned w = 0;
            for (i = 0; i < 8; i++) { unsigned v = font[c * 64 + r * 8 + i]; w |= ((v >> 1) & 1u) << (15 - xs[i]) | (v & 1u) << (11 - xs[i]); }
            o[c * 16 + r * 2] = (uint8_t)(w >> 8); o[c * 16 + r * 2 + 1] = (uint8_t)w;
        }
    }
    add(name, o, 0x4000, 1, 0);
    free(o);
}

static uint8_t *loose(disc *f, span s, uint32_t *size)  /* a whole loose file */
{
    uint8_t *o;
    if (!s.size || !(o = (uint8_t *)malloc(s.size))) return NULL;
    if (!rd_at(f, s.off, o, s.size)) { free(o); return NULL; }
    *size = s.size; return o;
}
static void build_g1_from(disc *f, span s, uint8_t *prog, uint32_t np, uint8_t *pix, uint32_t ng, uint8_t *font, uint32_t na);
static void build_g1(disc *f, span s)
{
    uint32_t np, ng, na; uint8_t *prog = sr_file(f, s, "fixedcpu.ga4", &np), *pix = sr_file(f, s, "pfmobrom.gau", &ng),
                                  *font = sr_file(f, s, "anrom.gau", &na);
    build_g1_from(f, s, prog, np, pix, ng, font, na);
}
static void build_g1_from(disc *f, span s, uint8_t *prog, uint32_t np, uint8_t *pix, uint32_t ng, uint8_t *font, uint32_t na)
{
    uint8_t *g;
    static const char *gn[8] = {"136037-111.1a", "136037-112.1b", "136037-113.1l", "136037-114.1mn",
                                "136037-115.2a", "136037-116.2b", "136037-117.2l", "136037-118.2mn"};
    int i;
    if (prog && np >= 0x50000) {
        add_cont("136037-1307.9a", "136037-1308.9b", prog, 0x8000, 0x0);
        add("136037-205.10a", prog + 0x38000, 0x4000, 2, 0); add("136037-206.10b", prog + 0x38000, 0x4000, 2, 1);
        add_cont("136037-1409.7a", "136037-1410.7b", prog, 0x48000, 0x40000);
    }
    if (pix && (g = planes(pix, ng, 8192, 5888, 6144))) {
        for (i = 0; i < 8; i++) add(gn[i], g + (size_t)(i >> 1) * 0x10000 + (i & 1) * 0x8000, 0x8000, 1, 0);
        free(g);
    }
    if (font) add_alpha("136037-104.6p", font, na, 0x00);
    if (!prog && !pix) {                                 /* Midway Arcade Origins */
        uint32_t n;
        if ((prog = mao_prog(f, s, "gauntlet.68k.qz", "gauntlet.2.68k.qz", &n)) && n >= 0x50000) {
            add_cont("136037-1307.9a", "136037-1308.9b", prog, 0x8000, 0x0);
            add("136037-205.10a", prog + 0x38000, 0x4000, 2, 0); add("136037-206.10b", prog + 0x38000, 0x4000, 2, 1);
            add_cont("136037-1409.7a", "136037-1410.7b", prog, 0x48000, 0x40000);
        }
        if ((g = sr_qz(f, s, "gauntlet.2.grom.qz", &n)) && n >= 0x40000) for (i = 0; i < 8; i++) add(gn[i], g + (size_t)i * 0x8000, 0x8000, 1, 0);
        free(g);
        if ((g = sr_qz(f, s, "gauntlet.1.grom.qz", &n))) mao_font("136037-104.6p", g, n, 0x00);
        free(g);
    }
    free(prog); free(pix); free(font);
}

static void build_g2(disc *f, span s)
{
    uint32_t np, ng, na; uint8_t *prog = sr_file(f, s, "fixedcpu.gii", &np), *pix = sr_file(f, s, "pfmobrom.gii", &ng),
                                  *font = sr_file(f, s, "anrom.gii", &na), *g;
    static const char *gn[4][3] = {{"136043-1111.1a", "136037-112.1b", "136043-1123.1c"}, {"136043-1113.1l", "136037-114.1mn", "136043-1124.1p"},
                                   {"136043-1115.2a", "136037-116.2b", "136043-1125.2c"}, {"136043-1117.2l", "136037-118.2mn", "136043-1126.2p"}};
    int k;
    if (prog && np >= 0x60000) {
        add_cont("136037-1307.9a", "136037-1308.9b", prog, 0x8000, 0x0);
        add("136043-1105.10a", prog + 0x38000, 0x4000, 2, 0); add("136043-1106.10b", prog + 0x38000, 0x4000, 2, 1);
        add_cont("136043-1109.7a", "136043-1110.7b", prog, 0x48000, 0x40000);
        add_cont("136043-1121.6a", "136043-1122.6b", prog, 0x58000, 0x50000);
    }
    if (pix && (g = planes(pix, ng, 12288, 0, 0))) {       /* per plane: 32K chip, 32K chip, 16K chip (loaded twice) */
        for (k = 0; k < 4; k++) {
            add(gn[k][0], g + (size_t)k * 0x18000, 0x8000, 1, 0);
            add(gn[k][1], g + (size_t)k * 0x18000 + 0x8000, 0x8000, 1, 0);
            add(gn[k][2], g + (size_t)k * 0x18000 + 0x10000, 0x4000, 1, 0);
        }
        free(g);
    }
    if (font) add_alpha("136043-1104.6p", font, na, 0xFF);
    if (!prog && !pix) {                                 /* Midway Arcade Origins (also the sound board) */
        static const char *gm[12] = {"136043-1111.1a", "136037-112.1b", "136043-1123.1c", "136043-1113.1l", "136037-114.1mn", "136043-1124.1p",
                                     "136043-1115.2a", "136037-116.2b", "136043-1125.2c", "136043-1117.2l", "136037-118.2mn", "136043-1126.2p"};
        uint32_t n;
        if ((prog = mao_prog(f, s, "gauntlet2_4a.68k.qz", "gauntlet2_4a.2.68k.qz", &n)) && n >= 0x60000) {
            add_cont("136037-1307.9a", "136037-1308.9b", prog, 0x8000, 0x0);
            add("136043-1105.10a", prog + 0x38000, 0x4000, 2, 0); add("136043-1106.10b", prog + 0x38000, 0x4000, 2, 1);
            add_cont("136043-1109.7a", "136043-1110.7b", prog, 0x48000, 0x40000);
            add_cont("136043-1121.6a", "136043-1122.6b", prog, 0x58000, 0x50000);
        }
        if ((g = sr_qz(f, s, "gauntlet2.2.grom.qz", &n)) && n >= 0x60000)   /* per plane: 32K, 32K, 16K (loaded twice) */
            for (k = 0; k < 12; k++) add(gm[k], g + (size_t)(k / 3) * 0x18000 + (size_t)(k % 3) * 0x8000, k % 3 == 2 ? 0x4000 : 0x8000, 1, 0);
        free(g);
        if ((g = sr_qz(f, s, "gauntlet2.1.grom.qz", &n))) mao_font("136043-1104.6p", g, n, 0xFF);
        free(g);
        if ((g = sr_qz(f, s, "gauntlet2.6502.qz", &n)) && n >= 0xC000) {
            add("136043-1120.16r", g, 0x4000, 1, 0); add("136043-1119.16s", g + 0x4000, 0x8000, 1, 0); }
        free(g);
    }
    free(prog); free(pix); free(font);
}

static void clear_cache(void)
{
    int i;
    for (i = 0; i < n_roms; i++) free(roms[i].data);
    n_roms = 0; cache_path[0] = 0;
}

/* rebuild the chips of the disc at path (kept until another disc is asked for); 1 = a Gauntlet disc */
static int find(disc *f, found_t *fd)              /* the archives on the disc; 0 = no disc file system */
{
    memset(fd, 0, sizeof *fd);
    return gamecube(f, fd) || xbox(f, fd) || iso9660(f, fd);
}
static int load(const char *path)
{
    disc *f; found_t fd;
    if (cache_path[0] && !strcmp(cache_path, path)) return n_roms > 0;
    clear_cache();
    snprintf(cache_path, sizeof cache_path, "%s", path);
    if (!(f = disc_open(path))) return 0;
    if (find(f, &fd)) {
        if (fd.g1.size) build_g1(f, fd.g1);
        else if (fd.l_prog.size) {                       /* Midway's Greatest Arcade Hits Vol. 2 (Dreamcast): the files loose */
            uint32_t np = 0, ng = 0, na = 0; uint8_t *prog = loose(f, fd.l_prog, &np), *pix = loose(f, fd.l_pix, &ng), *font = loose(f, fd.l_font, &na);
            span none = {0, 0};
            if (prog && pix) build_g1_from(f, none, prog, np, pix, ng, font, na); else { free(prog); free(pix); free(font); }
        }
        if (fd.g2.size) build_g2(f, fd.g2);
    }
    disc_close(f);
    return n_roms > 0;
}

int mat_disc_name(const char *path)
{
    size_t l = strlen(path); char e[5]; int i;
    if (l < 4) return 0;
    for (i = 0; i < 4; i++) e[i] = (char)tolower((unsigned char)path[l - 4 + i]);
    e[4] = 0;
    return !strcmp(e, ".iso") || !strcmp(e, ".gcm") || !strcmp(e, ".chd");
}

uint32_t mat_crc32(const uint8_t *p, size_t n)
{
    static uint32_t t[256]; uint32_t c = 0xFFFFFFFFu;
    if (!t[1]) { uint32_t k, v; int b; for (k = 0; k < 256; k++) { v = k; for (b = 0; b < 8; b++) v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1; t[k] = v; } }
    while (n--) c = t[(c ^ *p++) & 255] ^ (c >> 8);
    return ~c;
}

int mat_disc_members(const char *path, void (*cb)(const char *disc, const char *name, uint32_t crc, uint32_t size, void *ud), void *ud)
{
    int i;
    if (!load(path)) return 0;
    for (i = 0; i < n_roms; i++) cb(path, roms[i].name, mat_crc32(roms[i].data, roms[i].size), roms[i].size, ud);
    return 1;
}

uint8_t *mat_disc_read(const char *path, const char *name, size_t *size)
{
    int i; uint8_t *o;
    if (!load(path)) return NULL;
    for (i = 0; i < n_roms; i++)
        if (!strcmp(roms[i].name, name) && (o = (uint8_t *)malloc(roms[i].size))) {
            memcpy(o, roms[i].data, roms[i].size); *size = roms[i].size; return o;
        }
    return NULL;
}

/* ------------------------------------------------------------------ Gauntlet II's voice and effects
   The discs have no sound board ROMs, but they carry its sounds as recordings, named by the arcade's
   service-mode sound test: G2-N.wav. N 1-73 = sound effect N (the numbers g2_sfx.bin uses);
   N 74-213 = narration, phrase NARR[N - 74] (the numbers g2_speech.bin uses -- the sound board's own
   table from test number to phrase, checked against the user's sound-test listening, G2_SOUND_TEST.txt).
   Recordings: 16-bit raw PCM, GameCube big-endian, Xbox little-endian (told apart by which reading is
   smoother), 22050 / 44010 Hz, a few long music pieces 44100 Hz (stereo on Xbox). Both files are made
   at 22050 Hz (their headers carry the rate). Checked: every pairing has the expected length
   (effects end later or earlier by their tails; looping pieces are cut at 8 s as from the board). */
static const unsigned char NARR[140] = {
    1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 14, 15, 16, 17, 22, 24, 28, 29, 31,
    32, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 57, 58, 59, 60, 61, 62, 63, 64, 65,
    66, 67, 68, 69, 73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88,
    89, 90, 91, 92, 94, 97, 98, 100, 101, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111, 112,
    113, 115, 118, 120, 124, 126, 127, 128, 129, 130, 131, 132, 134, 135, 140, 141, 142, 143, 144, 145,
    146, 147, 148, 149, 150, 151, 152, 153, 154, 155, 156, 157, 160, 162, 158, 163, 164, 165, 166, 167,
    168, 169, 170, 171, 172, 173, 174, 175, 176, 177, 178, 179, 180, 181, 182, 183, 184, 185, 186, 188};
#define SND_RATE 22050
#define N_PHRASES 189
#define N_EFFECTS 74

/* sound test number n as mono samples at SND_RATE (malloc'd); NULL = not on the disc */
static int16_t *recording(disc *f, span s, int n, uint32_t *len)
{
    char name[16]; uint32_t size, i, frames, out_n; unsigned ch = 1, rate = 0; uint8_t *raw; int16_t *mono, *o;
    double le = 0, be = 0, step;
    snprintf(name, sizeof name, "G2-%d.wav", n);
    if (!(raw = sr_file_ex(f, s, name, &size, &ch, &rate))) return NULL;
    if (!ch || ch > 2 || rate < 4000) { free(raw); return NULL; }
    frames = size / (2 * ch);
    for (i = 1; i < frames && i < 40000; i++) {        /* byte order: the smoother reading wins */
        const uint8_t *p = raw + 2 * ch * i, *q = p - 2 * ch;
        le += abs((int16_t)(p[0] | p[1] << 8) - (int16_t)(q[0] | q[1] << 8));
        be += abs((int16_t)(p[0] << 8 | p[1]) - (int16_t)(q[0] << 8 | q[1]));
    }
    if (!(mono = (int16_t *)malloc((frames ? frames : 1) * sizeof *mono))) { free(raw); return NULL; }
    for (i = 0; i < frames; i++) {
        int sum = 0; unsigned c;
        for (c = 0; c < ch; c++) {
            const uint8_t *p = raw + 2 * (ch * i + c);
            sum += be < le ? (int16_t)(p[0] << 8 | p[1]) : (int16_t)(p[0] | p[1] << 8);
        }
        mono[i] = (int16_t)(sum / (int)ch);
    }
    free(raw);
    step = (double)rate / SND_RATE;                    /* to SND_RATE: averaged over each step, linear in between */
    out_n = (uint32_t)(frames / step);
    if (!(o = (int16_t *)malloc((out_n ? out_n : 1) * sizeof *o))) { free(mono); return NULL; }
    for (i = 0; i < out_n; i++) {
        double a = i * step, b = a + step, acc = 0; uint32_t k = (uint32_t)a, cnt = 0;
        if (step <= 1.0) { double t = a - k; acc = mono[k] * (1 - t) + (k + 1 < frames ? mono[k + 1] : mono[k]) * t; cnt = 1; }
        else for (; k < (uint32_t)b && k < frames; k++, cnt++) acc += mono[k];
        o[i] = (int16_t)(cnt ? acc / cnt : 0);
    }
    free(mono);
    *len = out_n;
    return o;
}

static disc *open_g2(const char *img, span *s)
{
    disc *f = disc_open(img); found_t fd;
    if (!f) return NULL;
    if (!find(f, &fd) || !fd.g2.size) { disc_close(f); return NULL; }
    *s = fd.g2;
    return f;
}
static void put32be(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static int write_all(const char *path, const uint8_t *d, size_t n)
{
    FILE *f = fopen(path, "wb"); int ok = f && fwrite(d, 1, n, f) == n;
    if (f && fclose(f)) ok = 0;
    return ok;
}

int mat_disc_has_g2(const char *img)
{
    span s; disc *f = open_g2(img, &s);
    if (f) disc_close(f);
    return f != NULL;
}

/* g2_speech.bin from the disc: "G2VO", u16 count, u16 rate, (u32 offset, u32 samples) per phrase,
   signed 8-bit; each phrase peak-levelled as g2_speech.py does (peak 114/128) */
int mat_disc_g2_voice(const char *img, const char *out_path)
{
    span s; disc *f = open_g2(img, &s); int16_t *clip[N_PHRASES] = {0}; uint32_t len[N_PHRASES] = {0}, k, total = 8 + 8 * N_PHRASES, pos;
    uint8_t *file; int n, got = 0, ok;
    if (!f) return 0;
    for (n = 0; n < 140; n++) {
        int p = NARR[n];
        if (!clip[p] && (clip[p] = recording(f, s, 74 + n, &len[p]))) { total += len[p]; got++; }
    }
    disc_close(f);
    if (got < 100 || !(file = (uint8_t *)calloc(total, 1))) { for (n = 0; n < N_PHRASES; n++) free(clip[n]); return 0; }
    memcpy(file, "G2VO", 4); file[4] = 0; file[5] = N_PHRASES; file[6] = SND_RATE >> 8; file[7] = SND_RATE & 0xFF;
    pos = 8 + 8 * N_PHRASES;
    for (n = 0; n < N_PHRASES; n++) {
        int peak = 1;
        put32be(file + 8 + 8 * n, pos); put32be(file + 12 + 8 * n, len[n]);
        for (k = 0; k < len[n]; k++) if (abs(clip[n][k]) > peak) peak = abs(clip[n][k]);
        for (k = 0; k < len[n]; k++) { long v = lrint(clip[n][k] * 114.0 / peak); file[pos++] = (uint8_t)(int8_t)(v > 127 ? 127 : v < -127 ? -127 : v); }
        free(clip[n]);
    }
    ok = write_all(out_path, file, total);
    free(file);
    return ok;
}

/* g2_sfx.bin from the disc: "G2FX", u16 count, u16 rate, (u32 offset, u32 samples) per effect, s16 LE;
   one gain for all (peak 29000, as from the board); at most 8 s each with a short fade, as from the board */
int mat_disc_g2_sfx(const char *img, const char *out_path)
{
    span s; disc *f = open_g2(img, &s); int16_t *clip[N_EFFECTS] = {0}; uint32_t len[N_EFFECTS] = {0}, k, pos; size_t total = 8 + 8 * N_EFFECTS;
    uint8_t *file; int n, got = 0, ok, peak = 1; double g;
    if (!f) return 0;
    for (n = 1; n < N_EFFECTS; n++)
        if ((clip[n] = recording(f, s, n, &len[n]))) {
            got++;
            if (len[n] > 8 * SND_RATE) {
                len[n] = 8 * SND_RATE;
                for (k = 0; k < 400; k++) clip[n][len[n] - 1 - k] = (int16_t)(clip[n][len[n] - 1 - k] * (int)k / 400);
            }
            total += 2 * (size_t)len[n];
            for (k = 0; k < len[n]; k++) if (abs(clip[n][k]) > peak) peak = abs(clip[n][k]);
        }
    disc_close(f);
    if (got < 40 || !(file = (uint8_t *)calloc(total, 1))) { for (n = 0; n < N_EFFECTS; n++) free(clip[n]); return 0; }
    memcpy(file, "G2FX", 4); file[4] = 0; file[5] = N_EFFECTS; file[6] = SND_RATE >> 8; file[7] = SND_RATE & 0xFF;
    g = 29000.0 / peak; pos = 8 + 8 * N_EFFECTS;
    for (n = 0; n < N_EFFECTS; n++) {
        put32be(file + 8 + 8 * n, pos); put32be(file + 12 + 8 * n, len[n]);
        for (k = 0; k < len[n]; k++) { int v = (int)lrint(clip[n][k] * g); file[pos++] = (uint8_t)v; file[pos++] = (uint8_t)(v >> 8); }
        free(clip[n]);
    }
    ok = write_all(out_path, file, total);
    free(file);
    return ok;
}
