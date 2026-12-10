/* g2walls.cpp -- Gauntlet II's own wall pictures, from the player's arcade ROM (for GAUNTLET III rooms whose
   plan asks for a Gauntlet II wall style Gauntlet IV does not have).

   Gauntlet II draws a maze's walls into its 64 x 64 playfield during the maze set-up 0x44AC2 (the wall style
   is stored at $904B5E at 0x44B8C). Running that set-up on every maze with the style forced (hook at 0x44B92)
   and reading the playfield ($900000, column order, 2 x 2 tiles per cell) gives, per wall cell, the four tile
   words Gauntlet II picks for that cell's neighbours. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "g4launch.h"
#include "g2run.h"

static int force_style; static long cnt[16][32];
static int force_floor = -1;
static void style_hook(void) { uint8_t *M = g2_mem_w(); M[0x904B5E] = 0; M[0x904B5F] = (uint8_t)force_style; M[0x90491C] &= (uint8_t)~0x0C;   /* + no mirroring */
    if (force_floor >= 0) { M[0x904B5C] = 0; M[0x904B5D] = (uint8_t)force_floor; } }

static int is_wall(int c) { return getenv("G2WALLSET") ? strchr(getenv("G2WALLSET"), "0123456789ABCDEF"[c & 15]) && c < 16 : c == 2; }  /* Gauntlet II wall-like codes (to be checked) */

