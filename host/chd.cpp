/* chd.cpp -- reading MAME "CHD" disc images (version 5), enough for the player's own PS2 discs
   (user, 2026-11-25: Midway Arcade Treasures 1 and 2 for PS2 as .chd).

   A CHD stores the disc in blocks ("hunks") that are compressed one by one. Version 5 layout
   (all numbers big-endian): a 124-byte header (tag "MComprHD", up to four codec names, the
   disc's size, where the block map and the metadata are, block size, unit size); metadata entries
   (for a CD: "CHT2" text naming each track's type); the block map, itself compressed: a small
   Huffman code gives each block's kind (codec 0-3, stored, "same as block n", runs of repeats),
   then a bit stream gives each block's length, its CRC16 and the offsets of copies.

   Discs made with chdman createcd ("cdlz"/"cdzl"/"cdfl" codecs) hold 2448-byte frames (2352 of
   sector data + 96 of subcode); each block's frames are compressed as all their sector data,
   then all their subcode. cdlz = LZMA + deflate, cdzl = deflate + deflate, cdfl = FLAC (16-bit
   stereo, big-endian samples) + deflate. Discs made with createdvd ("lzma"/"zlib") hold plain
   2048-byte sectors. Every block read is checked against the map's CRC16.

   The LZMA and FLAC decoders here are our own, written from the formats' descriptions (only what
   these blocks use: LZMA with no end marker, FLAC frames without a stream header). Dreamcast GD-ROM
   CHDs ("CHGD" tracks) are read through a sector map (track 3 at sector 45000; tracks padded to 4 frames). Not handled:
   the "huff" and "zstd" codecs, parent (delta) CHDs, uncompressed CHDs -- such a file is refused. */
#define _FILE_OFFSET_BITS 64
#ifndef _WIN32
#define _XOPEN_SOURCE 700
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "chd.h"
#include "g4data.h"

#ifdef _WIN32
#define fseek64 _fseeki64
#else
#define fseek64 fseeko
#endif

