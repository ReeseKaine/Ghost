/* g4upscale.cpp -- the "Upscaled" graphics pack, made from the player's own Gauntlet 4 ROM (no other file needed;
   user 2026-11-30: a generic HD look for everyone, until the XBLA version is found).

   Every tile in the ROM's graphics is enlarged 4x with xBR (was Scale2x twice until 2026-12-16) -- a pixel-art enlarger
   that smooths staircase edges into straight slopes by copying neighbouring pixels, never mixing colours. It works on colour NUMBERS, so the pictures form a
   "palette" pack (g4pack.cpp, pack.txt "colours = palette"): the game's own palette colours them as it draws, and level
   colours, player colours and fades keep working.
   All of them go into ONE file, pictures.bin (format in g4pack.cpp pack_open), as tile pictures (a palette pack's tile
   picture serves sprites too):
     keyed by the tile's SHAPE (colours renumbered 0, 1, 2.. in order of first appearance) -- one per shape; the game
     finds a mirrored tile's picture by trying the mirrored shapes (g4host.cpp tile_key);
     keyed by the CARTRIDGE tile (CRC32 of its 32 bytes + byte 0x5A) for the floors, walls and font, which Gauntlet 4
     recolours as it copies them (g4host.cpp ftile_hook/ptile_hook).
   The upscaled picture depends only on the shape, so tiles that share a shape share a picture (that is correct).
   make_hd_pack.py --upscale makes the same pictures, plus the XBLA's HD ones where those exist. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#endif
#include "stb/stb_image_write.h"
#include "g4pack.h"

static void scale2x(const uint8_t *in, int w, uint8_t *out)   /* Scale2x (EPX): w x w -> 2w x 2w, edges repeat */
{
    int x, y;
    for (y = 0; y < w; y++) for (x = 0; x < w; x++) {
        #define G(xx, yy) in[((yy) < 0 ? 0 : (yy) >= w ? w - 1 : (yy)) * w + ((xx) < 0 ? 0 : (xx) >= w ? w - 1 : (xx))]
        uint8_t P = G(x, y), A = G(x, y - 1), B = G(x + 1, y), C = G(x - 1, y), D = G(x, y + 1);
        uint8_t *o = out + 2 * y * 2 * w + 2 * x;
        o[0] = (C == A && C != D && A != B) ? A : P;
        o[1] = (A == B && A != C && B != D) ? B : P;
        o[2 * w] = (D == C && D != B && C != A) ? C : P;
        o[2 * w + 1] = (B == D && B != A && D != C) ? D : P;
        #undef G
    }
}
static void tile_px(const uint8_t *b, uint8_t *px) { int i; for (i = 0; i < 32; i++) { px[2 * i] = b[i] >> 4; px[2 * i + 1] = b[i] & 15; } }
static int plaus(const uint8_t *p)                      /* looks like a tile (the colours run in rows and columns) */
{
    int i, eq = 0, eqv = 0, d = 0; uint8_t seen[16] = {0};
    for (i = 0; i < 64; i++) if (!seen[p[i]]) { seen[p[i]] = 1; d++; }
    if (d <= 1) return -1;
    for (i = 0; i < 64; i++) { if (i % 8 != 7 && p[i] == p[i + 1]) eq++; if (i < 56 && p[i] == p[i + 8]) eqv++; }
    return eq * 100 > 45 * 56 && eqv * 100 > 35 * 56;
}
/* keys already written: open addressing */
static uint32_t *seen; static uint32_t seen_n;
static int seen_add(uint32_t k)                         /* 1 = new */
{
    uint32_t h = (k * 2654435761u) >> 15, m = seen_n - 1;
    if (!k) k = 1;
    for (;; h = (h + 1) & m) { if (seen[h & m] == k) return 0; if (!seen[h & m]) { seen[h & m] = k; return 1; } }
}
extern "C" unsigned char *stbi_zlib_compress(unsigned char *data, int data_len, int *out_len, int quality);   /* (stb_image_write) */
typedef struct { uint32_t key; unsigned char *z; int zn; } pic_t;
static pic_t *pics; static int n_pics, cap_pics;
static int add_pic(uint32_t key, const uint8_t *lab32)   /* 32x32 colour numbers (shade as is) -> compressed */
{
    uint8_t px[1024]; int i;
    for (i = 0; i < 1024; i++) px[i] = (uint8_t)(0x20 | (lab32[i] & 15));
    if (n_pics == cap_pics) { cap_pics = cap_pics ? cap_pics * 2 : 4096; pics = (pic_t *)realloc(pics, sizeof *pics * (size_t)cap_pics); if (!pics) return 0; }
    pics[n_pics].key = key;
    if (!(pics[n_pics].z = stbi_zlib_compress(px, 1024, &pics[n_pics].zn, 8))) return 0;
    n_pics++;
    return 1;
}
static void put32(FILE *f, uint32_t v) { fputc((int)(v & 255), f); fputc((int)(v >> 8 & 255), f); fputc((int)(v >> 16 & 255), f); fputc((int)(v >> 24), f); }
/* xBR (Hyllian's level-2 rules, no colour mixing; the same corner rules as the Gauntlet II walls, g4mods.cpp wall_xbr):
   each pixel's four corners look at a 5x5 window and decide whether an edge cuts the corner -- at 45 degrees, shallow or
   steep -- and the cut part takes the neighbour's colour. Unlike Scale2x it follows long slopes, so diagonals come out as
   straight lines, not 2x2 steps. Colour numbers here have no colours of their own (a shape's numbers are just "first,
   second.."), so two numbers are either the same (distance 0) or different (1). 8x8 -> 32x32 in one go. */