static void floor_stats(const g2_maze *mz, int n)      /* test aid G2FLOORSTAT=1: floor tiles by neighbours (style 0) */
{
    static long cnt[256][8]; static unsigned key[256][8][4]; int m, x, y, k, nk[256];
    memset(cnt, 0, sizeof cnt); memset(nk, 0, sizeof nk);
    force_floor = 0;
    for (m = 0; m < n; m++) {
        uint8_t *M; uint32_t a[1];
        g2_reset(mz[m].bank); g2_unhook_all(); g2_hook(0x44B92, style_hook); a[0] = mz[m].window;
        if (!g2_call(0x44AC2, a, 1, 50000000L)) continue;
        M = g2_mem_w();
        for (y = 1; y < 31; y++) for (x = 1; x < 31; x++) {
            int c = mz[m].map[y * 32 + x], mask = 0, dx, dy, j = 0, b = -1; unsigned t[4], nt[4];
            if (c != 0) continue;                         /* plain floor */
            for (dy = -1; dy <= 1; dy++) for (dx = -1; dx <= 1; dx++) { if (!dx && !dy) continue; if (is_wall(mz[m].map[(y + dy) * 32 + x + dx])) mask |= 1 << j; j++; }
            for (k = 0; k < 4; k++) { int col = 2 * x + (k & 1), row = 2 * y + (k >> 1); t[k] = (unsigned)(M[0x900000 + 2 * (col * 64 + row)] << 8 | M[0x900001 + 2 * (col * 64 + row)]) & 0xFFFF; }
            for (k = 0; k < 4; k++) if ((t[k] & 0xFFF) >= 0x11 && (t[k] & 0xFFF) <= 0x20 && ((t[k] & 0xFFF) - 0x11) % 4 == (unsigned)k) b = (int)((t[k] & 0xFFF) - 0x11) / 4;
            for (k = 0; k < 4; k++) nt[k] = getenv("G2FLOORRAW") ? (t[k] & 0xFFF) : ((t[k] & 0xFFF) >= 0x11 && (t[k] & 0xFFF) <= 0x20) ? 0xB0 + ((t[k] & 0xFFF) - 0x11) % 4 : (t[k] & 0xFFF);   /* B0-B3 = block tile k */
            if (getenv("G2FLOORRAW")) { static FILE *fo; if (!fo) fo = fopen(getenv("G2FLOORRAW"), "w");
                if (fo) { int nb = 0, d2x, d2y; for (d2y = -1; d2y <= 1; d2y++) for (d2x = -1; d2x <= 1; d2x++) fprintf(fo, "%02X", mz[m].map[(y + d2y) * 32 + x + d2x]); (void)nb;
                          fprintf(fo, " %03X %03X %03X %03X\n", nt[0], nt[1], nt[2], nt[3]); } }
            for (j = 0; j < nk[mask]; j++) if (!memcmp(key[mask][j], nt, sizeof nt)) break;
            if (j == nk[mask] && nk[mask] < 8) { memcpy(key[mask][j], nt, sizeof nt); nk[mask]++; }
            if (j < 8) cnt[mask][j]++;
            (void)b;
        }
    }
    for (k = 0; k < 256; k++) if (nk[k]) {
        int j; fprintf(stderr, "mask %02X (NW N NE W E SW S SE bits 0-7):", k);
        for (j = 0; j < nk[k]; j++) fprintf(stderr, "  %03X %03X %03X %03X x%ld", key[k][j][0], key[k][j][1], key[k][j][2], key[k][j][3], cnt[k][j]);
        fprintf(stderr, "\n");
    }
    force_floor = -1;
}
int data_g2_walls_probe(const launch_roms *r)
{
    g2_maze *mz = NULL; int n = data_g2_mazes(r, &mz), m, s;
    if (n <= 0 || !g2_load(r)) { fprintf(stderr, "walls: no Gauntlet II\n"); return 0; }
    if (getenv("G2FLOORSTAT")) { floor_stats(mz, n); free(mz); return 1; }
    for (s = 0; s < 16; s++) {
        static uint32_t seen[512][4]; static int have[512], conflict[512];
        int masks = 0, conf = 0, cells = 0, mask;
        memset(have, 0, sizeof have); memset(conflict, 0, sizeof conflict);
        force_style = s;
        for (m = 0; m < n; m++) {
            uint8_t *M; uint32_t a[1]; int x, y;
            g2_reset(mz[m].bank); g2_unhook_all(); g2_hook(0x44B92, style_hook);
            a[0] = mz[m].window;
            if (!g2_call(0x44AC2, a, 1, 50000000L)) continue;
            M = g2_mem_w();
            for (y = 1; y < 31; y++) for (x = 1; x < 31; x++) {
                int c = mz[m].map[y * 32 + x], k, dx, dy; uint32_t t[4];
                if (c != 2) continue;
                mask = 0; k = 0;
                for (dy = -1; dy <= 1; dy++) for (dx = -1; dx <= 1; dx++) {
                    if (!dx && !dy) continue;
                    if (is_wall(mz[m].map[(y + dy) * 32 + (x + dx)])) mask |= 1 << k;
                    k++;
                }
                for (k = 0; k < 4; k++) {
                    int col = 2 * x + (k & 1), row = 2 * y + (k >> 1);
                    t[k] = (uint32_t)(M[0x900000 + 2 * (col * 64 + row)] << 8 | M[0x900001 + 2 * (col * 64 + row)]);
                }
                cells++;
                if (s == 6 && getenv("G2WALL6C")) {            /* test aid: counts per (straight neighbours, block) */
                                        int o = (is_wall(mz[m].map[(y - 1) * 32 + x]) ? 1 : 0) | (is_wall(mz[m].map[y * 32 + x + 1]) ? 2 : 0) |
                        (is_wall(mz[m].map[(y + 1) * 32 + x]) ? 4 : 0) | (is_wall(mz[m].map[y * 32 + x - 1]) ? 8 : 0), b = (int)((t[0] & 0xFFF) - 0x73B) / 4;
                    if (b >= 0 && b < 32) cnt[o][b]++;
                }
                if (s == 6 && getenv("G2WALL6")) {             /* test aid: style 6 block by the 4 straight neighbours */
                    static int tab[16][64], nt[16]; int o = (is_wall(mz[m].map[(y - 1) * 32 + x]) ? 1 : 0) | (is_wall(mz[m].map[y * 32 + x + 1]) ? 2 : 0) |
                        (is_wall(mz[m].map[(y + 1) * 32 + x]) ? 4 : 0) | (is_wall(mz[m].map[y * 32 + x - 1]) ? 8 : 0), b = (int)((t[0] & 0xFFF) - 0x73F), j;
                    for (j = 0; j < nt[o]; j++) if (tab[o][j] == b) break;
                    if (j == nt[o] && nt[o] < 64) { tab[o][nt[o]++] = b; fprintf(stderr, "orth %X -> tile %03X (block %d.%d) at maze %d (%d,%d)\n", o, (unsigned)(t[0] & 0xFFF), b / 4, b % 4, m + 1, x, y); }
                }
                if (!have[mask]) { have[mask] = 1; memcpy(seen[mask], t, sizeof t); masks++; }
                else if (memcmp(seen[mask], t, sizeof t)) { if (!conflict[mask]) conf++; conflict[mask] = 1; }
            }
        }
        if (getenv("G2FLOORDUMP") && s == 0) {             /* test aid: maze 1's floor tiles (top-left 2x2 words) per floor style */
            int fs; uint32_t a[1]; int x, y;
            for (fs = 0; fs < 9; fs++) {
                uint8_t *M; force_floor = fs;
                g2_reset(mz[0].bank); g2_unhook_all(); g2_hook(0x44B92, style_hook); a[0] = mz[0].window; g2_call(0x44AC2, a, 1, 50000000L);
                M = g2_mem_w(); fprintf(stderr, "floor style %d (tile bank %d):\n", fs, M[0x905F6F] & 3);
                for (y = 0; y < 6; y++) { for (x = 0; x < 10; x++) {
                    int k; fprintf(stderr, "%c", mz[0].map[y * 32 + x] == 2 ? '#' : ' ');
                    for (k = 0; k < 4; k++) { int col = 2 * x + (k & 1), row = 2 * y + (k >> 1); unsigned w = (unsigned)(M[0x900000 + 2 * (col * 64 + row)] << 8 | M[0x900001 + 2 * (col * 64 + row)]); fprintf(stderr, "%04X%s", w, k == 3 ? " " : "."); }
                } fprintf(stderr, "\n"); }
            }
            force_floor = -1;
        }
        if (getenv("G2WALLDUMP") && atoi(getenv("G2WALLDUMP")) == s) {   /* test aid: maze 1's wall tiles by position */
            uint8_t *M; uint32_t a[1]; int x, y;
            g2_reset(mz[0].bank); g2_unhook_all(); g2_hook(0x44B92, style_hook); a[0] = mz[0].window; g2_call(0x44AC2, a, 1, 50000000L);
            M = g2_mem_w();
            for (y = 0; y < 12; y++) { for (x = 0; x < 16; x++) {
                int col = 2 * x, row = 2 * y; unsigned w = (unsigned)(M[0x900000 + 2 * (col * 64 + row)] << 8 | M[0x900001 + 2 * (col * 64 + row)]);
                fprintf(stderr, "%c%03X ", mz[0].map[y * 32 + x] == 2 ? '#' : ' ', w & 0xFFF); } fprintf(stderr, "\n"); }
        }
        if (s == 6 && getenv("G2WALL6C")) { int o2, b2; for (o2 = 0; o2 < 16; o2++) { fprintf(stderr, "orth %X:", o2); for (b2 = 0; b2 < 32; b2++) if (cnt[o2][b2]) fprintf(stderr, " %03X x%ld", 0x73B + 4 * b2, cnt[o2][b2]); fprintf(stderr, "\n"); } }
        if (getenv("G2WALLTAB") && s < 6) for (mask = 0; mask < 256; mask++) if (have[mask])   /* test aid: the whole table */
            fprintf(stderr, "tab %d %02X %04X %04X %04X %04X\n", s, mask, seen[mask][0], seen[mask][1], seen[mask][2], seen[mask][3]);
        fprintf(stderr, "style %2d: %d wall cells, %d neighbour patterns, %d inconsistent;", s, cells, masks, conf);
        for (mask = 0; mask < 256 && mask < 0x100; mask++) if (have[mask] && (mask == 0 || mask == 0xFF || mask == 0x5A))
            fprintf(stderr, " [%02X] %04X %04X %04X %04X", mask, seen[mask][0], seen[mask][1], seen[mask][2], seen[mask][3]);
        fprintf(stderr, "\n");
    }
    free(mz);
    return 1;
}

