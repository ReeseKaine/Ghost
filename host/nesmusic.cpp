/* nesmusic.cpp -- the NES Gauntlet's music from the player's own ROM, turned into Gauntlet 4 songs for the
   Battle Mode music shuffle (user 2026-11-29). The NES game's own sound driver (bank 8 at $8000, bank 9 at
   $A000; $8003 init, $8035 start sound A, $8062 once per frame) runs on the port's 6502 and its sound-chip
   writes are read back as notes, frame by frame (method B of the 2026-11-26 listening test, see CLAUDE.md
   "NES music on the Mega Drive chips"): square 1 / square 2 / triangle -> FM 1-3 with Gauntlet 4's own
   instruments 6, 9, 10 of "Adventures of Iron", the noise drum -> FM 4 with Sortie's hi-hat; each note's
   NES volume envelope -> Gauntlet 4 volume steps. The loop point is found from the notes (the part that
   repeats furthest back), and each channel jumps back to it, so the tunes loop like Gauntlet 4's own.

   nes_music.bin (all big-endian, offsets from the file start):
     "NESM" 1(version) count 0 0
     count x { u8 NES sound number, 3 x 0, u32 song header, u32 channel start[10], u32 intro frames, u32 loop frames }
     then the songs: a Gauntlet 4 song header (0x1F, 16 LE16 offsets from the header: channels 0-9 -> an idle
     stub, 10-11 the stub, 12-15 the 4 instruments, 25 bytes each, copied from the player's Gauntlet 4 ROM),
     then each channel's data; a channel's jump is relative to its own start (the player sets each channel's
     song base, $42(a1), to it -- g4mods.cpp nes_song_start). Nothing from either game is in this file. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#define CPU6502_NO_DECIMAL
#include "cpu6502.h"
#include "nesrooms.h"
#include "nesmusic.h"

static const int NM_SONGS[] = { 4, 5, 6, 7, 9, 10 };     /* the looping tunes (8 14 one-shots, 13 46 jingles, 11 29 bass only) */
#define NM_FRAMES 60000                                   /* 16.7 minutes: intro + two loops of the longest (5.2 min) */

static uint8_t nm_ram[0x800], nm_wram[0x2000], *nm_bank[4];
typedef struct { uint8_t r, v; } nm_w;
static nm_w *nm_log; static long nm_n, nm_cap; static uint32_t *nm_first;   /* writes, and each frame's first write */
static long nm_frame;

static uint8_t rd(uint16_t a)
{
    if (a < 0x2000) return nm_ram[a & 0x7FF];
    if (a >= 0x8000) return nm_bank[(a - 0x8000) >> 13][a & 0x1FFF];
    if (a >= 0x6000) return nm_wram[a - 0x6000];
    return 0;
}
static void wr(uint16_t a, uint8_t v)
{
    if (a < 0x2000) { nm_ram[a & 0x7FF] = v; return; }
    if (a >= 0x6000 && a < 0x8000) { nm_wram[a - 0x6000] = v; return; }
    if (a >= 0x4000 && a <= 0x4017) {
        if (nm_n == nm_cap) { nm_cap = nm_cap ? nm_cap * 2 : 65536; nm_log = (nm_w *)realloc(nm_log, (size_t)nm_cap * sizeof *nm_log); }
        nm_log[nm_n].r = (uint8_t)(a & 0xFF); nm_log[nm_n].v = v; nm_n++;
    }
}
static int nm_call(uint16_t addr, uint8_t a)
{
    long n = 0;
    S = 0xFD; push(0x5F); push(0xFE); A = a; PC = addr;
    while (PC != 0x5FFF) { if (++n > 2000000) return 0; step(); }
    return 1;
}