/* ------------------------------------------------------------------ LZMA (raw stream, no end marker) */
typedef struct { const uint8_t *in, *end; uint32_t range, code; } rc_t;
static uint8_t rc_byte(rc_t *r) { return r->in < r->end ? *r->in++ : 0; }
static void rc_norm(rc_t *r) { if (r->range < (1u << 24)) { r->range <<= 8; r->code = r->code << 8 | rc_byte(r); } }
static int rc_bit(rc_t *r, uint16_t *p)
{
    uint32_t bound; rc_norm(r);
    bound = (r->range >> 11) * *p;
    if (r->code < bound) { r->range = bound; *p += (2048 - *p) >> 5; return 0; }
    r->range -= bound; r->code -= bound; *p -= *p >> 5; return 1;
}
static uint32_t rc_direct(rc_t *r, int n)
{
    uint32_t v = 0;
    while (n--) { rc_norm(r); r->range >>= 1; v <<= 1; if (r->code >= r->range) { r->code -= r->range; v |= 1; } }
    return v;
}
static uint32_t rc_tree(rc_t *r, uint16_t *p, int n) { uint32_t m = 1; int i; for (i = 0; i < n; i++) m = m << 1 | (uint32_t)rc_bit(r, p + m); return m - (1u << n); }
static uint32_t rc_rtree(rc_t *r, uint16_t *p, int n)   /* least significant bit first */
{
    uint32_t m = 1, v = 0; int i;
    for (i = 0; i < n; i++) { int b = rc_bit(r, p + m); m = m << 1 | (uint32_t)b; v |= (uint32_t)b << i; }
    return v;
}
typedef struct { uint16_t choice, choice2, low[16][8], mid[16][8], high[256]; } lzlen_t;
static uint32_t lz_len(rc_t *r, lzlen_t *l, int ps)
{
    if (!rc_bit(r, &l->choice)) return rc_tree(r, l->low[ps], 3);
    if (!rc_bit(r, &l->choice2)) return 8 + rc_tree(r, l->mid[ps], 3);
    return 16 + rc_tree(r, l->high, 8);
}
typedef struct {
    uint16_t is_match[12][16], is_rep[12], g0[12], g1[12], g2[12], rep0_long[12][16];
    uint16_t slot[4][64], spec[115], align[16];
    lzlen_t len, rep_len;
    uint16_t lit[0x300 * 16];                              /* lc + lp <= 4 */
} lzprob_t;
/* decode exactly out_n bytes; lc/lp/pb as given; 1 = ok */
static int lzma_raw(const uint8_t *in, size_t n, uint8_t *out, size_t out_n, int lc, int lp, int pb)
{
    lzprob_t *P; rc_t r; size_t pos = 0; uint32_t rep0 = 0, rep1 = 0, rep2 = 0, rep3 = 0; int state = 0, i;
    if (lc + lp > 4 || n < 5 || !(P = (lzprob_t *)malloc(sizeof *P))) return 0;
    { uint16_t *q = (uint16_t *)P; size_t k; for (k = 0; k < sizeof *P / 2; k++) q[k] = 1024; }
    r.in = in + 1; r.end = in + n; r.range = 0xFFFFFFFFu; r.code = 0;
    for (i = 0; i < 4; i++) r.code = r.code << 8 | rc_byte(&r);
    while (pos < out_n) {
        int ps = (int)(pos & ((1u << pb) - 1));
        if (!rc_bit(&r, &P->is_match[state][ps])) {        /* a literal byte */
            uint8_t prev = pos ? out[pos - 1] : 0;
            uint16_t *lp_ = P->lit + 0x300 * ((((uint32_t)pos & ((1u << lp) - 1)) << lc) + ((uint32_t)prev >> (8 - lc)));
            uint32_t sym = 1;
            if (state >= 7 && pos > rep0) {                /* after a match: guided by the byte at rep0 */
                uint32_t mb = out[pos - rep0 - 1];
                while (sym < 0x100) {
                    uint32_t bit_m = (mb >> 7) & 1; int b; mb <<= 1;
                    b = rc_bit(&r, lp_ + 0x100 + (bit_m << 8) + sym); sym = sym << 1 | (uint32_t)b;
                    if ((uint32_t)b != bit_m) break;
                }
            }
            while (sym < 0x100) sym = sym << 1 | (uint32_t)rc_bit(&r, lp_ + sym);
            out[pos++] = (uint8_t)sym;
            state = state < 4 ? 0 : state < 10 ? state - 3 : state - 6;
            continue;
        }
        {
            uint32_t len;
            if (!rc_bit(&r, &P->is_rep[state])) {          /* a new match */
                uint32_t ls, slot, dist;
                rep3 = rep2; rep2 = rep1; rep1 = rep0;
                len = lz_len(&r, &P->len, ps);
                state = state < 7 ? 7 : 10;
                ls = len < 3 ? len : 3;
                slot = rc_tree(&r, P->slot[ls], 6);
                if (slot < 4) dist = slot;
                else {
                    int nd = (int)(slot >> 1) - 1;
                    dist = (2 | (slot & 1)) << nd;
                    if (slot < 14) dist += rc_rtree(&r, P->spec + dist - slot - 1, nd);
                    else dist += rc_direct(&r, nd - 4) << 4, dist += rc_rtree(&r, P->align, 4);
                }
                if (dist == 0xFFFFFFFFu) break;            /* end marker */
                rep0 = dist;
            } else {
                if (!rc_bit(&r, &P->g0[state])) {
                    if (!rc_bit(&r, &P->rep0_long[state][ps])) {   /* one byte from rep0 */
                        if (pos <= rep0) { free(P); return 0; }
                        out[pos] = out[pos - rep0 - 1]; pos++;
                        state = state < 7 ? 9 : 11;
                        continue;
                    }
                } else {
                    uint32_t d;
                    if (!rc_bit(&r, &P->g1[state])) d = rep1;
                    else { if (!rc_bit(&r, &P->g2[state])) d = rep2; else { d = rep3; rep3 = rep2; } rep2 = rep1; }
                    rep1 = rep0; rep0 = d;
                }
                len = lz_len(&r, &P->rep_len, ps);
                state = state < 7 ? 8 : 11;
            }
            len += 2;
            if (pos <= rep0) { free(P); return 0; }
            while (len-- && pos < out_n) { out[pos] = out[pos - rep0 - 1]; pos++; }
        }
    }
    free(P);
    return pos == out_n;
}

