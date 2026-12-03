/* nesrooms.cpp -- the NES Gauntlet's rooms (Tengen 1988, MMC3) read from the player's own ROM, for
   GAUNTLET III (the NES quest). The game's own room loader ($817B, bank 0) is run on the port's 6502
   (cpu6502.h without decimal mode) with an MMC3 and just enough PPU for the game to reach its first
   room: start, 1 player, Elf, play. That moment is kept (the whole machine), and each room is then
   loaded from it by setting the room index $A3, until the screen is switched on again. What the
   loader leaves in RAM is the room (our reading, CLAUDE.md "NES Gauntlet"):
     $0300  wall bits, 30 rows x 4 bytes, bit 0 of each byte = the leftmost of its 8 cells
     $0400  object codes (slots 2-127; slot 0 = the hero), $0480 x * 8, $0500 y * 8, $0580 parameter
   Nothing from the game is in this file; the room data stays on the player's machine. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#define CPU6502_NO_DECIMAL
#include "cpu6502.h"
#include "nesrooms.h"

static struct nes_state {
    uint8_t ram[0x800], wram[0x2000], vram[0x1000], pal[32], oam[256];
    uint8_t ctrl, mask, status, oamaddr, latch_w, rbuf, fine_x; uint16_t v, t;
    uint8_t mmc_sel, mmc_reg[8], irq_latch, irq_cnt, irq_reload, irq_en, irq_line;
    uint8_t pad, pad_shift, pad_strobe;
    long extra_cyc;
    uint8_t A, X, Y, S, P; uint16_t PC; double cyc_acc;
} st, snap;
static uint8_t *prg, *chr; static int prg_banks, chr_size;

static uint8_t *prg_ptr(uint16_t a)
{
    int slot = (a - 0x8000) >> 13, b, last = prg_banks - 1, mode = (st.mmc_sel >> 6) & 1;
    switch (slot) {
    case 0: b = mode ? last - 1 : st.mmc_reg[6]; break;
    case 1: b = st.mmc_reg[7]; break;
    case 2: b = mode ? st.mmc_reg[6] : last - 1; break;
    default: b = last;
    }
    return prg + (b % prg_banks) * 0x2000 + (a & 0x1FFF);
}
static uint8_t ppu_rd(uint16_t a)
{
    a &= 0x3FFF;
    if (a < 0x2000) {
        int inv = (st.mmc_sel >> 7) & 1, s = (inv ? (a >> 10) ^ 4 : a >> 10) & 7, b;
        b = s < 4 ? (st.mmc_reg[s >> 1] & 0xFE) + (s & 1) : st.mmc_reg[2 + (s - 4)];
        return chr[(b % (chr_size / 0x400)) * 0x400 + (a & 0x3FF)];
    }
    if (a < 0x3F00) return st.vram[a & 0xFFF];
    a &= 0x1F; if ((a & 3) == 0) a &= 0x0F; return st.pal[a];
}
static void ppu_wr(uint16_t a, uint8_t d)
{
    a &= 0x3FFF;
    if (a < 0x2000) return;
    if (a < 0x3F00) { st.vram[a & 0xFFF] = d; return; }
    a &= 0x1F; if ((a & 3) == 0) a &= 0x0F; st.pal[a] = d & 0x3F;
}
static uint8_t rd(uint16_t a)
{
    if (a < 0x2000) return st.ram[a & 0x7FF];
    if (a < 0x4000) {
        switch (a & 7) {
        case 2: { uint8_t r = st.status; st.status &= 0x7F; st.latch_w = 0; return r; }
        case 4: return st.oam[st.oamaddr];
        case 7: { uint8_t r; uint16_t pa = st.v & 0x3FFF;
            if (pa >= 0x3F00) { r = ppu_rd(pa); st.rbuf = ppu_rd((uint16_t)(pa - 0x1000)); } else { r = st.rbuf; st.rbuf = ppu_rd(pa); }
            st.v = (uint16_t)(st.v + ((st.ctrl & 4) ? 32 : 1)); return r; }
        }
        return 0;
    }
    if (a == 0x4016) { uint8_t r = st.pad_strobe ? (st.pad & 1) : (st.pad_shift & 1); if (!st.pad_strobe) st.pad_shift = (uint8_t)(st.pad_shift >> 1 | 0x80); return (uint8_t)(0x40 | r); }
    if (a == 0x4017) return 0x40;
    if (a < 0x6000) return 0;
    if (a < 0x8000) return st.wram[a - 0x6000];
    return *prg_ptr(a);
}
static void wr(uint16_t a, uint8_t d)
{
    if (a < 0x2000) { st.ram[a & 0x7FF] = d; return; }
    if (a < 0x4000) {
        switch (a & 7) {
        case 0: st.ctrl = d; st.t = (uint16_t)((st.t & 0xF3FF) | (d & 3) << 10); break;
        case 1: st.mask = d; break;
        case 3: st.oamaddr = d; break;
        case 4: st.oam[st.oamaddr++] = d; break;
        case 5: if (!st.latch_w) { st.t = (uint16_t)((st.t & 0xFFE0) | d >> 3); st.fine_x = d & 7; }
                else st.t = (uint16_t)((st.t & 0x8C1F) | (d & 7) << 12 | (d >> 3) << 5);
                st.latch_w ^= 1; break;
        case 6: if (!st.latch_w) st.t = (uint16_t)((st.t & 0x00FF) | (d & 0x3F) << 8);
                else { st.t = (uint16_t)((st.t & 0xFF00) | d); st.v = st.t; }
                st.latch_w ^= 1; break;
        case 7: ppu_wr(st.v, d); st.v = (uint16_t)(st.v + ((st.ctrl & 4) ? 32 : 1)); break;
        }
        return;
    }
    if (a == 0x4014) { int i; for (i = 0; i < 256; i++) st.oam[(st.oamaddr + i) & 255] = rd((uint16_t)(d << 8 | i)); st.extra_cyc += 513; return; }
    if (a == 0x4016) { st.pad_strobe = d & 1; st.pad_shift = st.pad; return; }
    if (a < 0x6000) return;
    if (a < 0x8000) { st.wram[a - 0x6000] = d; return; }
    switch (a & 0xE001) {
    case 0x8000: st.mmc_sel = d; break;
    case 0x8001: st.mmc_reg[st.mmc_sel & 7] = d; break;
    case 0xC000: st.irq_latch = d; break;
    case 0xC001: st.irq_reload = 1; st.irq_cnt = 0; break;
    case 0xE000: st.irq_en = 0; st.irq_line = 0; break;
    case 0xE001: st.irq_en = 1; break;
    }
}
static void mmc3_clock(void)
{
    if (st.irq_cnt == 0 || st.irq_reload) { st.irq_cnt = st.irq_latch; st.irq_reload = 0; } else st.irq_cnt--;
    if (st.irq_cnt == 0 && st.irq_en) st.irq_line = 1;
}
static void incr_y(void)
{
    if ((st.v & 0x7000) != 0x7000) st.v = (uint16_t)(st.v + 0x1000);
    else { int cy = (st.v & 0x3E0) >> 5; st.v &= (uint16_t)~0x7000;
        if (cy == 29) { cy = 0; st.v ^= 0x800; } else if (cy == 31) cy = 0; else cy++;
        st.v = (uint16_t)((st.v & ~0x3E0) | cy << 5); }
}
static void cpu_save(void) { st.A = A; st.X = X; st.Y = Y; st.S = S; st.P = P; st.PC = PC; }
static void cpu_load(void) { A = st.A; X = st.X; Y = st.Y; S = st.S; P = st.P; PC = st.PC; }

/* One frame (262 lines). stop: 1 = at the room loader's start (bank 0 at $8000), 2 = when the screen
   is switched on. Returns 1 when the stop point was reached (CPU state left just there), -1 on a bad
   opcode, 0 otherwise. */