/* the channels' state per frame (as the NES APU: length counters, the triangle's linear counter) */
typedef struct { uint8_t on, vol, isnew; uint16_t t; } nm_ch;
static const uint8_t LENTAB[32] = {10,254,20,2,40,4,80,6,160,8,60,10,14,12,26,14,12,16,24,18,48,20,96,22,192,24,72,26,16,28,32,30};
static void nm_frames(nm_ch (*fr)[4], long nf)
{
    uint8_t reg[0x18]; int lenc[4] = {0, 0, 0, 0}, lin = 0, linreload = 0, c, q; long f, i;
    memset(reg, 0, sizeof reg);
    for (f = 0; f < nf; f++) {
        int isnew[4] = {0, 0, 0, 0};
        for (i = nm_first[f]; i < (long)nm_first[f + 1]; i++) {
            int r = nm_log[i].r, v = nm_log[i].v;
            if (r >= 0x18) continue;
            reg[r] = (uint8_t)v;
            if (r == 0x15) for (c = 0; c < 4; c++) if (!(v >> c & 1)) lenc[c] = 0;
            if (r == 3 || r == 7 || r == 0xB || r == 0xF) {
                c = (r - 3) / 4;
                if (reg[0x15] >> c & 1) lenc[c] = LENTAB[v >> 3];
                isnew[c] = 1;
                if (r == 0xB) linreload = 1;
            }
        }
        for (q = 0; q < 4; q++) {
            if (linreload) lin = reg[8] & 0x7F; else if (lin > 0) lin--;
            if (!(reg[8] & 0x80)) linreload = 0;
            if (q == 1 || q == 3) {
                static const int hreg[4] = {0, 4, 8, 0xC}, bit[4] = {0x20, 0x20, 0x80, 0x20};
                for (c = 0; c < 4; c++) if (lenc[c] > 0 && !(reg[hreg[c]] & bit[c])) lenc[c]--;
            }
        }
        for (c = 0; c < 2; c++) {
            int t = reg[2 + 4 * c] | (reg[3 + 4 * c] & 7) << 8, vol = (reg[4 * c] & 0x10) ? reg[4 * c] & 15 : 15;
            int on = lenc[c] > 0 && t >= 8 && vol > 0;
            fr[f][c].on = (uint8_t)on; fr[f][c].vol = (uint8_t)(on ? vol : 0); fr[f][c].isnew = (uint8_t)isnew[c]; fr[f][c].t = (uint16_t)t;
        }
        {   int t = reg[0xA] | (reg[0xB] & 7) << 8, on = lenc[2] > 0 && lin > 0 && t >= 2;
            fr[f][2].on = (uint8_t)on; fr[f][2].vol = (uint8_t)(on ? 15 : 0); fr[f][2].isnew = (uint8_t)isnew[2]; fr[f][2].t = (uint16_t)t; }
        {   int vol = (reg[0xC] & 0x10) ? reg[0xC] & 15 : 15, on = lenc[3] > 0 && vol > 0;
            fr[f][3].on = (uint8_t)on; fr[f][3].vol = (uint8_t)(on ? vol : 0); fr[f][3].isnew = (uint8_t)isnew[3]; fr[f][3].t = (uint16_t)(reg[0xE] & 15); }
    }
}

/* notes: a note starts on a frame that is on and (new or after silence), and ends at silence or the next start */
typedef struct { long start, len; int ch; uint16_t t; uint8_t vol; } nm_note;
static long nm_notes(nm_ch (*fr)[4], long nf, int c, nm_note *out, long max)
{
    long f, n = 0; int cur = 0;
    for (f = 0; f < nf; f++) {
        int st = fr[f][c].on && (fr[f][c].isnew || !cur);
        if (cur && (!fr[f][c].on || st)) cur = 0;
        if (st && n < max) { out[n].start = f; out[n].len = 0; out[n].ch = c; out[n].t = fr[f][c].t; out[n].vol = fr[f][c].vol; n++; cur = 1; }
        if (cur) out[n - 1].len++;
    }
    return n;
}
/* is there a note on channel list ch (n notes, by time) at frame f +-2 (the fractional tempo drifts) with this pitch and volume? */
static int nm_has(const nm_note *ch, long n, long f, uint16_t t, uint8_t vol)
{
    long lo = 0, hi = n, k;
    while (lo < hi) { long m = (lo + hi) / 2; if (ch[m].start < f - 2) lo = m + 1; else hi = m; }
    for (k = lo; k < n && ch[k].start <= f + 2; k++) if (ch[k].t == t && ch[k].vol == vol) return 1;
    return 0;
}
/* the loop. Candidates come from the busiest channel: periods P (in its notes) whose repetition (pitch, volume,
   gap to the previous note +-1 frame -- the NES tempo is fractional) covers at least one whole loop back from the
   end. Each gives a length L in frames; every channel but the drum must then repeat after L frames (+-2) from the loop start
   on (moved later past any note that does not). The candidate with the earliest loop start wins (then the
   shorter). Channels are compared separately: notes of two channels a frame apart can swap order between loops. */