/* ------------------------------------------------------------------ FLAC frames (no stream header) */
typedef struct { const uint8_t *p; size_t n, bit; int bad; } br_t;
static uint32_t br_read(br_t *b, int n)
{
    uint32_t v = 0;
    while (n-- > 0) {
        size_t byte = b->bit >> 3;
        if (byte >= b->n) { b->bad = 1; return 0; }
        v = v << 1 | ((b->p[byte] >> (7 - (b->bit & 7))) & 1u); b->bit++;
    }
    return v;
}
static int32_t br_signed(br_t *b, int n) { uint32_t v = br_read(b, n); return n ? (int32_t)(v << (32 - n)) >> (32 - n) : 0; }
static uint32_t br_unary(br_t *b) { uint32_t q = 0; while (!br_read(b, 1) && !b->bad) q++; return q; }

static int flac_residual(br_t *b, int32_t *res, int bs, int order)
{
    int method = (int)br_read(b, 2), po = (int)br_read(b, 4), parts = 1 << po, pb = method ? 5 : 4, esc = method ? 31 : 15, p, k = 0;
    if (method > 1) return 0;
    for (p = 0; p < parts; p++) {
        int cnt = (bs >> po) - (p ? 0 : order), param = (int)br_read(b, pb), i;
        if (cnt < 0) return 0;
        if (param == esc) { int nb = (int)br_read(b, 5); for (i = 0; i < cnt; i++) res[k++] = br_signed(b, nb); }
        else for (i = 0; i < cnt; i++) { uint32_t v = br_unary(b) << param | br_read(b, param); res[k++] = (int32_t)(v >> 1) ^ -(int32_t)(v & 1); }
        if (b->bad) return 0;
    }
    return 1;
}
static int flac_subframe(br_t *b, int32_t *s, int bs, int bps)
{
    int type, wasted = 0, i, j;
    if (br_read(b, 1)) return 0;
    type = (int)br_read(b, 6);
    if (br_read(b, 1)) { wasted = (int)br_unary(b) + 1; bps -= wasted; }
    if (type == 0) { int32_t v = br_signed(b, bps); for (i = 0; i < bs; i++) s[i] = v; }
    else if (type == 1) for (i = 0; i < bs; i++) s[i] = br_signed(b, bps);
    else if (type >= 8 && type <= 12) {                    /* fixed predictor */
        int order = type - 8;
        for (i = 0; i < order; i++) s[i] = br_signed(b, bps);
        if (!flac_residual(b, s + order, bs, order)) return 0;
        for (i = order; i < bs; i++)
            switch (order) {
            case 1: s[i] += s[i - 1]; break;
            case 2: s[i] += 2 * s[i - 1] - s[i - 2]; break;
            case 3: s[i] += 3 * s[i - 1] - 3 * s[i - 2] + s[i - 3]; break;
            case 4: s[i] += 4 * s[i - 1] - 6 * s[i - 2] + 4 * s[i - 3] - s[i - 4]; break;
            default: break;
            }
    } else if (type >= 32) {                               /* linear prediction */
        int order = (type & 31) + 1, prec, shift; int32_t c[32];
        for (i = 0; i < order; i++) s[i] = br_signed(b, bps);
        prec = (int)br_read(b, 4) + 1; if (prec == 16) return 0;
        shift = br_signed(b, 5); if (shift < 0) return 0;
        for (i = 0; i < order; i++) c[i] = br_signed(b, prec);
        if (!flac_residual(b, s + order, bs, order)) return 0;
        for (i = order; i < bs; i++) { int64_t sum = 0; for (j = 0; j < order; j++) sum += (int64_t)c[j] * s[i - 1 - j]; s[i] += (int32_t)(sum >> shift); }
    } else return 0;
    if (wasted) for (i = 0; i < bs; i++) s[i] = (int32_t)((uint32_t)s[i] << wasted);
    return !b->bad;
}
/* decode frames until out_n bytes of 16-bit stereo, written big-endian; *used = bytes of input read. 1 = ok */
static int flac_cd(const uint8_t *in, size_t n, uint8_t *out, size_t out_n, size_t *used)
{
    br_t b = {in, n, 0, 0}; size_t pos = 0; int32_t *ch[2]; int ok = 1;
    ch[0] = (int32_t *)malloc(65536 * sizeof(int32_t)); ch[1] = (int32_t *)malloc(65536 * sizeof(int32_t));
    if (!ch[0] || !ch[1]) { free(ch[0]); free(ch[1]); return 0; }
    while (pos < out_n && ok) {
        int bsc, src, ca, ssc, bs, bps, c, i;
        b.bit = (b.bit + 7) & ~(size_t)7;
        if (br_read(&b, 15) != 0x7FFC) { ok = 0; break; }    /* sync 0x3FFE + reserved 0 */
        br_read(&b, 1);                                    /* blocking strategy */
        bsc = (int)br_read(&b, 4); src = (int)br_read(&b, 4); ca = (int)br_read(&b, 4); ssc = (int)br_read(&b, 3); br_read(&b, 1);
        { uint32_t x = br_read(&b, 8); int extra = 0; while (x & 0x80) { extra++; x = (x << 1) & 0xFF; } if (extra) extra--; while (extra--) br_read(&b, 8); }   /* frame number */
        bs = bsc == 1 ? 192 : bsc >= 2 && bsc <= 5 ? 576 << (bsc - 2) : bsc == 6 ? (int)br_read(&b, 8) + 1
           : bsc == 7 ? (int)br_read(&b, 16) + 1 : bsc >= 8 ? 256 << (bsc - 8) : 0;
        if (src == 12) br_read(&b, 8); else if (src == 13 || src == 14) br_read(&b, 16);
        br_read(&b, 8);                                    /* CRC-8 */
        bps = ssc == 1 ? 8 : ssc == 2 ? 12 : ssc == 4 ? 16 : ssc == 5 ? 20 : ssc == 6 ? 24 : 16;
        if (!bs || (ca != 1 && ca < 8) || ca > 10) { ok = 0; break; }
        for (c = 0; c < 2 && ok; c++) ok = flac_subframe(&b, ch[c], bs, bps + ((ca == 8 && c == 1) || (ca == 9 && c == 0) || (ca == 10 && c == 1)));
        if (!ok) break;
        b.bit = (b.bit + 7) & ~(size_t)7; br_read(&b, 16);  /* CRC-16 */
        for (i = 0; i < bs && pos + 4 <= out_n; i++) {
            int32_t l = ch[0][i], rr = ch[1][i];
            if (ca == 8) rr = l - rr;
            else if (ca == 9) l = l + rr;
            else if (ca == 10) { int32_t m = (l << 1) | (rr & 1); l = (m + rr) >> 1; rr = (m - rr) >> 1; }
            out[pos++] = (uint8_t)(l >> 8); out[pos++] = (uint8_t)l; out[pos++] = (uint8_t)(rr >> 8); out[pos++] = (uint8_t)rr;
        }
        if (b.bad) ok = 0;
    }
    free(ch[0]); free(ch[1]);
    *used = (b.bit + 7) >> 3;
    return ok && pos == out_n;
}