static int run_frame(long frame, int stop)
{
    int line;
    st.pad = 0;                                         /* start, start, right (Elf), A -- the title to play */
    if ((frame >= 450 && frame <= 455) || (frame >= 600 && frame <= 605)) st.pad = 0x08;
    if (frame >= 800 && frame <= 806) st.pad = 0x80;
    if (frame >= 900 && frame <= 910) st.pad = 0x01;
    for (line = 0; line < 262; line++) {
        int spent = 0;
        if (line < 240 && (st.mask & 0x18)) st.v = (uint16_t)((st.v & ~0x041F) | (st.t & 0x041F));
        if (line < 240 && (st.mask & 0x18) == 0x18 && line == st.oam[0] + 3) st.status |= 0x40;
        if (line == 241) { st.status |= 0x80; if (st.ctrl & 0x80) irq6502(1); }
        if (line == 261) { st.status &= (uint8_t)~0xE0; if (st.mask & 0x18) st.v = (uint16_t)((st.v & 0x041F) | (st.t & ~0x041F)); }
        st.cyc_acc += 113.667;
        while (spent < (int)st.cyc_acc) {
            if (st.irq_line && !(P & FI)) irq6502(0);
            if (stop == 1 && PC == 0x817B && prg_ptr(0x8000)[2] == 0) return 1;
            if (stop == 2 && (st.mask & 0x08)) return 1;
            if (!step()) return -1;
            spent += last_cyc + (int)st.extra_cyc; st.extra_cyc = 0;
        }
        st.cyc_acc -= spent;
        if (line < 240 && (st.mask & 0x18)) incr_y();
        if ((line < 240 || line == 261) && (st.mask & 0x18)) mmc3_clock();
    }
    return 0;
}