static int nm_find_loop(nm_note *const ch[4], const long cn[4], long nframes, long *fs, long *fl)
{
    int lead = 0, c; long P, best_fs = -1, best_l = 0;
    for (c = 1; c < 3; c++) if (cn[c] > cn[lead]) lead = c;
    for (P = 4; P <= cn[lead] / 2; P++) {
        const nm_note *a = ch[lead]; long n = cn[lead], i = n - 1 - P, run = 0, s, L, start;
        while (i >= 1) {
            long ga = a[i].start - a[i - 1].start, gb = a[i + P].start - a[i + P - 1].start;
            if (a[i].t != a[i + P].t || a[i].vol != a[i + P].vol || labs(ga - gb) > 1) break;
            run++; i--;
        }
        if (run < P) continue;
        s = n - P - run; L = a[s + P].start - a[s].start; start = a[s].start;
        if (L < 120) continue;
        for (c = 0; c < 3; c++) {                         /* the other channels: periodic with L from start on? (not the drum:
                                                             sound 9's drum runs its own shorter cycle; it restarts at the loop) */
            long k;
            for (k = 0; k < cn[c]; k++) {
                const nm_note *x = &ch[c][k];
                if (x->start < start || x->start + L + 2 >= nframes) continue;
                if (!nm_has(ch[c], cn[c], x->start + L, x->t, x->vol)) start = x->start + 1;
            }
        }
        if (start + 2 * L >= nframes) continue;           /* not a whole loop seen twice after it */
        if (getenv("G4NESLOOPLOG")) fprintf(stderr, "  lead c%d P %ld: loop %ld frames from %ld\n", lead, P, L, start);
        if (best_fs < 0 || start < best_fs) { best_fs = start; best_l = L; }
    }
    if (best_fs < 0) return 0;
    *fs = best_fs; *fl = best_l;
    return 1;
}

/* ------------------------------------------------------------------ Gauntlet 4 song data */
static const uint8_t *g4r;                                /* the player's Gauntlet 4 ROM */
static uint32_t g4_song(int t) { return 0xB0000u + (uint32_t)(g4r[0xB0001 + 2 * t] | g4r[0xB0002 + 2 * t] << 8); }
static const uint8_t *g4_instr(int song, int n) { uint32_t s = g4_song(song), o = (uint32_t)(g4r[s + 1 + 2 * (12 + n)] | g4r[s + 2 + 2 * (12 + n)] << 8); return g4r + s + o; }
static const int CARRIERS[8][4] = {{7,-1},{7,-1},{7,-1},{7,-1},{6,7,-1},{5,6,7,-1},{5,6,7,-1},{4,5,6,7}};
static double carrier_mul(const uint8_t *ins)
{
    double m = 99; int k;
    for (k = 0; k < 4 && CARRIERS[ins[24] & 7][k] >= 0; k++) { int mul = ins[CARRIERS[ins[24] & 7][k] - 4] & 15; double v = mul ? mul : 0.5; if (v < m) m = v; }
    return m;
}
typedef struct { uint8_t *b; long n, cap; } buf;
static void put(buf *o, int v) { if (o->n == o->cap) { o->cap = o->cap ? o->cap * 2 : 4096; o->b = (uint8_t *)realloc(o->b, (size_t)o->cap); } o->b[o->n++] = (uint8_t)v; }
static void dur(buf *o, long d, int idx, int tie)          /* a note (idx 1-12) or rest (0) of d frames */
{
    int first = 1;
    while (d > 0) { long k = d > 255 ? 255 : d; put(o, 0xA0 | ((tie || (!first && idx)) ? 0x10 : 0) | idx); put(o, (int)k); d -= k; first = 0; }
}
static const int BASE_TL[4] = {12, 15, 10, 12};           /* TL added at the channel's loudest NES volume */
static int g4_vol(int c, int v, int vmax)
{
    double want = BASE_TL[c] + 20 * log10((double)vmax / (v > 1 ? v : 1)) / 0.75, bd = 1e9; int i, k = 1;
    for (i = 1; i < 18; i++) { double d = fabs(g4r[0xFE7E8 + i] - want); if (d < bd) { bd = d; k = i; } }
    return k + 2;
}
/* one channel: intro [0, fs), the loop [fs, fs + fl) then a jump back to it. vstep: the smallest volume change
   kept inside a note (1 = all; raised when a channel would not fit its 64K jump range) */