/* ------------------------------------------------------------------ the CHD file */
struct chd {
    FILE *f;
    uint32_t hunk, unit, nhunks, codec[4];
    uint64_t logical;
    uint8_t *map;                      /* per hunk 12 bytes: kind, length (3), offset (6), crc (2) */
    int cd;                            /* 1 = CD frames of 2448 bytes */
    int sector_size, sector_skip;      /* user data per frame and where it starts (CD: 2048 at 0 / 16 / 24) */
    uint32_t cached; uint8_t *buf, *tmp;
    int gd, ntr;                       /* Dreamcast GD-ROM (CHGD metadata): its tracks, to turn a disc sector into a frame */
    struct { uint32_t lba, frame, count; } tr[100];
};
#define CODEC(a, b, c, d) ((uint32_t)(a) << 24 | (uint32_t)(b) << 16 | (uint32_t)(c) << 8 | (uint32_t)(d))
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint64_t be48(const uint8_t *p) { return (uint64_t)be32(p) << 16 | (uint32_t)p[4] << 8 | p[5]; }
static uint64_t be64(const uint8_t *p) { return (uint64_t)be32(p) << 32 | be32(p + 4); }
static int rd_at(FILE *f, uint64_t off, void *buf, size_t n) { return fseek64(f, (int64_t)off, SEEK_SET) == 0 && fread(buf, 1, n, f) == n; }
static uint16_t crc16(const uint8_t *p, size_t n)
{
    uint16_t c = 0xFFFF; int k;
    while (n--) { c ^= (uint16_t)(*p++ << 8); for (k = 0; k < 8; k++) c = (uint16_t)(c & 0x8000 ? (c << 1) ^ 0x1021 : c << 1); }
    return c;
}