static inline uint8_t xbr_at(const uint8_t *in, int w, int x, int y, int r, int dx, int dy)
{
    int ex, ey;
    switch (r) { case 0: ex = dx; ey = dy; break; case 1: ex = -dy; ey = dx; break; case 2: ex = -dx; ey = -dy; break; default: ex = dy; ey = -dx; break; }
    x += ex; y += ey; x = x < 0 ? 0 : x >= w ? w - 1 : x; y = y < 0 ? 0 : y >= w ? w - 1 : y;
    return in[y * w + x];
}
static void xbr(const uint8_t *in, int w, int n, uint8_t *out)   /* w x w -> wn x wn, edges repeat */
{
    int x, y, r, i, j;
    #define XD(a, b) ((a) != (b))
    for (y = 0; y < w; y++) for (x = 0; x < w; x++) {
        int kind[4];                                     /* per corner: 0 none, bit0 45 deg, bit1 shallow, bit2 steep */
        uint8_t col[4], E = in[y * w + x];
        for (r = 0; r < 4; r++) {
            /* the window turned so that this corner is the bottom-right one */
            #define P(dx, dy) xbr_at(in, w, x, y, r, dx, dy)
            uint8_t B = P(0,-1), C = P(1,-1), D = P(-1,0), F = P(1,0), G = P(-1,1), H = P(0,1), I = P(1,1);
            uint8_t F4 = P(2,0), I4 = P(2,1), H5 = P(0,2), I5 = P(1,2);
            #undef P
            kind[r] = 0;
            if (E == F || E == H) continue;
            int e = XD(E,C) + XD(E,G) + XD(I,H5) + XD(I,F4) + 4 * XD(H,F);
            int ii = XD(H,D) + XD(H,I5) + XD(F,I4) + XD(F,B) + 4 * XD(E,I);
            if (!(e < ii && ((F != B && H != D) || (E == I && F != I4 && H != I5) || E == G || E == C))) continue;
            col[r] = F == H ? F : (XD(E,F) <= XD(E,H) ? F : H);
            kind[r] = 1;
            if (2 * XD(F,G) <= XD(H,C) && E != G && D != G) kind[r] |= 2;
            if (XD(F,G) >= 2 * XD(H,C) && E != C && B != C) kind[r] |= 4;
        }
        for (j = 0; j < n; j++) for (i = 0; i < n; i++) {
            double cu = (i + .5) / n - .5, cv = (j + .5) / n - .5; uint8_t v = E;
            for (r = 0; r < 4; r++) {
                double a, b;
                if (!kind[r]) continue;
                switch (r) { case 0: a = cu; b = cv; break;     /* inverse of the turn */
                             case 1: a = cv; b = -cu; break;
                             case 2: a = -cu; b = -cv; break;
                             default: a = -cv; b = cu; break; }
                a += .5; b += .5;
                if (a + b > 1.49 || ((kind[r] & 2) && a / 2 + b > 1.01) || ((kind[r] & 4) && a + b / 2 > 1.01)) { v = col[r]; break; }
            }
            out[(y * n + j) * (w * n) + x * n + i] = v;
        }
    }
    #undef XD
}
static void up4(const uint8_t *px64, uint8_t *out1024)   /* 8x8 -> 32x32: xBR (G4UPSCALE2X=1: the old Scale2x twice, to compare) */
{
    if (getenv("G4UPSCALE2X")) { uint8_t mid[256]; scale2x(px64, 8, mid); scale2x(mid, 16, out1024); }
    else xbr(px64, 8, 4, out1024);
}
static void progress_line(const char *file, int done, int total)
{
    FILE *f;
    if (!file || !file[0] || !(f = fopen(file, "w"))) return;
    fprintf(f, "pack %d %d\n", done, total); fclose(f);
}