static void nm_channel(buf *o, nm_ch (*fr)[4], int c, const uint8_t *ins, long fs, long fl, int vstep)
{
    long end = fs + fl, t = 0, f, label = -1; int oc = -1, vol = -1, vmax = 1, shift = (int)lround(12 * log2(carrier_mul(ins)));
    static const uint8_t setup[] = {0x1A, 0x15, 0x00, 0x16, 0x00, 0x17, 0x00, 0x01, 0, 0x0C, 0x00};
    for (f = 0; f < end; f++) if (fr[f][c].on && fr[f][c].vol > vmax) vmax = fr[f][c].vol;
    for (f = 0; f < (long)sizeof setup; f++) put(o, f == 8 ? c : setup[f]);
    f = 0;
    while (f < end) {
        long st, ln; int semi, k, idx, gv, cur;
        if (f == fs && label < 0) { label = o->n; oc = vol = -1; }   /* the loop starts here (re-say octave and volume) */
        if (!(fr[f][c].on && (fr[f][c].isnew || f == 0 || !fr[f - 1][c].on || f == fs))) {   /* silence or a held note's tail */
            long r = f + 1;
            while (r < end && r != fs && !(fr[r][c].on && (fr[r][c].isnew || !fr[r - 1][c].on))) r++;
            dur(o, r - f, 0, 0); t = r; f = r; continue;
        }
        st = f; ln = 1;
        while (st + ln < end && st + ln != fs && fr[st + ln][c].on && !fr[st + ln][c].isnew) ln++;
        if (c < 3) {
            double hz = c < 2 ? 1789773.0 / (16.0 * (fr[st][c].t + 1)) : 1789773.0 / (32.0 * (fr[st][c].t + 1));
            semi = (int)lround(69 + 12 * log2(hz / 440)) - 12 - shift;
        } else semi = 36;                                    /* the drum: C3, as Gauntlet 4 plays its hi-hat */
        if (semi < 0) semi = 0;
        k = semi / 12 + 1; idx = semi % 12 + 1;
        if (k != oc) { put(o, 0x07); put(o, k); oc = k; }
        cur = st;
        while (cur < st + ln) {                              /* the NES envelope as runs of one Gauntlet 4 volume */
            long rl = 1;
            gv = g4_vol(c, fr[cur][c].vol, vmax);
            if (vol >= 0 && cur > st && abs(gv - vol) < vstep) gv = vol;
            while (cur + rl < st + ln) {
                int g2 = g4_vol(c, fr[cur + rl][c].vol, vmax);
                if (g2 != gv && !(abs(g2 - gv) < vstep)) break;
                rl++;
            }
            if (gv != vol) { put(o, 0x03); put(o, gv); vol = gv; }
            dur(o, rl, idx, cur > st);
            cur += rl;
        }
        f = st + ln; t = f;
    }
    if (label < 0) label = o->n;
    put(o, 0x12); put(o, (int)(label & 0xFF)); put(o, (int)(label >> 8 & 0xFF));
    (void)t;
    if (label > 0xFFFF) o->n = -1;                            /* does not fit: the caller tries coarser */
}