/* the map's Huffman code: 16 symbols, at most 8 bits, lengths sent run-length coded */
static int huff_build(br_t *b, uint8_t lut[256][2])
{
    int lens[16], n = 0, histo[33] = {0}, cl, start = 0, s, k;
    while (n < 16) {
        int x = (int)br_read(b, 4);
        if (x != 1) lens[n++] = x;
        else { x = (int)br_read(b, 4); if (x == 1) lens[n++] = 1; else { int rep = (int)br_read(b, 4) + 3; while (rep-- && n < 16) lens[n++] = x; } }
        if (b->bad) return 0;
    }
    for (s = 0; s < 16; s++) { if (lens[s] > 8) return 0; histo[lens[s]]++; }
    for (cl = 32; cl > 0; cl--) { int next = (start + histo[cl]) >> 1; histo[cl] = start; start = next; }
    memset(lut, 0, 512);
    for (s = 0; s < 16; s++)
        if (lens[s]) { int code = histo[lens[s]]++, base = code << (8 - lens[s]); for (k = 0; k < 1 << (8 - lens[s]); k++) if (base + k < 256) { lut[base + k][0] = (uint8_t)s; lut[base + k][1] = (uint8_t)lens[s]; } }
    return 1;
}
static int huff_get(br_t *b, uint8_t lut[256][2])
{
    size_t keep = b->bit; uint32_t v = 0; int i;
    for (i = 0; i < 8; i++) { size_t byte = b->bit >> 3; v = v << 1 | (byte < b->n ? (b->p[byte] >> (7 - (b->bit & 7))) & 1u : 0); b->bit++; }
    b->bit = keep + (lut[v][1] ? lut[v][1] : 8);
    if (b->bit > b->n * 8) b->bad = 1;
    return lut[v][0];
}

void chd_close(chd *c)
{
    if (!c) return;
    if (c->f) fclose(c->f);
    free(c->map); free(c->buf); free(c->tmp); free(c);
}