int nes_is_gauntlet(const char *path)                   /* 1 = an iNES file that looks like the Tengen Gauntlet */
{
    FILE *f = fopen(path, "rb"); uint8_t h[16]; int ok = 0;
    if (!f) return 0;
    if (fread(h, 1, 16, f) == 16 && !memcmp(h, "NES\x1a", 4) && h[4] == 8 && h[5] == 8 && (h[6] >> 4 | (h[7] & 0xF0)) == 4) {
        /* 128K PRG + 64K CHR, mapper 4: then the room loader's bank (0) holds its number at offset 2,
           and the pointers at $8A75 (maze streams) lie in banks 4-6's window */
        uint8_t b[0x2000];
        if (!(h[6] & 4) || fseek(f, 512, SEEK_CUR) == 0)
            if (fread(b, 1, sizeof b, f) == sizeof b) ok = b[2] == 0 && b[0x17B] != 0;
    }
    fclose(f);
    return ok;
}

/* Reads all 104 rooms. rooms[i] gets the 2K RAM after room i+1 was loaded. Returns 104, or 0. */
int nes_read_rooms(const char *path, uint8_t rooms[NES_ROOMS][0x800])
{
    FILE *f = fopen(path, "rb"); static uint8_t rom[16 + 512 + 0x30000]; size_t n; long frame; int r, got = 0;
    if (!f) return 0;
    n = fread(rom, 1, sizeof rom, f); fclose(f);
    if (n < 16 + 0x30000 || memcmp(rom, "NES\x1a", 4)) return 0;
    prg_banks = rom[4] * 2; chr_size = rom[5] * 0x2000;
    prg = rom + 16 + ((rom[6] & 4) ? 512 : 0); chr = prg + prg_banks * 0x2000;
    memset(&st, 0, sizeof st);
    st.mmc_reg[6] = 0; st.mmc_reg[7] = 1;
    A = X = Y = 0; S = 0xFD; P = 0x24; PC = (uint16_t)(rd(0xFFFC) | rd(0xFFFD) << 8);
    for (frame = 0; frame < 3000; frame++) {               /* to the first room */
        int k = run_frame(frame, 1);
        if (k < 0) return 0;
        if (k) break;
    }
    if (frame >= 3000) return 0;
    cpu_save(); snap = st;
    for (r = 0; r < NES_ROOMS; r++) {
        long fr; int k = 0;
        st = snap; cpu_load();
        st.ram[0xA3] = (uint8_t)r;
        for (fr = 0; fr < 600 && !k; fr++) {
            k = run_frame(100000 + fr, 2);
            if (k < 0) return 0;
        }
        if (!k) return 0;
        memcpy(rooms[r], st.ram, 0x800); got++;
    }
    return got;
}