static void be32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
int data_nes_music(const char *nes_path, const char *g4_path, const char *out_path)
{
    static uint8_t nes[16 + 512 + 0x30000]; uint8_t *g4 = NULL, *prg; size_t n, g4n; FILE *f;
    int nsongs = (int)(sizeof NM_SONGS / sizeof NM_SONGS[0]), s, c, made = 0, ok = 0;
    buf file = {0, 0, 0};
    uint8_t index[16 + 6 * 56];
    nm_ch (*fr)[4] = (nm_ch (*)[4])calloc(NM_FRAMES + 1, sizeof *fr);
    nm_note *notes = (nm_note *)malloc(sizeof(nm_note) * 4 * 40000);
    if (!fr || !notes || !nes_is_gauntlet(nes_path)) goto out;
    if (!(f = fopen(nes_path, "rb"))) goto out;
    n = fread(nes, 1, sizeof nes, f); fclose(f);
    if (n < 16 + 0x20000) goto out;
    prg = nes + 16 + ((nes[6] & 4) ? 512 : 0);
    if (!(f = fopen(g4_path, "rb"))) goto out;
    fseek(f, 0, SEEK_END); g4n = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
    g4 = (uint8_t *)malloc(g4n);
    if (!g4 || g4n < 0x100000 || fread(g4, 1, g4n, f) != g4n) { fclose(f); goto out; }
    fclose(f); g4r = g4;
    nm_first = (uint32_t *)malloc(sizeof(uint32_t) * (NM_FRAMES + 2));
    if (!nm_first) goto out;
    memset(index, 0, sizeof index); memcpy(index, "NESM\x01", 5);
    for (n = 0; n < 16 + (size_t)nsongs * 56; n++) put(&file, 0);
    for (s = 0; s < nsongs; s++) {
        const uint8_t *ins[4]; long nn = 0, fs = 0, fl = 0, i; int vstep; uint32_t hdr, chs[10];
        ins[0] = g4_instr(0xA, 6); ins[1] = g4_instr(0xA, 9); ins[2] = g4_instr(0xA, 10); ins[3] = g4_instr(8, 1);
        memset(nm_ram, 0, sizeof nm_ram); memset(nm_wram, 0, sizeof nm_wram); nm_n = 0;
        nm_bank[0] = prg + 8 * 0x2000; nm_bank[1] = prg + 9 * 0x2000; nm_bank[2] = prg + 14 * 0x2000; nm_bank[3] = prg + 15 * 0x2000;
        P = 0x24 | FI;
        if (!nm_call(0x8003, 0)) goto out;
        for (nm_frame = 0; nm_frame < NM_FRAMES; nm_frame++) {
            nm_first[nm_frame] = (uint32_t)nm_n;
            if (!nm_call(0x8062, 0)) goto out;
            if (nm_frame == 1 && !nm_call(0x8035, (uint8_t)NM_SONGS[s])) goto out;
        }
        nm_first[NM_FRAMES] = (uint32_t)nm_n;
        nm_frames(fr, NM_FRAMES);
        {   nm_note *chn[4]; long cnt[4];
            for (c = 0; c < 4; c++) { chn[c] = notes + nn; cnt[c] = nm_notes(fr, NM_FRAMES, c, notes + nn, 4L * 40000 - nn); nn += cnt[c]; }
            if (!nm_find_loop(chn, cnt, NM_FRAMES, &fs, &fl)) { fprintf(stderr, "NES music: sound %d has no loop\n", NM_SONGS[s]); continue; } }
        /* the song header, the instruments, an idle stub (rest, jump to itself), the four channels */
        hdr = (uint32_t)file.n;
        put(&file, 0x1F); for (i = 0; i < 32; i++) put(&file, 0);
        for (c = 0; c < 4; c++) {
            long o = file.n - hdr; file.b[hdr + 1 + 2 * (12 + c)] = (uint8_t)o; file.b[hdr + 2 + 2 * (12 + c)] = (uint8_t)(o >> 8);
            for (i = 0; i < 25; i++) put(&file, ins[c][i]);
        }
        {   long o = file.n - hdr; int e;
            for (e = 0; e < 12; e++) { file.b[hdr + 1 + 2 * e] = (uint8_t)o; file.b[hdr + 2 + 2 * e] = (uint8_t)(o >> 8); }
            for (e = 0; e < 10; e++) chs[e] = (uint32_t)file.n;
            put(&file, 0xA0); put(&file, 0xFF); put(&file, 0x12); put(&file, 0); put(&file, 0); }
        for (c = 0; c < 4; c++) {
            static const int slot[4] = {0, 1, 2, 7};          /* FM 1, 2, 3 and FM 4 */
            buf ch = {0, 0, 0};
            for (vstep = 1; vstep <= 4; vstep++) {
                ch.n = 0; nm_channel(&ch, fr, c, ins[c], fs, fl, vstep);
                if (ch.n >= 0) break;
            }
            if (ch.n < 0) { free(ch.b); fprintf(stderr, "NES music: sound %d channel %d too long\n", NM_SONGS[s], c); goto out; }
            chs[slot[c]] = (uint32_t)file.n;
            for (i = 0; i < ch.n; i++) put(&file, ch.b[i]);
            free(ch.b);
            if (getenv("G4NESMUSICLOG")) fprintf(stderr, "NES music: sound %d channel %d: %ld bytes (volume step %d)\n", NM_SONGS[s], c, ch.n, vstep);
        }
        if (file.n & 1) put(&file, 0);
        {   uint8_t *e = file.b + 16 + made * 56; int k;
            e[0] = (uint8_t)NM_SONGS[s]; be32(e + 4, hdr);
            for (k = 0; k < 10; k++) be32(e + 8 + 4 * k, chs[k]);
            be32(e + 48, (uint32_t)fs); be32(e + 52, (uint32_t)fl); }
        fprintf(stderr, "NES music: sound %d, intro %.1f s, loop %.1f s\n", NM_SONGS[s], fs / 60.0, fl / 60.0);
        made++;
    }
    if (!made) goto out;
    memcpy(file.b, "NESM\x01", 5); file.b[5] = (uint8_t)made;
    if (file.n > NES_MUSIC_MAX) { fprintf(stderr, "NES music: %ld bytes, more than %d\n", file.n, NES_MUSIC_MAX); goto out; }
    if (!(f = fopen(out_path, "wb"))) goto out;
    ok = fwrite(file.b, 1, (size_t)file.n, f) == (size_t)file.n;
    fclose(f);
    if (ok) fprintf(stderr, "NES music: %d songs, %ld bytes -> %s\n", made, file.n, out_path);
out:
    free(fr); free(notes); free(g4); free(file.b); free(nm_first); nm_first = NULL; free(nm_log); nm_log = NULL; nm_n = nm_cap = 0;
    return ok;
}