chd *chd_open(const char *path)
{
    uint8_t h[124], mh[16], *cmap = NULL; chd *c = (chd *)calloc(1, sizeof *c); uint64_t mapoff, meta;
    uint32_t mapbytes, i; int lb, sb; br_t b; uint8_t lut[256][2];
    if (!c || !(c->f = fopen(path, "rb"))) { chd_close(c); return NULL; }
    if (!rd_at(c->f, 0, h, sizeof h) || memcmp(h, "MComprHD", 8) || be32(h + 12) != 5) goto fail;
    for (i = 0; i < 4; i++) c->codec[i] = be32(h + 16 + 4 * i);
    c->logical = be64(h + 32); mapoff = be64(h + 40); meta = be64(h + 48); c->hunk = be32(h + 56); c->unit = be32(h + 60);
    if (!c->hunk || c->hunk > 0x100000 || !c->unit || !c->codec[0]) goto fail;   /* uncompressed CHDs not handled */
    c->nhunks = (uint32_t)((c->logical + c->hunk - 1) / c->hunk);
    /* the track type, from the metadata: CD (CHT2/CHTR text) or DVD */
    c->sector_size = 2048; c->sector_skip = 0;
    while (meta) {
        uint8_t m[16]; char txt[256]; uint32_t len;
        if (!rd_at(c->f, meta, m, 16)) goto fail;
        len = (uint32_t)m[5] << 16 | (uint32_t)m[6] << 8 | m[7];
        if (!memcmp(m, "CHGD", 4)) {                     /* Dreamcast GD-ROM: every track (frames, each track padded to a
                                                           multiple of 4 in the CHD); the first one sets the sector type below */
            size_t l = len < sizeof txt - 1 ? len : sizeof txt - 1; const char *q; unsigned fr = 0;
            if (!rd_at(c->f, meta + 16, txt, l)) goto fail;
            txt[l] = 0;
            if ((q = strstr(txt, "FRAMES:"))) fr = (unsigned)strtoul(q + 7, NULL, 10);
            if (c->ntr < 100) c->tr[c->ntr++].count = fr;
            c->gd = 1;
            if (c->ntr > 1) { meta = be64(m + 8); continue; }
        }
        if (!memcmp(m, "CHT2", 4) || !memcmp(m, "CHTR", 4) || !memcmp(m, "CHGD", 4)) {
            size_t l = len < sizeof txt - 1 ? len : sizeof txt - 1;
            if (!rd_at(c->f, meta + 16, txt, l)) goto fail;
            txt[l] = 0; c->cd = 1;
            if (strstr(txt, "TYPE:MODE1_RAW") || strstr(txt, "TYPE:MODE1/2352")) c->sector_skip = 16;
            else if (strstr(txt, "TYPE:MODE2_RAW") || strstr(txt, "TYPE:MODE2/2352") || strstr(txt, "TYPE:MODE2_FORM1")) c->sector_skip = 24;
            else if (!strstr(txt, "TYPE:MODE1")) goto fail;     /* audio or unusual first track */
            if (!c->gd) break;                              /* the first track holds the file system */
        }
        meta = be64(m + 8);
    }
    if (c->gd) {                                         /* sectors: tracks 1-2 from 0, track 3 (high density) from 45000 */
        uint32_t frame = 0, lba = 0; int t;
        for (t = 0; t < c->ntr; t++) {
            if (t == 2) lba = 45000;
            c->tr[t].lba = lba; c->tr[t].frame = frame;
            lba += c->tr[t].count; frame += (c->tr[t].count + 3) & ~3u;
        }
    }
    if (c->cd && c->hunk % 2448) goto fail;
    /* the block map */
    if (!rd_at(c->f, mapoff, mh, 16)) goto fail;
    mapbytes = be32(mh); lb = mh[12]; sb = mh[13];
    if (!mapbytes || mapbytes > 0x10000000 || !(cmap = (uint8_t *)malloc(mapbytes)) || !rd_at(c->f, mapoff + 16, cmap, mapbytes)) goto fail;
    if (!(c->map = (uint8_t *)calloc(c->nhunks, 12))) goto fail;
    b.p = cmap; b.n = mapbytes; b.bit = 0; b.bad = 0;
    if (!huff_build(&b, lut)) goto fail;
    {   int last = 0; uint32_t rep = 0;
        for (i = 0; i < c->nhunks; i++) {
            int v;
            if (rep) { c->map[i * 12] = (uint8_t)last; rep--; continue; }
            v = huff_get(&b, lut);
            if (v == 7) { c->map[i * 12] = (uint8_t)last; rep = 2 + (uint32_t)huff_get(&b, lut); }
            else if (v == 8) { c->map[i * 12] = (uint8_t)last; rep = 2 + 16 + ((uint32_t)huff_get(&b, lut) << 4); rep += (uint32_t)huff_get(&b, lut); }
            else { c->map[i * 12] = (uint8_t)v; last = v; }
        }
    }
    {   uint64_t cur = be48(mh + 4), self = 0;
        for (i = 0; i < c->nhunks; i++) {
            uint8_t *e = c->map + i * 12; uint32_t len = 0, crc = 0; uint64_t off = 0;
            switch (e[0]) {
            case 0: case 1: case 2: case 3: len = br_read(&b, lb); off = cur; cur += len; crc = br_read(&b, 16); break;
            case 4: len = c->hunk; off = cur; cur += len; crc = br_read(&b, 16); break;
            case 5: self = off = br_read(&b, sb); break;
            case 9: e[0] = 5; off = self; break;
            case 10: e[0] = 5; off = ++self; break;
            default: goto fail;                            /* parent (delta) CHDs */
            }
            e[1] = (uint8_t)(len >> 16); e[2] = (uint8_t)(len >> 8); e[3] = (uint8_t)len;
            e[4] = (uint8_t)(off >> 40); e[5] = (uint8_t)(off >> 32); e[6] = (uint8_t)(off >> 24); e[7] = (uint8_t)(off >> 16); e[8] = (uint8_t)(off >> 8); e[9] = (uint8_t)off;
            e[10] = (uint8_t)(crc >> 8); e[11] = (uint8_t)crc;
        }
        if (b.bad) goto fail;
    }
    free(cmap);
    c->buf = (uint8_t *)malloc(c->hunk); c->tmp = (uint8_t *)malloc(c->hunk);
    if (!c->buf || !c->tmp) { chd_close(c); return NULL; }
    c->cached = 0xFFFFFFFFu;
    return c;
fail:
    free(cmap); chd_close(c);
    return NULL;
}