/* The wall pictures for Gauntlet II's wall styles 0-5 (user 2026-12-04: Gauntlet II's own walls instead of Gauntlet IV's
   nearest style). Each wall cell is 2 x 2 tiles chosen by its 8 neighbours (NW N NE W E SW S SE = bits 0-7) -- where every
   wall kind but the moveable wall counts (Gauntlet II codes 2, 4-9): with that, all 18,355 wall cells of the 117 mazes
   agree, 247 of the 256 patterns occur. tab[style][mask][quarter] = the playfield word (0 = the pattern never occurs;
   the caller fills those in). Returns 1 when every style ran. */
int g2_wall_tables(const g2_maze *mz, int n, uint16_t tab[6][256][4])
{
    int s, m;
    memset(tab, 0, sizeof(uint16_t) * 6 * 256 * 4);
    for (s = 0; s < 6; s++) {
        force_style = s;
        for (m = 0; m < n; m++) {
            uint8_t *M; uint32_t a[1]; int x, y;
            g2_reset(mz[m].bank); g2_unhook_all(); g2_hook(0x44B92, style_hook);
            a[0] = mz[m].window;
            if (!g2_call(0x44AC2, a, 1, 50000000L)) return 0;
            M = g2_mem_w();
            for (y = 1; y < 31; y++) for (x = 1; x < 31; x++) {
                int k, dx, dy, mask = 0, c;
                if (mz[m].map[y * 32 + x] != 2) continue;
                k = 0;
                for (dy = -1; dy <= 1; dy++) for (dx = -1; dx <= 1; dx++) {
                    if (!dx && !dy) continue;
                    c = mz[m].map[(y + dy) * 32 + (x + dx)];
                    if (c == 2 || (c >= 4 && c <= 9)) mask |= 1 << k;
                    k++;
                }
                for (k = 0; k < 4; k++) {
                    int col = 2 * x + (k & 1), row = 2 * y + (k >> 1);
                    tab[s][mask][k] = (uint16_t)(M[0x900000 + 2 * (col * 64 + row)] << 8 | M[0x900001 + 2 * (col * 64 + row)]);
                }
            }
        }
    }
    force_style = 0;
    g2_unhook_all();
    return 1;
}