int pack_build_upscaled(const uint8_t *rom, size_t n, const char *dir, const char *progress)
{
    char path[1400]; FILE *f; size_t base; int written = 0, ph, k, chunks = (int)(n / 0x2000), c = 0;
    uint8_t px[64], q[64], sh[64], packed[32], big[1024];
    {   char parent[1400]; char *sl; snprintf(parent, sizeof parent, "%s", dir);   /* "packs" first, then the pack */
        sl = strrchr(parent, '/'); { char *b = strrchr(parent, '\\'); if (b > sl) sl = b; }
        if (sl) { *sl = 0;
#ifdef _WIN32
            _mkdir(parent);
#else
            mkdir(parent, 0755);
#endif
        }
    }
#ifdef _WIN32
    _mkdir(dir);
#else
    mkdir(dir, 0755);
#endif
    seen_n = 1u << 17; seen = (uint32_t *)calloc(seen_n, sizeof *seen);
    if (!seen) return 0;
    for (base = 0; base + 0x2000 <= n; base += 0x2000, c++) {   /* the ROM's graphics: 8 KB blocks that look like tiles */
        if (c % 8 == 0) progress_line(progress, c, chunks);
        for (ph = 0; ph <= 0x16; ph += 0x16) {           /* tile data starts at either offset */
            size_t o; int yes = 0, all = 0;
            for (o = base + (size_t)ph; o + 32 <= base + 0x2000 && o + 32 <= n; o += 32) { int r; tile_px(rom + o, px); r = plaus(px); if (r >= 0) { all++; yes += r; } }
            if (!all || yes * 10 < all * 4) continue;
            for (o = base + (size_t)ph; o + 32 <= base + 0x2000 + (size_t)ph && o + 32 <= n; o += 32) {
                int f2;
                tile_px(rom + o, px);
                for (f2 = 0; f2 < 1; f2++) {                 /* (mirrored shapes: found by the game, see above) */
                    int i, m[16], nl = 0; uint32_t key;
                    for (i = 0; i < 64; i++) q[i] = px[i];
                    for (i = 0; i < 16; i++) m[i] = -1;
                    for (i = 0; i < 64; i++) { if (m[q[i]] < 0) m[q[i]] = nl++; sh[i] = (uint8_t)m[q[i]]; }
                    if (nl < 2) break;                       /* one colour: nothing to enlarge */
                    for (i = 0; i < 32; i++) packed[i] = (uint8_t)(sh[2 * i] << 4 | sh[2 * i + 1]);
                    key = pack_key(packed, 0);
                    if (!seen_add(key)) continue;
                    up4(sh, big);
                    if (add_pic(key, big)) written++;
                }
            }
        }
    }
    /* floors, walls and font (copied through Gauntlet 4's recolouring tables): by cartridge tile, own colour numbers */
    for (k = 0; k < 512 + 672; k++) {
        size_t o = 0x46D56 + (size_t)k * 32; uint32_t key; int i, d = 0; uint8_t s16[16] = {0};
        if (o + 32 > n) break;
        tile_px(rom + o, px);
        for (i = 0; i < 64; i++) if (!s16[px[i]]) { s16[px[i]] = 1; d++; }
        if (d < 2) continue;
        key = pack_key(rom + o, 0x5A);
        if (!seen_add(key ^ 0x5A5A5A5Au)) continue;
        up4(px, big);
        if (add_pic(key, big)) written++;
    }
    free(seen); seen = NULL;
    snprintf(path, sizeof path, "%s/pictures.bin", dir);   /* "G4PB" 1 count, index (key, kind, offset, length), data */
    if (!(f = fopen(path, "wb"))) return 0;
    {   uint32_t off = 12 + 16 * (uint32_t)n_pics; int i;
        fwrite("G4PB", 1, 4, f); put32(f, 1); put32(f, (uint32_t)n_pics);
        for (i = 0; i < n_pics; i++) { put32(f, pics[i].key); put32(f, 0); put32(f, off); put32(f, (uint32_t)pics[i].zn); off += (uint32_t)pics[i].zn; }
        for (i = 0; i < n_pics; i++) { fwrite(pics[i].z, 1, (size_t)pics[i].zn, f); free(pics[i].z); }
        fclose(f); free(pics); pics = NULL; n_pics = cap_pics = 0;
    }
    snprintf(path, sizeof path, "%s/pack.txt", dir);
    if ((f = fopen(path, "w"))) { fprintf(f, "name = Upscaled (made from your Gauntlet 4 ROM)\nscale = 4\ncolours = palette\n%s", getenv("G4UPSCALE2X") ? "" : "enlarger = xbr\n"); fclose(f); }
    progress_line(progress, chunks, chunks);
    fprintf(stderr, "upscaled pack: %d pictures in %s\n", written, dir);
    return written > 0;
}