/* one block into out (hunk bytes); 1 = ok and CRC right */
static int read_hunk(chd *c, uint32_t i, uint8_t *out, int depth)
{
    const uint8_t *e; uint32_t len, codec; uint64_t off; uint8_t *src; int ok = 0, no_crc = 0;
    if (i >= c->nhunks || depth > 4) return 0;
    e = c->map + (size_t)i * 12; len = (uint32_t)e[1] << 16 | (uint32_t)e[2] << 8 | e[3]; off = be48(e + 4);
    if (e[0] == 5) return read_hunk(c, (uint32_t)off, out, depth + 1);
    if (!(src = (uint8_t *)malloc(len ? len : 1)) || !rd_at(c->f, off, src, len)) { free(src); return 0; }
    if (e[0] == 4) { if (len == c->hunk) { memcpy(out, src, len); ok = 1; } }
    else if ((codec = c->codec[e[0]]) == CODEC('c','d','l','z') || codec == CODEC('c','d','z','l') || codec == CODEC('c','d','f','l')) {
        uint32_t frames = c->hunk / 2448, k, data = frames * 2352, base; const uint8_t *sub; size_t subn = 0, used = 0, got = 0;
        uint8_t *subd = NULL;
        if (codec == CODEC('c','d','f','l')) {             /* FLAC: no header; subcode right after the frames */
            ok = flac_cd(src, len, c->tmp, data, &used);
            sub = src + used; subn = len > used ? len - used : 0;
        } else {
            int cb = c->hunk < 65536 ? 2 : 3, eb = (int)(frames + 7) / 8, hb = eb + cb;
            base = (uint32_t)src[eb] << 8 | src[eb + 1]; if (cb == 3) base = base << 8 | src[eb + 2];
            if ((uint32_t)hb + base > len) { free(src); return 0; }
            if (codec == CODEC('c','d','l','z')) ok = lzma_raw(src + hb, base, c->tmp, data, 3, 0, 2);   /* reduced dictionary: irrelevant here */
            else { uint8_t *d = inflate_raw(src + hb, base, &got); ok = d && got == data; if (ok) memcpy(c->tmp, d, data); free(d); }
            for (k = 0; k < frames; k++) if (src[k / 8] & (1u << (k % 8))) no_crc = 1;   /* raw sectors stored without sync/ECC:
                the user data is complete, but the block's CRC covers the regenerated sync/ECC bytes we don't rebuild */
            sub = src + hb + base; subn = len - hb - base;
        }
        if (ok) {
            subd = subn ? inflate_raw(sub, subn, &got) : NULL;
            for (k = 0; k < frames; k++) {
                memcpy(out + k * 2448, c->tmp + k * 2352, 2352);
                if (subd && got >= (size_t)frames * 96) memcpy(out + k * 2448 + 2352, subd + k * 96, 96); else memset(out + k * 2448 + 2352, 0, 96);
            }
            free(subd);
        }
    } else if (codec == CODEC('l','z','m','a')) ok = lzma_raw(src, len, out, c->hunk, 3, 0, 2);
    else if (codec == CODEC('z','l','i','b')) { size_t got = 0; uint8_t *d = inflate_raw(src, len, &got); ok = d && got == c->hunk; if (ok) memcpy(out, d, got); free(d); }
    free(src);
    return ok && (no_crc || crc16(out, c->hunk) == ((uint32_t)e[10] << 8 | e[11]));
}

/* the disc's user data (2048-byte sectors, the way an .iso holds them); 1 = ok */
int chd_read(chd *c, uint64_t off, void *buf, size_t n)
{
    uint8_t *o = (uint8_t *)buf;
    uint32_t per = c->cd ? c->hunk / 2448 : c->hunk / 2048;  /* sectors per block */
    while (n) {
        uint64_t sec = off / 2048, fr = sec; uint32_t in = (uint32_t)(off % 2048), h, k; int t;
        if (c->gd) for (t = 0; t < c->ntr; t++)
            if (sec >= c->tr[t].lba && sec < (uint64_t)c->tr[t].lba + c->tr[t].count) { fr = c->tr[t].frame + (sec - c->tr[t].lba); break; }
        h = (uint32_t)(fr / per); k = (uint32_t)(fr % per);
        size_t take = 2048 - in < n ? 2048 - in : n;
        if (h != c->cached) { if (!read_hunk(c, h, c->buf, 0)) { c->cached = 0xFFFFFFFFu; return 0; } c->cached = h; }
        memcpy(o, c->buf + (c->cd ? (size_t)k * 2448 + (size_t)c->sector_skip : (size_t)k * 2048) + in, take);
        o += take; off += take; n -= take;
    }
    return 1;
}

int chd_check_all(chd *c, int (*progress)(uint32_t done, uint32_t total))   /* test: every block's CRC; returns bad count */
{
    uint32_t i; int bad = 0;
    c->cached = 0xFFFFFFFFu;
    for (i = 0; i < c->nhunks; i++) { if (!read_hunk(c, i, c->buf, 0)) bad++; if (progress && !(i & 4095) && !progress(i, c->nhunks)) break; }
    return bad;
}
