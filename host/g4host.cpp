/*
 * g4host.cpp -- host program for the C translation of Gauntlet 4 (Mega Drive).
 *
 * Runs the translated game (c/, c/gen/) natively: the ROM is loaded into the
 * 68000 memory array (for its data), the hardware is emulated here, and every
 * 68000 routine runs as its C translation. Reaching code that has no C version
 * stops the program with its address.
 *
 *   VDP        ports, registers, VRAM/CRAM/VSRAM, DMA (68000->VDP, fill, copy), a
 *              per-scanline renderer: planes A/B (full/cell/line H scroll, full or
 *              2-column V scroll), window, sprites, priorities, H32/H40
 *   Interrupts the game waits for vertical blank in wait_vblank (0x20496); the host
 *              replaces that routine with one frame: 224 lines with the HBlank
 *              interrupt fired by the VDP line counter (the RAM stub at $FF0000 is
 *              done here -- CRAM colour 2 <- the word at $FF001A -- then the
 *              translated continuation 0x1B936), then the VBlank interrupt (0x1A270)
 *   Pads       3-button pads on ports 1 and 2 (TH protocol), or a Team Player with four, scripted presses from the command line
 *   Sound      host/g4audio.cpp: YM2612 (Nuked-OPN2), PSG, the translated Z80 sample player;
 *              --wav FILE records it; in a window it plays and paces the frames
 *
 *   ghost ROM [--window] [--teamplayer] [--frames N] [--shot F,F,...] [--out DIR] [--press [P:]BUTTON@F-F ...]
 *   buttons: up down left right a b c start; P = player 1-4 (default 1)
 *   online: --host PORT --players N (you are player 1) | --join HOST:PORT; --delay F (host, default 4)
 *   --arcade-colours: start with the arcade game's floor/wall colours (also in the pause menu);
 *   --colours-file F: where arcade_colours.txt is (default: current folder, then the program's)
 *   --level-set gauntlet2: Arcade/Record play the Gauntlet II mazes (host/gauntlet2_levels.bin,
 *            made by g2_convert.py; --g2-levels FILE elsewhere)
 *   --original: none of the extras (host/g4mods.cpp: Options "Start Level"; pause menu here)
 *   --wav FILE: record the sound; --nosound: window without sound (60 Hz timer);
 *   --nomusic: no music (sound effects and voices only)
 *   --teamplayer: a Sega Team Player on port 1 carries players 1-4 (otherwise pads on ports 1, 2)
 *   --pads-background on|off: gamepads also work while the window is not in front (default on)
 *   --window (build with -DG4_SDL and SDL3: `pkg-config --cflags --libs sdl3`): play in a window, 60 Hz;
 *            keyboard and up to four gamepads, see window_input(); Esc quits; --frames 0 = no limit
 */
#include <stdio.h>
#include <atomic>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include <time.h>
#include <signal.h>
#include "../c/g4_m68k.h"
#include "../c/g4_z80.h"
#include "g4audio.h"
#include "g4extract.h"
#include "g4launch.h"
#include "matdisc.h"
#include "chd.h"
#include "g4data.h"
#include "nesmusic.h"
#include "g4pack.h"
#include "g2run.h"
#include "g4music.h"
#include "g4net.h"
#include "g4mods.h"

/* FNV-1a, for the online ROM and state checks */
static uint32_t hash_bytes(uint32_t h, const uint8_t *p, size_t n)
{
    while (n--) { h ^= *p++; h *= 16777619u; }
    return h;
}

/* g4_mem: defined in c/g4_bits.cpp */
static M68K cpu;

/* ------------------------------------------------------------------ untranslated code */
static long frame_no; static const char *outdir = ".";   /* (--out: shots, G4WINSHOT) */
void g4_external(M68K *c, uint32_t target)
{
    fprintf(stderr, "frame %ld: call into untranslated code at %06X (return address %06X)\n",
            frame_no, target, rd32(c->a[7]));
    exit(2);
}

/* ------------------------------------------------------------------ VDP */
static struct {
    uint8_t  vram[0x10000];
    uint16_t cram[64], vsram[40];
    uint8_t  reg[24];
    uint16_t addr; uint8_t code; int pending; int fill;
    int line, vb, hb;
} vdp;

uint32_t vtrace_dma_src;                                /* (G4VTRACE: the DMA source of the word being written) */
static int dma_len(void) { int n = vdp.reg[19] | (vdp.reg[20] << 8); return n ? n : 0x10000; }

static void vdp_store(uint16_t w)
{
    switch (vdp.code & 0x0F) {
    case 1: vdp.vram[vdp.addr & 0xFFFE] = (uint8_t)(w >> 8); vdp.vram[(vdp.addr & 0xFFFE) | 1] = (uint8_t)w;
        if (getenv("G4WTRACE")) {                        /* debug: who writes the panel's row G4WTRACE (window plane) */
            extern uint32_t dbg_last_call_x(void); static int n;
            uint16_t base = (uint16_t)((vdp.reg[3] & 0x3C) << 10), row = (uint16_t)atoi(getenv("G4WTRACE"));
            if (n < 100000 && vdp.addr >= base + row * 128 && vdp.addr < base + row * 128 + 128) { n++; extern uint32_t vtrace_ret; fprintf(stderr, "window row %d col %d = %04X after call %06X (address set from %06X) f%ld\n", row, (vdp.addr - base - row * 128) / 2, w, dbg_last_call_x(), vtrace_ret, frame_no); }
        }
        if (getenv("G4VTRACE")) {                        /* test aid: who writes VRAM bytes lo-hi (hex), e.g. G4VTRACE=6E0-880 */
            extern uint32_t dbg_last_call_x(void); static int n; static unsigned lo, hi; extern uint32_t vtrace_dma_src;
            if (!hi) sscanf(getenv("G4VTRACE"), "%x-%x", &lo, &hi);
            if (n < 200000 && vdp.addr >= lo && vdp.addr < hi) { n++; extern uint32_t vtrace_ret; fprintf(stderr, "vram %04X = %04X after call %06X (address set from %06X) dma src %06X\n", vdp.addr, w, dbg_last_call_x(), vtrace_ret, vtrace_dma_src); }
        }
        break;
    case 3: vdp.cram[(vdp.addr >> 1) & 63] = w & 0x0EEE;
        if (getenv("G4CTRACE")) {                        /* test aid: who writes CRAM entries lo-hi (decimal), e.g. G4CTRACE=17-23 */
            extern uint32_t dbg_last_call_x(void); static int n, lo = -1, hi; extern uint32_t vtrace_dma_src;
            if (lo < 0) sscanf(getenv("G4CTRACE"), "%d-%d", &lo, &hi);
            if (n < 2000 && ((vdp.addr >> 1) & 63) >= lo && ((vdp.addr >> 1) & 63) <= hi) { n++; fprintf(stderr, "cram %d = %03X after call %06X dma src %06X\n", (vdp.addr >> 1) & 63, w, dbg_last_call_x(), vtrace_dma_src); }
        }
        break;
    case 5: if (((vdp.addr >> 1) & 63) < 40) vdp.vsram[(vdp.addr >> 1) & 63] = w & 0x07FF;
        { extern uint32_t dbg_last_call_x(void); static int n; static uint16_t last = 0xFFFF; if (getenv("G4VSDEBUG") && n < 400 && ((vdp.addr >> 1) & 63) == 1 && w != last) { n++; last = w; fprintf(stderr, "vsram B = %04X after call %06X\n", w, dbg_last_call_x()); } }
        break;
    }
    vdp.addr = (uint16_t)(vdp.addr + vdp.reg[15]);
}

static void vdp_dma(void)
{
    int kind = vdp.reg[23] >> 6, n = dma_len();
    if (kind <= 1) {                                       /* 68000 memory -> VDP */
        uint32_t src = ((uint32_t)(vdp.reg[23] & 0x7F) << 17) | ((uint32_t)vdp.reg[22] << 9) | ((uint32_t)vdp.reg[21] << 1);
        while (n--) { uint32_t a = src & 0xFFFFFF; vtrace_dma_src = a; vdp_store((uint16_t)((g4_mem[a] << 8) | g4_mem[a + 1])); src += 2; }
        vtrace_dma_src = 0;
        vdp.code &= ~0x20;
    } else if (kind == 2) {
        vdp.fill = 1;                                      /* the next data write starts it */
    } else {                                               /* VRAM copy */
        uint16_t src = (uint16_t)(vdp.reg[21] | (vdp.reg[22] << 8));
        while (n--) { vdp.vram[vdp.addr] = vdp.vram[src++]; vdp.addr = (uint16_t)(vdp.addr + vdp.reg[15]); }
    }
}

static void vdp_ctrl(uint16_t w)
{
    if (vdp.pending) {
        vdp.pending = 0;
        vdp.addr = (uint16_t)((vdp.addr & 0x3FFF) | ((w & 3) << 14));
        vdp.code = (uint8_t)((vdp.code & 0x03) | ((w >> 2) & 0x3C));
        if ((vdp.code & 0x20) && (vdp.reg[1] & 0x10)) vdp_dma();
        return;
    }
    if ((w & 0xC000) == 0x8000) { int r = (w >> 8) & 0x1F; if (r < 24) vdp.reg[r] = (uint8_t)w; return; }
    vdp.code = (uint8_t)((vdp.code & 0x3C) | (w >> 14));
    vdp.addr = (uint16_t)((vdp.addr & 0xC000) | (w & 0x3FFF));
    vdp.pending = 1;
}

static void vdp_data(uint16_t w)
{
    vdp.pending = 0;
    if (vdp.fill) {
        int n = dma_len();
        vdp.fill = 0; vdp_store(w);
        while (n--) { vdp.vram[vdp.addr] = (uint8_t)(w >> 8); vdp.addr = (uint16_t)(vdp.addr + vdp.reg[15]); }
        return;
    }
    vdp_store(w);
}

static uint16_t vdp_read_data(void)
{
    uint16_t v = 0;
    vdp.pending = 0;
    switch (vdp.code & 0x0F) {
    case 0: v = (uint16_t)((vdp.vram[vdp.addr & 0xFFFE] << 8) | vdp.vram[(vdp.addr & 0xFFFE) | 1]); break;
    case 8: v = vdp.cram[(vdp.addr >> 1) & 63]; break;
    case 4: v = vdp.vsram[((vdp.addr >> 1) & 63) % 40]; break;
    }
    vdp.addr = (uint16_t)(vdp.addr + vdp.reg[15]);
    return v;
}

static long status_reads_since_frame;
static void run_frame(void);

static uint16_t vdp_status(void)
{
    /* code that polls the status port itself (not through wait_vblank) sees VBlank and HBlank
       toggle; if it polls a long time without a frame, a frame runs (watchdog) */
    vdp.vb ^= 1; vdp.hb ^= 1;
    if (++status_reads_since_frame > 20000) run_frame();
    return (uint16_t)(0x3400 | (vdp.vb << 3) | (vdp.hb << 2));
}

/* ------------------------------------------------------------------ pads */
/* players 1-4: buttons held this frame, bit set = pressed */
static uint8_t held[4];
static char launch_base[1024];            /* the program's folder (launcher.cfg) */
/* text entry for the in-game lobby (typing the host's address): host_text_* below */
static int text_active, text_done; static char text_buf[256];
enum { P_UP = 1, P_DOWN = 2, P_LEFT = 4, P_RIGHT = 8, P_A = 16, P_B = 32, P_C = 64, P_START = 128 };

/* the two control ports: data latch and direction (ctrl: bit set = output). An input line
   reads high (pull-up); TH (bit 6) and TR (bit 5) are what the console drives */
static struct { uint8_t data, ctrl, th, tr, counter; } port[2];
static int sound_buffer_ms;                /* --sound-buffer MS (0 = automatic: 60, or 160 under WSL) */
static int teamplayer;                    /* --teamplayer: a Sega Team Player on port 1, players 1-4 */
static int cpu_tp;                        /* CPU players in seats 3-4 (Battle): a Team Player while they play */
static unsigned human_seen;               /* seats a person has used (a key, a press, a gamepad) -- offline */
static FILE *frame_log_f;                 /* --frame-log FILE (launcher Tools "Log frame times") or G4FRAMELOG=1 (stderr) */
static double input_ms_sum, input_ms_max; static int audio_dry;   /* (for the frame log) */
static int pads_background = 1;           /* --pads-background on|off: gamepads keep working while the window is not in
                                            front (user 2026-12-08; launcher Controls, default on). SDL drops gamepad
                                            input of an unfocused window unless told otherwise. */
static int pad2_present;                  /* is anything plugged into port 2? Only once player 2 exists: a
                                             second gamepad, the keyboard's player-2 keys used, scripted
                                             player-2 presses, or (online) a second player. An empty
                                             port reads all lines high, which the game tells from a pad */

/* plain 3-button pad on port n, showing player n */
static uint8_t pad_read(int n)
{
    uint8_t h = held[n], v;
    if (port[n].th) {   /* TH=1: ? 1 C B R L D U (active low) */
        v = (uint8_t)(0x40 | (~((h & P_UP ? 1 : 0) | (h & P_DOWN ? 2 : 0) | (h & P_LEFT ? 4 : 0) | (h & P_RIGHT ? 8 : 0)
                                | (h & P_B ? 16 : 0) | (h & P_C ? 32 : 0)) & 0x3F));
    } else {         /* TH=0: ? 0 S A 0 0 D U */
        v = (uint8_t)(~((h & P_UP ? 1 : 0) | (h & P_DOWN ? 2 : 0) | (h & P_A ? 16 : 0) | (h & P_START ? 32 : 0)) & 0x33);
    }
    return v;
}

/* Sega Team Player (the game's reader is 0x024850, its reset 0x024806). TH high resets the
   sequence; every TH/TR change while TH is low steps to the next nibble, and TL (bit 4) echoes
   TR to acknowledge. Nibbles: 3 (TH high: with TH low F gives device ID 7), F, 0, 0, then the
   four pad types (0 = 3-button), then per pad: R L D U, then Start A C B (all active low) */
int host_human_seats(void)                       /* offline: how many seats people play (1 + the highest seat used) */
{
    int k, n = 1;
    if (teamplayer) { for (k = 1; k < 4; k++) if (human_seen >> k & 1) n = k + 1; return n; }
    return (human_seen & 2) ? 2 : 1;
}
static uint8_t teamplayer_read(int n)
{
    unsigned k = port[n].counter, nib;
    if (k == 0) nib = 0x3;
    else if (k == 1) nib = 0xF;
    else if (k < 4) nib = 0x0;
    else if (k < 8) nib = 0x0;                                   /* sockets A-D: 3-button pads */
    else if (k < 16) {
        uint8_t h = held[(k - 8) / 2];
        nib = (k & 1) ? ((h & P_B ? 1 : 0) | (h & P_C ? 2 : 0) | (h & P_A ? 4 : 0) | (h & P_START ? 8 : 0))
                      : (h & 0x0F);
        nib = ~nib & 0xF;
    } else nib = 0xF;
    return (uint8_t)((port[n].th << 6) | (port[n].tr << 5) | (port[n].tr << 4) | nib);
}

static uint8_t port_read(int n)
{
    uint8_t v = ((teamplayer || cpu_tp) && n == 0) ? teamplayer_read(0)
              : ((teamplayer || cpu_tp) && n == 1) ? 0x7F                    /* nothing on port 2 */
              : (n == 1 && !pad2_present) ? 0x7F                 /* nothing plugged in */
              : pad_read(n);
    return (uint8_t)((v & ~port[n].ctrl) | (port[n].data & port[n].ctrl & 0x7F));   /* outputs read back */
}

static void port_lines(int n)
{
    uint8_t th = (port[n].ctrl & 0x40) ? ((port[n].data >> 6) & 1) : 1;
    uint8_t tr = (port[n].ctrl & 0x20) ? ((port[n].data >> 5) & 1) : 1;
    if (th != port[n].th || tr != port[n].tr) {
        if (th) port[n].counter = 0;
        else if (port[n].counter < 255) port[n].counter++;
    }
    port[n].th = th; port[n].tr = tr;
}

/* ------------------------------------------------------------------ hardware hooks */
static int z80_busreq;
static uint32_t io_read(uint32_t a, int size)
{
    if (a >= 0xC00000 && a < 0xC00020) {
        uint32_t off = a & 0x1F;
        if (off < 4) { uint16_t v = vdp_read_data(); return size == 1 ? (off & 1 ? (v & 0xFF) : (v >> 8)) : v; }
        if (off < 8) { uint16_t v = vdp_status(); return size == 1 ? (off & 1 ? (v & 0xFF) : (v >> 8)) : v; }
        if (off < 0x10) { uint16_t v = (uint16_t)((vdp.line & 0xFF) << 8 | 0x80); return size == 1 ? (off & 1 ? (v & 0xFF) : (v >> 8)) : v; }
        return 0xFF;
    }
    if (a < 0xA02000u) {                                 /* Z80 RAM */
        uint32_t o = a - 0xA00000;
        return size == 1 ? g4z80_ram[o] : (uint32_t)((g4z80_ram[o] << 8) | g4z80_ram[(o + 1) & 0x1FFF]);
    }
    if (a >= 0xA04000 && a < 0xA04004) return audio_ym_read68k(a & 3);
    switch (a & ~1u) {
    case 0xA10000: return size == 1 ? 0xA0 : 0x00A0;     /* version: overseas, NTSC, no expansion */
    case 0xA10002: return port_read(0);
    case 0xA10004: return port_read(1);
    case 0xA10008: return port[0].ctrl;
    case 0xA1000A: return port[1].ctrl;
    case 0xA1000C: return 0;
    case 0xA11100: return size == 1 ? (z80_busreq ? 0 : 1) : (z80_busreq ? 0 : 0x100);  /* bit 0/8 clear = granted */
    }
    return 0;
}

static void io_write(uint32_t a, uint32_t v, int size)
{
    if (a >= 0xC00000 && a < 0xC00020) {
        uint32_t off = a & 0x1F;
        uint16_t w = size == 1 ? (uint16_t)((v & 0xFF) << 8 | (v & 0xFF)) : (uint16_t)v;
        if (off < 4) vdp_data(w);
        else if (off < 8) vdp_ctrl(w);
        else if (off == 0x10 || off == 0x11) audio_psg_write((uint8_t)v);   /* PSG */
        return;
    }
    if (a < 0xA02000u) {                                 /* Z80 RAM */
        uint32_t o = a - 0xA00000;
        if (audio_debug && o >= 0x10A && o <= 0x10B)
            fprintf(stderr, "f%ld 68000 -> Z80 $%04X = %02X (size %d)\n", frame_no, o, v & 0xFF, size);
        if (size == 1) g4z80_ram[o] = (uint8_t)v;
        else { g4z80_ram[o] = (uint8_t)(v >> 8); g4z80_ram[(o + 1) & 0x1FFF] = (uint8_t)v; }
        return;
    }
    switch (a & ~1u) {                                   /* control ports: data, ctrl */
    case 0xA10002: port[0].data = (uint8_t)v; port_lines(0); return;
    case 0xA10004: port[1].data = (uint8_t)v; port_lines(1); return;
    case 0xA10008: port[0].ctrl = (uint8_t)v; port_lines(0); return;
    case 0xA1000A: port[1].ctrl = (uint8_t)v; port_lines(1); return;
    }
    if (a >= 0xA04000 && a < 0xA04004) {                 /* YM2612: a word write puts its high byte on an even port */
        if (size == 1) audio_ym_write(0, a & 3, (uint8_t)v); else audio_ym_write(0, a & 2, (uint8_t)(v >> 8));
        return;
    }
    if ((a & ~1u) == 0xA11100 || (a & ~1u) == 0xA11200) {   /* Z80 bus request / reset (bit 8, or bit 0 of the byte) */
        int on = size == 1 ? ((a & 1) ? 0 : (v & 1)) : ((v >> 8) & 1);
        if (size == 1 && (a & 1)) return;
        if ((a & ~1u) == 0xA11100) { z80_busreq = on; audio_z80_busreq(on); }
        else audio_z80_reset(!on);
        return;
    }
    /* bank register, TMSS: ignored */
}

/* ------------------------------------------------------------------ renderer */
static int screen_w(void) { return (vdp.reg[12] & 0x81) ? 320 : 256; }
static uint32_t fb[224][320];
/* graphics packs (g4pack.cpp), per pixel, recorded by render_line when a pack is in use or being dumped:
   - the background: the best non-sprite layer's tile (pinfo_has PI_PLANE: name-table entry and the
     pixel's place in it as on screen; flips are applied when the pack picture is read) and its
     colour fb_plane; ovl_px = the Gauntlet II overlay's own pixel on it (bit 24 set), if any;
   - pic_id1 = 1 + the Gauntlet II picture/shape whose box covers the pixel (g4mods mods_pic_*), the
     place in it, its brightness/2;
   - the front sprite's box (opaque or not, where the planes would let it show; scov_*), spr_won =
     the game's pixel came from a sprite: a pack sprite may paint all of its square. */
static uint16_t pinfo_ent[224][320]; static uint8_t pinfo_lx[224][320], pinfo_ly[224][320], pinfo_has[224][320];
static uint32_t fb_plane[224][320], ovl_px[224][320];
static uint8_t pic_id1[224][320], pic_lx[224][320], pic_ly[224][320], pic_sc8[224][320];
static uint16_t scov_ent[224][320]; static uint8_t scov_lxy[224][320], scov_has[224][320], spr_won[224][320];
static uint16_t swin_ent[224][320]; static uint8_t swin_lxy[224][320];
static uint32_t line_rgb[224][64];                      /* palette packs: each line's 64 colours as drawn (the game changes
                                                           colours partway down the screen, e.g. for the panel) */   /* the sprite the game's pixel came from (spr_won) */
enum { PI_NONE, PI_PLANE };
int mods_pic_size(int id, int *w, int *h);
static int tint_box[5 * 16], n_tint;                   /* super sorcerers this frame: screen box + their sprite's attribute */
static uint32_t maroon(uint32_t o)                     /* their light maroon tint (user's choice): half the
                                                          colour, half deep red-purple at its brightness */
{
    int r = (o >> 16) & 255, g = (o >> 8) & 255, bl = o & 255, v = r > g ? r : g;
    if (bl > v) v = bl;
    r = (r + v * 80 / 100) / 2; g = (g + v * 8 / 100) / 2; bl = (bl + v * 22 / 100) / 2;
    return (uint32_t)(r << 16 | g << 8 | bl);
}
/* GENERATOR LEVELS (user 2026-12-06: "make the generator levels look different too"): Gauntlet 4 draws every generator in
   palette line 0 at any level (0x21BCC: look 0x502 ghosts' / 0x51D others' + 9 * level, no palette bits), so the three
   levels differ only in a few pixels. Display only: a generator's pixels are darkened by its level -- 1 = 60 %, 2 = 80 %,
   3 = as drawn -- the way monsters' level colours go from dark to bright. Generator = a line-0 sprite tile 0x502-0x537
   while those VRAM tiles still hold the level's generator pictures (cartridge *(0x42BE) + 32 * (tile - 0x100): in play
   and in the Hero/Monster Test). G4NOGENSHADE=1: off (test aid). */
static int gen_ok;
static int gen_level(uint16_t ent)
{
    unsigned t = ent & 0x7FF;
    if (!gen_ok || (ent & 0x6000) || t < 0x502 || t > 0x537) return 0;
    return 1 + (int)((t < 0x51D ? t - 0x502 : t - 0x51D) / 9);
}
static uint32_t gen_shade(uint32_t c, int lv)
{
    static const int f[4] = {256, 154, 205, 256};
    int k = f[lv & 3];
    return (uint32_t)((((c >> 16) & 255) * k >> 8) << 16 | (((c >> 8) & 255) * k >> 8) << 8 | ((c & 255) * k >> 8));
}
static void gen_check(void)
{
    uint32_t src = (uint32_t)g4_mem[0x42BE] << 24 | (uint32_t)g4_mem[0x42BF] << 16 | (uint32_t)g4_mem[0x42C0] << 8 | g4_mem[0x42C1];
    src = (src & 0xFFFFFF) + 32u * (0x502 - 0x100);
    gen_ok = !getenv("G4NOGENSHADE") && src + 54 * 32 <= 0x400000 && !memcmp(vdp.vram + 32 * 0x502, g4_mem + src, 54 * 32);
}
static int mug_on, mug_x, mug_y; static const uint8_t *mug_px;   /* the mugger's own picture this frame */
static int n_poi, poi_xy[2 * 64]; static const uint8_t *poi_px;   /* skull flasks over poisoned food this frame */
/* is this sprite (top-left x, y in the same terms as the boxes) a super sorcerer's own? Its record's attribute word and
   about its place (the picture sits 8 px above the record's spot) -- only that sprite is tinted, not the monsters
   crowding round it (user 2026-12-09: "the pink square ... enveloping the surrounding grunts": a 32 px box was tinted) */
static int spr_tint(int x, int y, uint16_t attr)
{
    int b;
    for (b = 0; b < n_tint; b++)
        if (attr == (uint16_t)tint_box[5 * b + 4] && abs(x - (tint_box[5 * b] + 4)) <= 8 && abs(y - (tint_box[5 * b + 1] - 4)) <= 8) return 1;
    return 0;
}
static uint8_t swin_t[224][320], scov_t[224][320];        /* graphics packs: the winning / front sprite is a super sorcerer */
static uint32_t fb_base[224][320];                     /* fb as drawn, before menus/messages on top */
static uint8_t fb_over[224][320];                        /* 1 = a host menu/message pixel (pause box etc.): even where its
                                                           colour equals the game's (black on black), the pack and the zoom
                                                           keep it (user: "tile graphics above the pause menu") */
#define FB_MARK 0x01000000u                              /* (set on every pixel before the menus draw; theirs lack it) */
static int pack_info_on;                               /* a pack or the tile dump is active */
static uint32_t *fb_hd; static int hd_w, hd_h;         /* the frame at the pack's resolution (pack_frame) */

static uint32_t ovr_rgb[64]; static uint64_t ovr_mask;     /* arcade colours: CRAM entries shown as these */

/* Character select, player colours (display only, so online play is unaffected). All heroes use
   palette line 0; each hero's own colours there are: Warrior red 11, Valkyrie blues 6/7/8, Wizard
   yellow 5 and beige 4, Elf greens 9/10 (skin, white, outline and browns are shared). A sprite
   pixel from a player's tiles (hero 0-35: 9 per player; shots 36-51: 4 per player) whose hero is
   not the player's own has those colours redrawn in the player's colour (red, blue, yellow, green)
   at the same brightness. */
static int hero_recolour(int slot, int ci, uint16_t c, uint32_t *out)
{
    extern int16_t g4_hero_class_tab[4];
    static const uint16_t team[4] = {1u << 11, 1u << 6 | 1u << 7 | 1u << 8, 1u << 5 | 1u << 4, 1u << 9 | 1u << 10};
    static const int hue[4][3] = {{7, 1, 1}, {3, 5, 7}, {7, 7, 3}, {2, 7, 2}};   /* the player's colour, full brightness */
    int cls = g4_hero_class_tab[slot], v, r, g, b, alt[3], own = mods_hero_colour(slot, alt);   /* (HERO COLOURS: the shop's
                                                           colour instead of the player's, also on the player's own hero) */
    const int *h3 = own ? alt : hue[slot];
    if (cls < 0) cls = slot;
    if ((!own && (cls & 3) == slot) || !((team[cls & 3] >> ci) & 1)) return 0;
    r = (c >> 1) & 7; g = (c >> 5) & 7; b = (c >> 9) & 7;
    v = r > g ? r : g; if (b > v) v = b;
    r = h3[0] * v / 7; g = h3[1] * v / 7; b = h3[2] * v / 7;
    *out = (uint32_t)((r * 36) << 16 | (g * 36) << 8 | (b * 36));
    return 1;
}

static uint32_t rgb(uint16_t c);
/* LOAD SAVEGAME's picture: the save's hero walking towards the viewer, from the game's own frames (WALK 0x35508:
   class*128 + facing*16 + step*4, + base $42F6; 9 tiles 24 x 24, column by column), palette line 0, the hero's own
   colours redrawn in the player's colour when the hero is not that player's (as hero_recolour). Display only. */
static void save_hero_icon(int x0, int y0, int cls, int slot, const uint16_t *pal)
{
    static const uint16_t team[4] = {1u << 11, 1u << 6 | 1u << 7 | 1u << 8, 1u << 5 | 1u << 4, 1u << 9 | 1u << 10};
    static const int hue[4][3] = {{7, 1, 1}, {3, 5, 7}, {7, 7, 3}, {2, 7, 2}};
    uint32_t off = 0x35508u + (uint32_t)(cls * 128 + ((frame_no >> 3) & 3) * 4), src;   /* (facing 0: towards the viewer) */
    int x, y;
    src = (g4_mem[off] << 24 | g4_mem[off + 1] << 16 | g4_mem[off + 2] << 8 | g4_mem[off + 3]) +
          (uint32_t)(g4_mem[0x42F6] << 24 | g4_mem[0x42F7] << 16 | g4_mem[0x42F8] << 8 | g4_mem[0x42F9]);
    src &= 0xFFFFFF;
    for (y = 0; y < 24; y++) for (x = 0; x < 24; x++) {
        int t = (x / 8) * 3 + y / 8, ci; uint8_t b = g4_mem[src + (uint32_t)(t * 32 + (y & 7) * 4 + (x & 7) / 2)];
        uint16_t cc;
        ci = (x & 1) ? b & 15 : b >> 4;
        if (!ci) continue;
        cc = pal[ci];
        if (cls != slot && ((team[cls] >> ci) & 1)) {
            int r = (cc >> 1) & 7, g = (cc >> 5) & 7, bb = (cc >> 9) & 7, v = r > g ? r : g; if (bb > v) v = bb;
            fb[y0 + y][x0 + x] = (uint32_t)((hue[slot][0] * v / 7 * 36) << 16 | (hue[slot][1] * v / 7 * 36) << 8 | (hue[slot][2] * v / 7 * 36));
        } else fb[y0 + y][x0 + x] = rgb(cc);
    }
}
static uint32_t rgb(uint16_t c)
{
    unsigned r = (c >> 1) & 7, g = (c >> 5) & 7, b = (c >> 9) & 7;
    return (r * 36) << 16 | (g * 36) << 8 | (b * 36);
}

/* one pixel of a 4bpp tile: entry = nametable word; returns colour index 0-15 */
static int tile_px(uint16_t entry, int x, int y)
{
    int idx = entry & 0x7FF, a;
    if (entry & 0x0800) x = 7 - x;
    if (entry & 0x1000) y = 7 - y;
    a = idx * 32 + y * 4 + (x >> 1);
    return (x & 1) ? (vdp.vram[a] & 15) : (vdp.vram[a] >> 4);
}

/* ZOOM (SHOP, user 2026-11-30): the play area seen from further away. After a frame, zoom_frame() renders the maze
   again in screen-sized passes with a virtual camera shift (zdx, zdy: the planes and sprites move together, sprites
   wrapped to the 512-pixel maze, the window plane off) into zview, then builds fb_hd (3x) from it: the play area from
   the wider view, the panel from fb. zoom_pass is set while a pass runs. */
static int zdx, zdy, zoom_pass, zsx, zsy, zmx = -1, zmy = -1;   /* zmx/zmy: the view's start in maze pixels on an axis
                                                           that doesn't wrap, else -1 */
static uint8_t zextra[1600][8]; static int n_zextra;      /* ZOOM: every sprite record (game state), drawn instead of the table */
static uint8_t win_opq[224][320];                       /* ZOOM: the window plane is opaque here (hint boxes over the maze) */
static int zoom_on;                                       /* this frame was zoomed (zout shows it) */
static uint32_t *zout; static int zo_w, zo_h, zo_pw;      /* ZOOM: the picture (zo_pw x 224 game pixels at zo_w x zo_h) */
static int zoom_line_w;                                   /* ZOOM pass: only this many pixels of the line are needed */
static void render_line(int y, int slot = 0)            /* (slot: the per-thread state in g4mods, 0 = main thread) */
{
    int W = screen_w(), cells = W / 8, x;
    int LW = zoom_pass && zoom_line_w > 0 && zoom_line_w < W ? zoom_line_w : W;
    int psw = (vdp.reg[16] & 3) == 3 ? 128 : (vdp.reg[16] & 3) == 1 ? 64 : 32;
    int psh = ((vdp.reg[16] >> 4) & 3) == 3 ? 128 : ((vdp.reg[16] >> 4) & 3) == 1 ? 64 : 32;
    uint32_t ba = (uint32_t)(vdp.reg[2] & 0x38) << 10, bb = (uint32_t)(vdp.reg[4] & 7) << 13;
    uint32_t bw = (uint32_t)(vdp.reg[3] & (W == 320 ? 0x3C : 0x3E)) << 10, hs = (uint32_t)(vdp.reg[13] & 0x3F) << 10;
    uint32_t sat = (uint32_t)(vdp.reg[5] & (W == 320 ? 0x7E : 0x7F)) << 9;
    int hmode = vdp.reg[11] & 3, vcol = (vdp.reg[11] >> 2) & 1;
    uint32_t hsa = hs + (hmode == 0 ? 0 : hmode == 2 ? (uint32_t)(y & ~7) * 4 : (uint32_t)y * 4);
    int hsA = ((vdp.vram[hsa] << 8) | vdp.vram[hsa + 1]) & 0x3FF, hsB = ((vdp.vram[hsa + 2] << 8) | vdp.vram[hsa + 3]) & 0x3FF;
    int win_h = vdp.reg[17] & 0x1F, win_right = vdp.reg[17] & 0x80, win_v = vdp.reg[18] & 0x1F, win_down = vdp.reg[18] & 0x80;
    int in_win_rows = !zoom_pass && (win_down ? (y >= win_v * 8) : (y < win_v * 8));
    static long tint_frame = -1;
    uint8_t spr_c[320]; uint8_t spr_p[320]; uint8_t spr_h[320], spr_g[320], spr_t[320], spr_ct[320]; uint16_t spr_ent[320]; uint8_t spr_lxy[320], spr_cov[320];
    uint16_t spr_went[320]; uint8_t spr_wlxy[320];      /* graphics packs: the sprite whose pixel won */   /* spr_h: 1 + the player whose tiles (character select colours) */
    int s, n;

    if (!(vdp.reg[1] & 0x40)) {                         /* display disabled: the backdrop colour only */
        uint32_t bd = rgb(vdp.cram[vdp.reg[7] & 0x3F]);
        for (x = 0; x < W; x++) fb[y][x] = bd;
        /* (nothing on this line for a graphics pack either -- it drew the last shown picture again: user 2026-12-02,
           the torn menu held for a second on the way back to the title) */
        memset(pinfo_has[y], 0, sizeof pinfo_has[y]); memset(scov_has[y], 0, sizeof scov_has[y]);
        memset(spr_won[y], 0, sizeof spr_won[y]); memset(pic_id1[y], 0, sizeof pic_id1[y]); memset(ovl_px[y], 0, sizeof ovl_px[y]);
        for (x = 0; x < W; x++) fb_plane[y][x] = bd;
        return;
    }
    /* sprites on this line: the first (lowest link order) opaque pixel wins */
    memset(spr_c, 0, sizeof spr_c); memset(spr_p, 0, sizeof spr_p); memset(spr_h, 0, sizeof spr_h); memset(spr_g, 0, sizeof spr_g); memset(spr_cov, 0, sizeof spr_cov); memset(spr_t, 0, sizeof spr_t);
    if (tint_frame != frame_no) { tint_frame = frame_no; n_tint = getenv("G4NOTINT") ? 0 : mods_tint_boxes(tint_box, 16);   /* (G4NOTINT: test aid) */ mug_on = mods_mugger_box(&mug_x, &mug_y, &mug_px); n_poi = mods_poison_boxes(poi_xy, 64, &poi_px); gen_check(); }
    for (s = 0, n = zoom_pass ? 80 : 0; n < 80 + (zoom_pass ? n_zextra : 0) && !mods_test_colours(NULL, NULL); n++) {   /* (zoomed: the game-state list only;
                                                           OPTIONS > Screen Test: no sprites -- the menus' side panel) */
        const uint8_t *ev; int sy, size, link, sx, sw, sh; uint16_t attr;
        if (n < 80) ev = vdp.vram + sat + (uint32_t)s * 8;
        else ev = zextra[n - 80];                        /* ZOOM: objects the 80-sprite table left out */
        sy = ((ev[0] << 8 | ev[1]) & 0x3FF) - 128; size = ev[2]; link = ev[3] & 0x7F;
        attr = (uint16_t)(ev[4] << 8 | ev[5]); sx = ((ev[6] << 8 | ev[7]) & 0x1FF) - 128;
        if (zoom_pass) {                                 /* (the 512-pixel maze: wrapped, unless that axis doesn't wrap --
                                                           then the sprite's real place, never the far edge's) */
            sx = zmx < 0 ? ((sx - zdx + 64) & 511) - 64 : (((zmx + ((sx - zsx) & 511)) & 511) - zmx) - (zdx - zsx);
            sy = zmy < 0 ? ((sy - zdy + 64) & 511) - 64 : (((zmy + ((sy - zsy) & 511)) & 511) - zmy) - (zdy - zsy);
        }
        sw = ((size >> 2) & 3) + 1; sh = (size & 3) + 1;
        if (y >= sy && y < sy + sh * 8) {
            int ry = y - sy, cx, tnt = n_tint && spr_tint(sx + zdx, sy + zdy, attr);
            if (attr & 0x1000) ry = sh * 8 - 1 - ry;
            for (cx = 0; cx < sw * 8; cx++) {
                int px = sx + cx, rx = (attr & 0x0800) ? sw * 8 - 1 - cx : cx, ci;
                uint16_t t;
                if (px < 0 || px >= LW) continue;
                t = (uint16_t)(((attr & 0x7FF) + (rx >> 3) * sh + (ry >> 3)) & 0x7FF);
                if (!spr_cov[px] && pack_info_on) {     /* graphics packs: the front sprite's box */
                    spr_cov[px] = 1; spr_ct[px] = (uint8_t)tnt; spr_ent[px] = (uint16_t)(t | (attr & 0xF800)); spr_lxy[px] = (uint8_t)((cx & 7) | ((y - sy) & 7) << 3);
                }
                if (spr_c[px]) continue;
                ci = tile_px(t, rx & 7, ry & 7);
                if (ci) {
                    spr_c[px] = (uint8_t)(((attr >> 13) & 3) * 16 + ci); spr_p[px] = (attr >> 15) & 1;
                    spr_went[px] = (uint16_t)(t | (attr & 0xF800)); spr_wlxy[px] = (uint8_t)((cx & 7) | ((y - sy) & 7) << 3);
                    if (!(attr & 0x6000) && t < 52) spr_h[px] = (uint8_t)(1 + (t < 36 ? t / 9 : (t - 36) / 4));
                    spr_g[px] = (uint8_t)gen_level((uint16_t)(t | (attr & 0xF800))); spr_t[px] = (uint8_t)tnt;
                }
            }
        }
        if (n < 80) { if (!link || link >= 80) { if (zoom_pass && n_zextra) { n = 79; continue; } break; } s = link; }   /* (link 80+ ends the list, as in H40 hardware) */
    }

    {   uint32_t *lc = line_rgb[y];                       /* this line's 64 colours (palette packs also use them later) */
        for (x = 0; x < 64; x++) lc[x] = ((ovr_mask >> x) & 1) ? ovr_rgb[x] : rgb(vdp.cram[x]);
    }
    for (x = 0; x < LW; x++) {
        int col = x / 16, layer_c[3] = {0, 0, 0}, layer_p[3] = {0, 0, 0}, k, best = -1, best_l = -1, ci;
        uint32_t ovl = 0; uint16_t pent[2] = {0, 0}; uint8_t plxy[2] = {0, 0}; int pic = -1, pic_x = 0, pic_y = 0, pic_sc = 256;
        int vsA = vdp.vsram[vcol ? (col * 2) % 40 : 0] & 0x3FF, vsB = vdp.vsram[vcol ? (col * 2 + 1) % 40 : 1] & 0x3FF;
        int in_win = !zoom_pass && (in_win_rows || (win_right ? (x >= win_h * 16) : (x < win_h * 16)));
        /* plane B */
        {
            int px = (x - hsB + zdx) & (psw * 8 - 1), py = (y + vsB + zdy) & (psh * 8 - 1);
            uint32_t a = bb + (uint32_t)((py / 8) * psw + px / 8) * 2;
            uint16_t ent = (uint16_t)(vdp.vram[a & 0xFFFF] << 8 | vdp.vram[(a + 1) & 0xFFFF]);
            ci = tile_px(ent, px & 7, py & 7);
            if (ci) { layer_c[0] = ((ent >> 13) & 3) * 16 + ci; layer_p[0] = ent >> 15; }
            pent[0] = ent; plxy[0] = (uint8_t)((px & 7) | (py & 7) << 3);
            ovl = mods_overlay_px(px, py, frame_no, slot);     /* Gauntlet II features on the maze (plane B in play) */
            if (!ovl && mods_floor_on) {                 /* Gauntlet II's own floors: only on Gauntlet IV's floor tiles */
                unsigned tn = ent & 0x7FF;
                if (mods_floor_tiles[tn >> 3] & (1u << (tn & 7))) ovl = mods_floor_px(px, py, slot);
                {   static const int fdbg = getenv("G4FLOORDBG") != NULL;   /* test aid: floor pixels per frame */
                    if (fdbg && !zoom_pass) { static long fr, nf, nt; nt++; if (ovl) nf++;
                        if (fr != frame_no) { fprintf(stderr, "floor f%ld: %ld of %ld floor-tile candidates drawn\n", fr, nf, nt); fr = frame_no; nf = nt = 0; } } }
            }
            if (pack_info_on) { const int *mp = mods_pic(slot); pic = mp[0]; pic_x = mp[1]; pic_y = mp[2]; pic_sc = mp[3]; }
        }
        /* plane A, or the window */
        if (in_win && (vdp.reg[17] || vdp.reg[18])) {
            int wcells = W == 320 ? 64 : 32;
            uint32_t a = bw + (uint32_t)((y / 8) * wcells + x / 8) * 2;
            uint16_t ent = (uint16_t)(vdp.vram[a & 0xFFFF] << 8 | vdp.vram[(a + 1) & 0xFFFF]);
            ci = tile_px(ent, x & 7, y & 7);
            if (ci) { layer_c[1] = ((ent >> 13) & 3) * 16 + ci; layer_p[1] = ent >> 15; }
            pent[1] = ent; plxy[1] = (uint8_t)((x & 7) | (y & 7) << 3);
            win_opq[y][x] = ci != 0;
        } else if (zoom_pass && win_down && !win_v && (vdp.reg[17] || vdp.reg[18])) {
            /* (ZOOM: the window covers the whole screen in play -- plane A never shows there; here it would be a
               second copy of the maze over plane B, hiding the Gauntlet II floor features drawn on B: acid, stun
               tiles... user 2026-12-01 "Acid Blobs / Stun Tiles invisible") */
        } else {
            if (!zoom_pass) win_opq[y][x] = 0;
            int px = (x - hsA + zdx) & (psw * 8 - 1), py = (y + vsA + zdy) & (psh * 8 - 1);
            uint32_t a = ba + (uint32_t)((py / 8) * psw + px / 8) * 2;
            uint16_t ent = (uint16_t)(vdp.vram[a & 0xFFFF] << 8 | vdp.vram[(a + 1) & 0xFFFF]);
            ci = tile_px(ent, px & 7, py & 7);
            if (ci) { layer_c[1] = ((ent >> 13) & 3) * 16 + ci; layer_p[1] = ent >> 15; }
            pent[1] = ent; plxy[1] = (uint8_t)((px & 7) | (py & 7) << 3);
        }
        layer_c[2] = spr_c[x]; layer_p[2] = spr_p[x];
        /* low to high: B, A, sprites, then the same with priority set */
        /* (the last of B, A, sprites, B high, A high, sprites high that has a pixel) */
        if (layer_c[2] && layer_p[2]) best_l = 2; else if (layer_c[1] && layer_p[1]) best_l = 1; else if (layer_c[0] && layer_p[0]) best_l = 0;
        else if (layer_c[2]) best_l = 2; else if (layer_c[1]) best_l = 1; else if (layer_c[0]) best_l = 0;
        best = best_l >= 0 ? layer_c[best_l] : vdp.reg[7] & 0x3F;
        fb[y][x] = line_rgb[y][best];
        if (best_l == 2 && spr_h[x]) { uint32_t rc; if (hero_recolour(spr_h[x] - 1, best & 15, vdp.cram[best], &rc)) fb[y][x] = rc; }
        else if (best_l == 2 && spr_t[x]) fb[y][x] = maroon(fb[y][x]);   /* super sorcerers */
        if (best_l == 2 && spr_g[x]) fb[y][x] = gen_shade(fb[y][x], spr_g[x]);   /* generator levels */
        static const int ovldbg = getenv("G4OVLDBG") ? atoi(getenv("G4OVLDBG")) : 0;   /* test aid: who wins where the
                                                           overlay draws (1 normal view, 2 zoom passes; G4THREADS=1) */
        if (ovl && ovldbg && (zoom_pass != 0) == (ovldbg == 2)) { static long cnt[4]; static long fr; cnt[best_l + 1]++;
            if (fr != frame_no) { fr = frame_no; fprintf(stderr, "ovl f%ld none %ld B %ld A %ld spr %ld\n", frame_no, cnt[0], cnt[1], cnt[2], cnt[3]); memset(cnt, 0, sizeof cnt); } }
        if (ovl && best_l == 0) fb[y][x] = ovl & 0xFFFFFF;   /* only where the maze shows: under sprites,
                                                                 not over the status panel (plane A) */
        if (mug_on && x + zdx >= mug_x && x + zdx < mug_x + 24 && y + zdy >= mug_y && y + zdy < mug_y + 24 && (best_l == 2 || best_l == 0)) {
            const uint8_t *q = mug_px + 4 * ((y + zdy - mug_y) * 24 + (x + zdx - mug_x));   /* the mugger's own picture */
            if (q[3] >= 128) fb[y][x] = (uint32_t)(q[0] << 16 | q[1] << 8 | q[2]);
            else if (best_l == 2) {                     /* hide Gauntlet 4's thief there: what is under the sprites */
                int ub = -1, l2;
                for (k = 0; k < 6; k++) { l2 = k % 3; if (l2 != 2 && layer_c[l2] && layer_p[l2] == k / 3) ub = layer_c[l2]; }
                if (ub < 0) ub = vdp.reg[7] & 0x3F;
                fb[y][x] = ovl ? ovl & 0xFFFFFF : ((ovr_mask >> ub) & 1) ? ovr_rgb[ub] : rgb(vdp.cram[ub]);
            }
        }
        if (n_poi && (best_l == 0 || (best_l == 2 && !spr_h[x]))) {   /* poisoned food: the skull flask over its
                                                           food sprite (heroes stay on top) */
            int j;
            for (j = 0; j < n_poi; j++) {
                int bx = x + zdx - poi_xy[2 * j], by = y + zdy - poi_xy[2 * j + 1];
                if (bx < 0 || bx >= 24 || by < 0 || by >= 24) continue;
                {   const uint8_t *q = poi_px + 4 * (by * 24 + bx);
                    if (q[3] >= 128) fb[y][x] = (uint32_t)(q[0] << 16 | q[1] << 8 | q[2]);
                    else if (best_l == 2 && bx >= 4 && bx < 20 && by >= 4 && by < 20) {   /* hide the food sprite (its 16x16
                                                           square only): what is under the sprites */
                        int ub = -1, l2;
                        for (k = 0; k < 6; k++) { l2 = k % 3; if (l2 != 2 && layer_c[l2] && layer_p[l2] == k / 3) ub = layer_c[l2]; }
                        if (ub < 0) ub = vdp.reg[7] & 0x3F;
                        fb[y][x] = ovl ? ovl & 0xFFFFFF : ((ovr_mask >> ub) & 1) ? ovr_rgb[ub] : rgb(vdp.cram[ub]);
                    }
                }
                break;
            }
        }
        if (pack_info_on) {                             /* graphics packs (pack_frame) */
            int ub, ul = -1, pri = (spr_ent[x] >> 15) & 1;   /* the picture without sprites */
            if (layer_c[1] && layer_p[1]) ul = 1; else if (layer_c[0] && layer_p[0]) ul = 0; else if (layer_c[1]) ul = 1; else if (layer_c[0]) ul = 0;
            ub = ul >= 0 ? layer_c[ul] : vdp.reg[7] & 0x3F;
            fb_plane[y][x] = line_rgb[y][ub];
            ovl_px[y][x] = (ovl && ul == 0) ? ovl : 0;
            pic_id1[y][x] = 0;
            if (ul == 0 && pic >= 0) { pic_id1[y][x] = (uint8_t)(pic + 1); pic_lx[y][x] = (uint8_t)pic_x; pic_ly[y][x] = (uint8_t)pic_y; pic_sc8[y][x] = (uint8_t)(pic_sc >> 1); }
            pinfo_has[y][x] = ul >= 0 ? PI_PLANE : PI_NONE;
            if (ul >= 0) { pinfo_ent[y][x] = pent[ul]; pinfo_lx[y][x] = plxy[ul] & 7; pinfo_ly[y][x] = plxy[ul] >> 3; }
            spr_won[y][x] = best_l == 2;
            if (best_l == 2) { swin_ent[y][x] = spr_went[x]; swin_lxy[y][x] = spr_wlxy[x]; swin_t[y][x] = spr_t[x]; }
            scov_has[y][x] = spr_cov[x] && (pri || !((layer_c[0] && layer_p[0]) || (layer_c[1] && layer_p[1])));
            if (scov_has[y][x]) { scov_ent[y][x] = spr_ent[x]; scov_lxy[y][x] = spr_lxy[x]; scov_t[y][x] = spr_ct[x]; }
        }
    }
    (void)cells;
}

/* ------------------------------------------------------------------ interrupts */

static void interrupt(int level, void (*handler)(M68K *))
{
    uint16_t sr = (uint16_t)((cpu.sr & 0xFF00) | (cpu.x << 4) | (cpu.n << 3) | (cpu.z << 2) | (cpu.v << 1) | cpu.cf);
    if (((cpu.sr >> 8) & 7) >= level) {                  /* masked */
        if (level == 6 && extract_music_active) {        /* --extract-music: the attract loop masks the vblank for
                                                            ~2.4 s while it changes screens; the music sequencer
                                                            (vblank 0x1B7D0: 0xFE004, 0xFE00C) must not stall, or a
                                                            note hangs in the recording -- run just those */
            M68K keep = cpu;
            JSR(&cpu, 0xE00000, 0x0FE004);
            JSR(&cpu, 0xE00000, 0x0FE00C);
            cpu = keep;
        }
        return;
    }
    push32(&cpu, 0xE00000);                              /* return address: not used, popped below */
    cpu.a[7] -= 2; wr16(cpu.a[7], sr);
    cpu.sr = (uint32_t)((sr & 0xF8FF) | 0x2000 | (level << 8));
    handler(&cpu);                                       /* the handler's rte is its C return */
    sr = rd16(cpu.a[7]); cpu.a[7] += 2; (void)pop32(&cpu);
    cpu.sr = sr; cpu.x = (sr >> 4) & 1; cpu.n = (sr >> 3) & 1; cpu.z = (sr >> 2) & 1; cpu.v = (sr >> 1) & 1; cpu.cf = sr & 1;
}

/* The game copies one of two HBlank handlers to $FF0000 (0x1DC30 / 0x1DC60) and patches
   their immediate operands as it runs, so they are done here, reading those operands from RAM.
   A stub is recognised by comparing RAM with its ROM source, skipping the patched bytes. */
static int stub_is(uint32_t rom, int len, int skip_lo, int skip_hi)
{
    int k;
    for (k = 0; k < len; k++)
        if ((k < skip_lo || k > skip_hi) && g4_mem[0xFF0000 + k] != g4_mem[rom + k]) return 0;
    return 1;
}

static void hblank_handler(M68K *c)
{
    if (stub_is(0x01B912, 0x24, 0x1A, 0x1B)) {
        /* levels (from 0x1B912): movem.l d0-d1/a0,-(a7); CRAM address 4 (colour 2); wait for HBlank;
           move.w #imm,(VDP data) with imm the word at $FF001A; jmp $1B936 (restores, rte) */
        movem_push(c, MV_D(0) | MV_D(1) | MV_A(0));
        c->a[0] = 0xC00004;
        vdp_ctrl(0xC004); vdp_ctrl(0x0000);
        c->d[1] = 4;
        vdp_data(rd16(0xFF001A));
        g4_lookup(0x01B936)(c);
        return;
    }
    if (stub_is(0x01B8D6, 0x30, 0x0C, 0x0D)) {
        /* title / menus (from 0x1B8D6): CRAM address $3E (colour 31) <- the word at $FF000C;
           then $FF000C <- word at $FFC246 + $FFEB6C; $FFEB6C += 2; rte */
        uint32_t a1;
        vdp_ctrl(0xC03E); vdp_ctrl(0x0000);
        vdp_data(rd16(0xFF000C));
        a1 = 0xFFC246 + sext16(rd16(0xFFEB6C));
        wr16(0xFF000C, rd16(a1));
        wr16(0xFFEB6C, (uint16_t)(rd16(0xFFEB6C) + 2));
        return;                                          /* registers untouched: a1 was saved and restored */
    }
    {
        int k;
        fprintf(stderr, "frame %ld: HBlank code at $FF0000 is not a known stub:", frame_no);
        for (k = 0; k < 48; k++) fprintf(stderr, " %02X", g4_mem[0xFF0000 + k]);
        fprintf(stderr, "\n"); exit(2);
    }
}

/* ------------------------------------------------------------------ window (SDL3, -DG4_SDL) */
static int use_window;
/* video settings (launcher: --resolution WxH, --display, --aspect, --pack) */
static int video_w = 960, video_h = 672, video_display, video_aspect;   /* display 0 window 1 fullscreen 2 borderless;
                                                          aspect 0 4:3 1 square pixels 2 stretch 3 sharp */
static int video_wide;                                  /* --widescreen: 16:9, a wider play area (with a bought zoom) */
int host_widescreen(void) { return video_wide; }
static int video_compact;                               /* --compact-panel: the compact HD status panel (user 2026-11-30) */
int host_compact_panel(void) { return video_compact; }
static int opt_screen_wrap;                             /* --screen-wrap: random-rule wrapping kept at full zoom (user 2026-12-02) */
int host_screen_wrap(void) { return opt_screen_wrap; }
static int opt_split;                                  /* --split-screen: a view per hero (user 2026-12-04) */
int host_split_screen(void) { return opt_split; }
static char video_pack[128];                           /* graphics pack (loading: to come) */
/* sound output: --wav FILE (16-bit stereo at AUDIO_RATE, header patched at exit) */
static FILE *wav; static uint32_t wav_frames;
static void wav_close(void)
{
    uint32_t bytes = wav_frames * 4;
    uint8_t h[44] = {'R','I','F','F',0,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,1,0,2,0,
                     AUDIO_RATE & 255, (AUDIO_RATE >> 8) & 255, AUDIO_RATE >> 16, 0,
                     (AUDIO_RATE * 4) & 255, ((AUDIO_RATE * 4) >> 8) & 255, (AUDIO_RATE * 4) >> 16, 0,
                     4,0,16,0,'d','a','t','a',0,0,0,0};
    uint32_t riff = bytes + 36; int i;
    for (i = 0; i < 4; i++) { h[4 + i] = (uint8_t)(riff >> (8 * i)); h[40 + i] = (uint8_t)(bytes >> (8 * i)); }
    if (!wav) return;
    fseek(wav, 0, SEEK_SET); fwrite(h, 1, 44, wav); fclose(wav); wav = NULL;
    fprintf(stderr, "wav: %u frames, peak %d\n", wav_frames, (int)audio_peak);
}
static void wav_open(const char *name)
{
    static const uint8_t zero[44] = {0};
    wav = fopen(name, "wb");
    if (!wav) { perror(name); exit(1); }
    fwrite(zero, 1, 44, wav);
    atexit(wav_close);
}
static void audio_play(const int16_t *s, int n);

/* test aid: G4YMLOG=file logs every sound-chip write (time in samples, port, register, value) */
static FILE *ymlog;
static void ymlog_write(unsigned port, unsigned addr, unsigned val) { fprintf(ymlog, "e %llu %02X%02X%02X\n", (unsigned long long)audio_clock, port, addr, val); }
static void audio_out(void)
{
    const int16_t *s; int n = audio_take(&s);
    if (n && getenv("G4MUTE")) memset((void *)s, 0, (size_t)n * 4);   /* test: silence, timing unchanged */
    if (wav && n) { fwrite(s, 4, (size_t)n, wav); wav_frames += (uint32_t)n; }
    if (extract_music_active) extract_audio(s, n);
    audio_play(s, n);
}

#ifdef G4_SDL
#include <SDL3/SDL.h>                    /* SDL3 (window, sound, gamepads); SDL2 until 2026-11-21 */
static SDL_Window *win; static SDL_Renderer *ren; static SDL_Texture *tex, *tex_g2;   /* tex_g2: Gauntlet II attract pictures */
static SDL_AudioStream *adev; static int no_sound, dev_rate, latency_frames;
static Uint64 next_frame, perf_hz;

/* Pace and sound. Frames run on a timer at the Mega Drive's own rate (59.92 Hz). The chips'
   sound (AUDIO_RATE) is resampled here to the sound device's rate, nudged by up to 0.5 % to
   keep the queue near its target (devices' clocks never agree exactly with ours). If the
   queue runs dry the target grows (to 250 ms); if far too much is queued, a frame's sound is
   dropped. WSLg's PulseAudio (sent on to Windows) takes samples in ~190 ms gulps at an uneven
   rate: following its apparent rate changed the pitch, so the pitch stays fixed and it gets
   occasional drops instead. */
#define FRAME_HZ 59.9227
static double rs_pos;                    /* resampler position between the last input frame and the next */
static int16_t rs_last[2];

static void audio_play(const int16_t *s, int n)
{
    static int16_t out[2 * 8192];
    static double avg; static int playing; static long last_raise = -999;
    int queued, target, m = 0, i;
    double step, adj;
    if (!adev || !n) return;
    queued = SDL_GetAudioStreamQueued(adev) / 4;
    if (playing && queued == 0) audio_dry++;          /* (frame log: the sound ran out = a skip) */
    if (playing && queued == 0 && latency_frames < dev_rate / 4 && frame_no - last_raise > 60) {   /* ran dry: allow more */
        latency_frames += dev_rate / 50; last_raise = frame_no;
        if (audio_debug) fprintf(stderr, "audio: underrun, latency now %d ms\n", latency_frames * 1000 / dev_rate);
    }
    target = latency_frames;
    avg = playing ? avg * 0.97 + queued * 0.03 : queued;                    /* devices take samples in bursts */
    if (playing && queued > target * 3 / 2) return;   /* too much queued: drop this frame's sound (pitch stays right) */
    adj = 0.005 * (target - avg) / target;                                  /* queue short: more samples */
    if (adj > 0.005) adj = 0.005; if (adj < -0.005) adj = -0.005;
    step = (double)AUDIO_RATE / ((double)dev_rate * (1.0 + adj));           /* input frames per output frame */
    /* linear interpolation; input frame -1 is the previous call's last */
    while (m < 8192) {
        int k = (int)rs_pos; double f = rs_pos - k;
        const int16_t *p0 = k == 0 ? rs_last : s + 2 * (k - 1), *p1 = s + 2 * k;
        if (k >= n) break;
        for (i = 0; i < 2; i++) out[2 * m + i] = (int16_t)(p0[i] + (p1[i] - p0[i]) * f);
        m++;
        rs_pos += step;
    }
    rs_pos -= n;
    rs_last[0] = s[2 * n - 2]; rs_last[1] = s[2 * n - 1];
    SDL_PutAudioStreamData(adev, out, m * 4);
    if (audio_debug && frame_no % 60 == 0)
        fprintf(stderr, "audio: device %d Hz, queued %d (avg %.0f, target %d), nudge %+.3f%%\n", dev_rate,
                queued, avg, target, adj * 100);
    if (!playing && queued + m >= target) { SDL_ResumeAudioStreamDevice(adev); playing = 1; }
}

static void window_open(void)
{
    SDL_AudioSpec want;
#ifdef _WIN32   /* window and taskbar icon: resource 1 of the exe (build_win.sh adds ghost.ico when present) */
    SDL_SetHint("SDL_WINDOWS_INTRESOURCE_ICON", "1");
    SDL_SetHint("SDL_WINDOWS_INTRESOURCE_ICON_SMALL", "1");
#endif
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, pads_background ? "1" : "0");   /* before SDL_Init */
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); exit(1); }
    if (!no_sound && SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        SDL_zero(want);
        want.format = SDL_AUDIO_S16; want.channels = 2;
        want.freq = 48000;                               /* we resample to this; SDL converts to the device's own */
        adev = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &want, NULL, NULL);   /* starts paused */
        if (!adev) fprintf(stderr, "no sound: %s\n", SDL_GetError());
        else {
            const char *ms = getenv("G4LATENCY");
            static char ms_arg[16];
            if (!ms && sound_buffer_ms > 0) { snprintf(ms_arg, sizeof ms_arg, "%d", sound_buffer_ms); ms = ms_arg; }   /* --sound-buffer; sound queue target, ms (default 60;
                                                                   160 under WSL, whose sound comes in gulps) */
            int wsl = getenv("WSL_DISTRO_NAME") != NULL;
            dev_rate = want.freq;
            latency_frames = dev_rate * (ms ? atoi(ms) : wsl ? 160 : 60) / 1000;
            if (latency_frames < 2048) latency_frames = 2048;
        }
    }
    win = SDL_CreateWindow("Ghost " GHOST_VERSION, video_w, video_h, SDL_WINDOW_RESIZABLE | (getenv("G4HIDDEN") ? SDL_WINDOW_HIDDEN : 0));   /* centred
                                                          (G4HIDDEN: test aid, no window on the desktop) */
    if (win && video_display) {                          /* fullscreen: the display mode nearest the resolution;
                                                            borderless: a full-screen window at the desktop's own */
        if (video_display == 1) {
            SDL_DisplayMode m;
            if (SDL_GetClosestFullscreenDisplayMode(SDL_GetDisplayForWindow(win), video_w, video_h, 0.0f, false, &m)) SDL_SetWindowFullscreenMode(win, &m);
        } else SDL_SetWindowFullscreenMode(win, NULL);
        SDL_SetWindowFullscreen(win, true);
    }
    ren = SDL_CreateRenderer(win, NULL);                 /* paced by our timer, not vsync (off by default) */
    tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, 320, 224);
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST); /* sharp pixels (SDL3 smooths by default) */
    perf_hz = SDL_GetPerformanceFrequency();
    next_frame = SDL_GetPerformanceCounter();
}

/* input, read once a frame into held[0..3] (players 1-4):
     keyboard player 1: arrows = d-pad, Z/X/C = A/B/C, Enter = Start
     keyboard player 2: W/A/S/D = d-pad, F/G/H = A/B/C, Space = Start
     gamepads (SDL Gamepad, hot-pluggable): players 1-4 in the order connected (a slot
       freed by unplugging is refilled first); d-pad or left stick, West/South/East face buttons
       (X/A/B on an Xbox pad, Square/Cross/Circle on a PlayStation pad) = A/B/C, North also = C,
       Start = Start
   Players 3 and 4 reach the game only through the Team Player (--teamplayer).
   Esc or closing the window quits */
static SDL_Gamepad *ctl[4];

static void controller_open(SDL_JoystickID id)
{
    int slot;
    SDL_Gamepad *g;
    if (!SDL_IsGamepad(id)) return;
    for (slot = 0; slot < 4; slot++)                     /* already open (also reported at start-up), or a slot whose pad
                                                           went away without a REMOVED event (switched off and on: it
                                                           comes back with a new id -- it gets its old slot back) */
        if (ctl[slot] && SDL_GetGamepadID(ctl[slot]) == id) return;
    for (slot = 0; slot < 4; slot++)
        if (ctl[slot] && !SDL_GamepadConnected(ctl[slot])) {
            fprintf(stderr, "gamepad %d disconnected\n", slot + 1);
            SDL_CloseGamepad(ctl[slot]); ctl[slot] = NULL;
        }
    for (slot = 0; slot < 4 && ctl[slot]; slot++) {}
    if (slot == 4) return;
    g = SDL_OpenGamepad(id);
    if (!g) return;
    ctl[slot] = g;
    fprintf(stderr, "gamepad %d: %s\n", slot + 1, SDL_GetGamepadName(g));
}

static void controller_close(SDL_JoystickID id)
{
    int slot;
    for (slot = 0; slot < 4; slot++)
        if (ctl[slot] && SDL_GetGamepadID(ctl[slot]) == id) {
            fprintf(stderr, "gamepad %d disconnected\n", slot + 1);
            SDL_CloseGamepad(ctl[slot]); ctl[slot] = NULL;
        }
}

static uint8_t controller_held(SDL_Gamepad *g)
{
    enum { DEAD = 12000 };
    uint8_t h = 0; int x, y;
    if (!g) return 0;
    x = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTX);
    y = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTY);
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_UP) || y < -DEAD) h |= P_UP;
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_DOWN) || y > DEAD) h |= P_DOWN;
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_LEFT) || x < -DEAD) h |= P_LEFT;
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || x > DEAD) h |= P_RIGHT;
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_WEST)) h |= P_A;     /* Xbox X, PlayStation Square */
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_SOUTH)) h |= P_B;    /* Xbox A, Cross */
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_EAST)) h |= P_C;     /* Xbox B, Circle */
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_NORTH)) h |= P_C;    /* Xbox Y, Triangle */
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_START)) h |= P_START;
    return h;
}

static int ed_pic_to_cell(float u, float v, int *cx, int *cy);   /* (after zoom_frame) */
static int ed_pic_width(void);
static SDL_FRect picture_rect(int pw, int ph);
static int ed_pick_at(float u, float v);                 /* (the picker's grid under the mouse: piece, or -1) */
static void ed_mouse(void)                               /* the cell under the mouse and its buttons, to g4mods */
{
    float mx, my, u, v; SDL_MouseButtonFlags b; SDL_FRect d; int cx, cy, k; static int lastb;
    if (!mods_editor_on() || !ed_pic_width() || SDL_GetMouseFocus() != win || getenv("G4HIDDEN")) { mods_editor_mouse(-1, -1, 0); return; }
    b = SDL_GetMouseState(&mx, &my);
    SDL_RenderCoordinatesFromWindow(ren, mx, my, &mx, &my);
    d = picture_rect(ed_pic_width(), 224);
    u = (mx - d.x) * ed_pic_width() / d.w; v = (my - d.y) * 224 / d.h;   /* game pixels on the picture */
    if ((b & SDL_BUTTON_LMASK) && !(lastb & SDL_BUTTON_LMASK) && (k = ed_pick_at(u, v)) >= 0) mods_editor_pick(k);   /* (a click on
                                                           the picker's grid chooses that piece) */
    lastb = (int)b;
    if (!ed_pic_to_cell(u, v, &cx, &cy)) { mods_editor_mouse(-1, -1, 0); return; }
    mods_editor_mouse(cx, cy, ((b & SDL_BUTTON_LMASK) ? 1 : 0) | ((b & SDL_BUTTON_RMASK) ? 2 : 0));
}
static void window_input(void)
{
    SDL_Event ev; const bool *k; uint8_t h; int i;
    while (SDL_PollEvent(&ev)) {
        if (text_active) {                               /* typing (lobby): keys are letters, not buttons */
            if (ev.type == SDL_EVENT_TEXT_INPUT) { size_t l = strlen(text_buf); if (l + strlen(ev.text.text) < sizeof text_buf - 1) strcat(text_buf, ev.text.text); continue; }
            if (ev.type == SDL_EVENT_KEY_DOWN) {
                if (ev.key.key == SDLK_BACKSPACE && text_buf[0]) text_buf[strlen(text_buf) - 1] = 0;
                else if (ev.key.key == SDLK_RETURN || ev.key.key == SDLK_KP_ENTER) text_done = 1;
                else if (ev.key.key == SDLK_ESCAPE) text_done = -1;
                continue;
            }
        }
        if (ev.type == SDL_EVENT_QUIT || (ev.type == SDL_EVENT_KEY_DOWN && ev.key.key == SDLK_ESCAPE)) { SDL_Quit(); exit(0); }
        if (ev.type == SDL_EVENT_GAMEPAD_ADDED) controller_open(ev.gdevice.which);
        if (ev.type == SDL_EVENT_GAMEPAD_REMOVED) controller_close(ev.gdevice.which);
    }
    ed_mouse();
    k = SDL_GetKeyboardState(NULL);
    if (text_active) k = NULL;                          /* (the keyboard is typing) */
    h = 0;
    if (!k) { for (i = 0; i < 4; i++) held[i] |= controller_held(ctl[i]); return; }
    if (k[SDL_SCANCODE_UP]) h |= P_UP;       if (k[SDL_SCANCODE_DOWN]) h |= P_DOWN;
    if (k[SDL_SCANCODE_LEFT]) h |= P_LEFT;   if (k[SDL_SCANCODE_RIGHT]) h |= P_RIGHT;
    if (k[SDL_SCANCODE_Z]) h |= P_A;         if (k[SDL_SCANCODE_X]) h |= P_B;
    if (k[SDL_SCANCODE_C]) h |= P_C;         if (k[SDL_SCANCODE_RETURN]) h |= P_START;
    held[0] |= h;
    h = 0;
    if (k[SDL_SCANCODE_W]) h |= P_UP;        if (k[SDL_SCANCODE_S]) h |= P_DOWN;
    if (k[SDL_SCANCODE_A]) h |= P_LEFT;      if (k[SDL_SCANCODE_D]) h |= P_RIGHT;
    if (k[SDL_SCANCODE_F]) h |= P_A;         if (k[SDL_SCANCODE_G]) h |= P_B;
    if (k[SDL_SCANCODE_H]) h |= P_C;         if (k[SDL_SCANCODE_SPACE]) h |= P_START;
    held[1] |= h;
    for (i = 0; i < 4; i++) held[i] |= controller_held(ctl[i]);
}

/* while waiting for the network: keep the window alive (Esc / close still quit) */
static void net_wait_events(void)
{
    SDL_Event ev;
    while (SDL_PollEvent(&ev))
        if (ev.type == SDL_EVENT_QUIT || (ev.type == SDL_EVENT_KEY_DOWN && ev.key.key == SDLK_ESCAPE)) { SDL_Quit(); exit(0); }
        else if (ev.type == SDL_EVENT_GAMEPAD_ADDED) controller_open(ev.gdevice.which);   /* (pads found at start-up arrive */
        else if (ev.type == SDL_EVENT_GAMEPAD_REMOVED) controller_close(ev.gdevice.which); /*  here while we wait to connect) */
}
static void window_title(void)
{
    char t[64];
    snprintf(t, sizeof t, "Ghost " GHOST_VERSION " -- online, player %d of %d", net_player + 1, net_players);
    SDL_SetWindowTitle(win, t);
}

static SDL_FRect picture_rect(int pw, int ph)          /* where a pw x ph picture goes in the window */
{
    int ow = video_w, oh = video_h; SDL_FRect r; double want, sx, sy;
    SDL_GetCurrentRenderOutputSize(ren, &ow, &oh);
    if (video_aspect == 2) { r.x = 0; r.y = 0; r.w = (float)ow; r.h = (float)oh; return r; }
    if (video_aspect == 3) {                           /* sharp: the largest whole-number scale */
        int k = ow / pw < oh / ph ? ow / pw : oh / ph; if (k < 1) k = 1;
        r.w = (float)(pw * k); r.h = (float)(ph * k);
    } else {
        want = video_aspect == 0 ? (pw > 320 ? 16.0 / 9.0 : 4.0 / 3.0) : (double)pw / (double)ph;   /* 4:3 as on a TV (16:9
                                                           for the widescreen picture), or square pixels */
        sx = ow; sy = ow / want;
        if (sy > oh) { sy = oh; sx = oh * want; }
        r.w = (float)sx; r.h = (float)sy;
    }
    r.x = (ow - r.w) / 2; r.y = (oh - r.h) / 2;
    return r;
}
static void window_present(void)
{
    int W = screen_w(), gw, gh; SDL_FRect src = {0, 0, (float)W, 224}; Uint64 now;
    const uint32_t *g2 = mods_g2_attract_frame(&gw, &gh);
    SDL_RenderClear(ren);
    if (g2 && (pack_scale > 0 || pack_dumping)) {       /* graphics packs: still attract screens by fingerprint */
        static uint32_t last_key, crc_tab[256]; static int still; static SDL_Texture *tex_ap; static int aw, ah;
        uint32_t c = 0xFFFFFFFFu; const uint8_t *img; long i;
        if (!crc_tab[1]) { uint32_t k, v; int b; for (k = 0; k < 256; k++) { v = k; for (b = 0; b < 8; b++) v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1; crc_tab[k] = v; } }
        for (i = 0; i < (long)gw * gh; i++) {
            uint32_t p = g2[i] & 0xFFFFFF;
            c = crc_tab[(c ^ p) & 255] ^ (c >> 8); c = crc_tab[(c ^ (p >> 8)) & 255] ^ (c >> 8); c = crc_tab[(c ^ (p >> 16)) & 255] ^ (c >> 8);
        }
        c = ~c;
        still = c == last_key ? still + 1 : 0; last_key = c;
        if (pack_dumping && still == 30) pack_dump_attract(c, gw, gh, g2);   /* half a second unchanged: a still screen */
        if (pack_scale > 0 && (img = pack_get(PACK_ATTRACT, c, gw, gh))) {
            int sw = gw * pack_scale, sh = gh * pack_scale;
            if (!tex_ap || aw != sw || ah != sh) {
                if (tex_ap) SDL_DestroyTexture(tex_ap);
                tex_ap = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING, sw, sh); aw = sw; ah = sh;
                if (tex_ap) SDL_SetTextureScaleMode(tex_ap, SDL_SCALEMODE_NEAREST);
            }
            if (tex_ap) { SDL_FRect d = picture_rect(gw, gh); SDL_UpdateTexture(tex_ap, NULL, img, sw * 4); SDL_RenderTexture(ren, tex_ap, NULL, &d); g2 = NULL; goto presented; }
        }
    }
    if (g2) {                                            /* the arcade picture at its own size, same window area */
        if (!tex_g2) {
            tex_g2 = SDL_CreateTexture(ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, gw, gh);
            if (tex_g2) SDL_SetTextureScaleMode(tex_g2, SDL_SCALEMODE_NEAREST);
        }
        if (tex_g2) { SDL_FRect d = picture_rect(gw, gh); SDL_UpdateTexture(tex_g2, NULL, g2, gw * 4); SDL_RenderTexture(ren, tex_g2, NULL, &d); }
    } else if ((pack_scale > 0 && fb_hd) || (zoom_on && zout)) {   /* a graphics pack or ZOOM: its own resolution */
        static SDL_Texture *tex_hd; static int tw, th;
        const uint32_t *pic = zoom_on ? zout : fb_hd; int pw2 = zoom_on ? zo_w : hd_w, ph2 = zoom_on ? zo_h : hd_h;
        SDL_FRect d = picture_rect(zoom_on ? zo_pw : W, 224);
        if (!tex_hd || tw != pw2 || th != ph2) {
            if (tex_hd) SDL_DestroyTexture(tex_hd);
            tex_hd = SDL_CreateTexture(ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, pw2, ph2); tw = pw2; th = ph2;
            if (tex_hd) SDL_SetTextureScaleMode(tex_hd, SDL_SCALEMODE_NEAREST);
        }
        if (tex_hd) { SDL_UpdateTexture(tex_hd, NULL, pic, pw2 * 4); SDL_RenderTexture(ren, tex_hd, NULL, &d); }
    } else {
        SDL_FRect d = picture_rect(W, 224);
        SDL_UpdateTexture(tex, NULL, fb, sizeof fb[0]);
        SDL_RenderTexture(ren, tex, &src, &d);
    }
presented:
    {   /* frame log (launcher Tools "Log frame times" -> frame_log.txt; test aid G4FRAMELOG=1 -> stderr), per 120 frames:
           pictures loaded, the game's own work (frame start -> here), reading input, SDL_RenderPresent, the frame rate, the
           sound queue and its run-outs (skips), focus (2026-12-08: "slowed when not in focus ... audio ... skips") */
        static int flog = -1; static Uint64 t_frame, t_last, sum_w, sum_p, max_w; static int cnt, said_pre;
        Uint64 t0 = SDL_GetPerformanceCounter(), t1;
        if (flog < 0) { extern int pack_timing; if (!frame_log_f && getenv("G4FRAMELOG")) frame_log_f = stderr; flog = frame_log_f != NULL; pack_timing = flog; }
        if (getenv("G4WINSHOT")) {                      /* test aid: G4WINSHOT=f1,f2,.. -- the WINDOW's picture at those frames
                                                           (win_NNNNN.ppm in --out): what the player sees, not the saved frame */
            const char *q = getenv("G4WINSHOT"); long want;
            while (q && *q) { want = atol(q); if (want == frame_no) {
                    SDL_Surface *su = SDL_RenderReadPixels(ren, NULL);
                    SDL_Surface *cv = su ? SDL_ConvertSurface(su, SDL_PIXELFORMAT_RGB24) : NULL;
                    char fn[1200]; FILE *wf; int yy;
                    snprintf(fn, sizeof fn, "%s/win_%05ld.ppm", outdir, frame_no);
                    if (cv && (wf = fopen(fn, "wb"))) { fprintf(wf, "P6 %d %d 255\n", cv->w, cv->h);
                        for (yy = 0; yy < cv->h; yy++) fwrite((uint8_t *)cv->pixels + (size_t)yy * cv->pitch, 3, (size_t)cv->w, wf); fclose(wf); }
                    if (cv) SDL_DestroySurface(cv); if (su) SDL_DestroySurface(su); }
                q = strchr(q, ','); if (q) q++; }
        }
        SDL_RenderPresent(ren);
        t1 = SDL_GetPerformanceCounter();
        if (flog && t_frame) {
            Uint64 w = t0 - t_frame; sum_w += w; sum_p += t1 - t0; if (w > max_w) max_w = w;
            if (++cnt == 120) {
                double sec = (double)(t1 - t_last) / perf_hz;
                extern double pack_load_ms; extern std::atomic<int> pack_load_n; extern std::atomic<unsigned> pack_preload_done_ms;
                if (!said_pre && pack_preload_done_ms) { said_pre = 1; fprintf(frame_log_f, "pack pictures all loaded %u ms after the start\n", (unsigned)pack_preload_done_ms); }
                fprintf(frame_log_f, "f%ld: %.1f fps, work %.2f ms (max %.2f), input %.2f ms (max %.2f), present %.2f ms, pack loads %d (%.1f ms), "
                        "sound queue %d ms, sound ran out %d, %s\n", frame_no, cnt / sec,
                        sum_w * 1000.0 / perf_hz / cnt, max_w * 1000.0 / perf_hz, input_ms_sum / cnt, input_ms_max, sum_p * 1000.0 / perf_hz / cnt,
                        (int)pack_load_n, pack_load_ms, adev && dev_rate ? (int)(SDL_GetAudioStreamQueued(adev) / 4 * 1000L / dev_rate) : -1, audio_dry,
                        (SDL_GetWindowFlags(win) & SDL_WINDOW_INPUT_FOCUS) ? "focused" : "not focused");
                fflush(frame_log_f);
                cnt = 0; sum_w = sum_p = max_w = 0; t_last = t1; pack_load_ms = 0; pack_load_n = 0; input_ms_sum = input_ms_max = 0; audio_dry = 0;
            }
        } else if (flog) t_last = t1;
        /* wait for the next frame time: sleep most of it, then spin the last ~2 ms */
        next_frame += (Uint64)((double)perf_hz / FRAME_HZ);
        now = SDL_GetPerformanceCounter();
        if (now > next_frame + perf_hz / 10) next_frame = now;          /* far behind (stall): don't race */
        while ((now = SDL_GetPerformanceCounter()) < next_frame) {
            Uint64 left_ms = (next_frame - now) * 1000 / perf_hz;
            if (left_ms > 2) SDL_Delay((Uint32)(left_ms - 2));
        }
        t_frame = SDL_GetPerformanceCounter();
    }
}
#else
static void net_wait_events(void) {}
static void window_title(void) {}
static int no_sound;
static void audio_play(const int16_t *s, int n) { (void)s; (void)n; }
static void window_open(void) { fprintf(stderr, "built without SDL (-DG4_SDL)\n"); exit(1); }
static void window_input(void) {}
static void window_present(void) {}
#endif


/* ------------------------------------------------------------------ arcade colours (extra) */
/* Floors and walls in the arcade game's own colours, at full 24-bit precision. The shades come
   from arcade_colours.txt (made by arcade_colours.py from the arcade ROMs: per Gauntlet 4 Arcade
   record, 3 floor and 3 wall shades, dark to light). Gauntlet 4 puts a level's floor in CRAM
   0x35-0x37 (table ($42D6) by header byte 8/9 high nibbles), its walls in 0x25-0x27 (table
   ($42D2), low nibbles) and the walls one step darker in 0x15-0x17 (0x1DFE6, 0x202B8). An entry
   is shown in the arcade colour only while it holds Gauntlet 4's own colour for the level, so
   fades and other screens are untouched. Only the picture changes: online play is unaffected. */
static struct { uint32_t rec; uint8_t c[18]; } ac[512]; static int n_ac, arcade_colours;

static void arcade_colours_load(const char *path)
{
    FILE *f = fopen(path, "r"); char line[256];
    if (!f) return;
    while (fgets(line, sizeof line, f) && n_ac < 512) {
        unsigned rec, v[18]; int k;
        if (line[0] == '#') continue;
        if (sscanf(line, "%x %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u", &rec,
                   &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8],
                   &v[9], &v[10], &v[11], &v[12], &v[13], &v[14], &v[15], &v[16], &v[17]) != 19) continue;
        ac[n_ac].rec = rec;
        for (k = 0; k < 18; k++) ac[n_ac].c[k] = (uint8_t)v[k];
        n_ac++;
    }
    fclose(f);
    if (n_ac) fprintf(stderr, "arcade colours: %d levels from %s\n", n_ac, path);
}

static uint16_t md_darker(uint16_t c)                 /* 0x202B8 with -1: each channel one step down */
{
    int r = ((c >> 1) & 7) - 1, g = ((c >> 5) & 7) - 1, b = ((c >> 9) & 7) - 1;
    if (r < 0) r = 0; if (g < 0) g = 0; if (b < 0) b = 0;
    return (uint16_t)(r << 1 | g << 5 | b << 9);
}
static int md_lum(uint16_t c) { return 2 * ((c >> 1) & 7) + 4 * ((c >> 5) & 7) + ((c >> 9) & 7); }

/* three slots get three shades: the slots' own colours ranked dark to light */
static void ac_assign(const int slot[3], const uint16_t want[3], const uint8_t *shade, int darker)
{
    int order[3] = {0, 1, 2}, i, j;
    for (i = 0; i < 3; i++) for (j = i + 1; j < 3; j++)
        if (md_lum(want[order[j]]) < md_lum(want[order[i]])) { int t = order[i]; order[i] = order[j]; order[j] = t; }
    for (i = 0; i < 3; i++) {
        int s = slot[order[i]], k, c[3];
        if (vdp.cram[s] != want[order[i]]) continue;            /* fading or another screen */
        for (k = 0; k < 3; k++) { c[k] = shade[3 * i + k] - (darker ? 36 : 0); if (c[k] < 0) c[k] = 0; }
        ovr_rgb[s] = (uint32_t)(c[0] << 16 | c[1] << 8 | c[2]);
        ovr_mask |= 1ull << s;
    }
}

/* GAUNTLET III in arcade colours: the Atari 8-bit's own (its record header byte 2 = 0x80 | hue, g2levels.cpp):
   walls in that hue at brightness 4, 8 and 14 (0x29EB), the floor black (here three near-black greys so its
   pattern still shows). The colour itself from the Atari's NTSC scheme: hue 1-15 round the colour wheel in
   steps of 360/15 degrees, brightness 0-14 (our approximation, not a copied palette). */
static void atari_rgb(int hue, int lum, uint8_t out[3])
{
    double y = 0.08 + 0.92 * lum / 14.0, i = 0, q = 0, r, g, b;
    if (hue) { double a = ((hue - 1) * 24.0 - 58.0) * 3.14159265 / 180.0; i = 0.22 * cos(a); q = 0.22 * sin(a); }
    r = y + 0.956 * i + 0.621 * q; g = y - 0.272 * i - 0.647 * q; b = y - 1.106 * i + 1.703 * q;
    out[0] = (uint8_t)(r < 0 ? 0 : r > 1 ? 255 : r * 255); out[1] = (uint8_t)(g < 0 ? 0 : g > 1 ? 255 : g * 255);
    out[2] = (uint8_t)(b < 0 ? 0 : b > 1 ? 255 : b * 255);
}
static void arcade_colours_frame(void)
{
    uint32_t rec, ft, wt; uint8_t b8, b9; int i, j;
    static const int floor_s[3] = {0x35, 0x36, 0x37}, wall_s[3] = {0x25, 0x26, 0x27}, dark_s[3] = {0x15, 0x16, 0x17};
    uint16_t fw[3], ww[3], dw[3];
    ovr_mask = 0;
    static uint8_t a8[18];
    const uint8_t *shades;
    if (!mods_enabled || !arcade_colours || !n_ac) return;
    rec = rd32(0xFFE75C);
    if (mods_atari_colours()) {                         /* Deeper Dungeons: the Atari's colours */
        int hue = rd8(rec + 2) & 15;
        if (!(rd8(rec + 2) & 0x80)) return;
        for (j = 0; j < 3; j++) { a8[3 * j] = a8[3 * j + 1] = a8[3 * j + 2] = (uint8_t)(14 + 12 * j); }
        atari_rgb(hue, 4, a8 + 9); atari_rgb(hue, 8, a8 + 12); atari_rgb(hue, 14, a8 + 15);
        shades = a8;
    } else {
        for (i = 0; i < n_ac && ac[i].rec != rec; i++) {}
        if (i == n_ac) return;
        shades = ac[i].c;
    }
    b8 = rd8(rec + 8); b9 = rd8(rec + 9);
    ft = rd32(0x42D6) + (uint32_t)(b8 >> 4) * 128 + (uint32_t)(b9 >> 4) * 8;
    wt = rd32(0x42D2) + (uint32_t)(b8 & 15) * 128 + (uint32_t)(b9 & 15) * 8;
    for (j = 0; j < 3; j++) {
        fw[j] = (uint16_t)(rd16(ft + 2u * (uint32_t)j) & 0x0EEE);
        ww[j] = (uint16_t)(rd16(wt + 2u * (uint32_t)j) & 0x0EEE);
        dw[j] = md_darker(ww[j]);
    }
    if (getenv("G4ACLOG")) { static uint32_t last; if (rec != last) { last = rec;   /* test aid: this maze's colour inputs */
        fprintf(stderr, "ac rec %06X b2 %02X b8 %02X b9 %02X floor %03X %03X %03X wall %03X %03X %03X cram floor %03X %03X %03X\n", rec, rd8(rec + 2), b8, b9,
            fw[0], fw[1], fw[2], ww[0], ww[1], ww[2], vdp.cram[0x35], vdp.cram[0x36], vdp.cram[0x37]); } }
    if (!(mods_atari_colours() && !(fw[0] | fw[1] | fw[2])))   /* (Deeper Dungeons: a floor black on the Mega Drive stays
                                                           black -- its tiles are then not meant to be seen; user 2026-12-01:
                                                           "DD 111 has some mangled floor tiles under the Arcade colors") */
        ac_assign(floor_s, fw, shades, 0);
    ac_assign(wall_s, ww, shades + 9, 0);
    ac_assign(dark_s, dw, shades + 9, 1);
}

/* ------------------------------------------------------------------ pause menu (extra) */
/* While the game is paused (pause flag $FFE81E; the pause loop is 0x1FB80), a menu under
   the PAUSE box: RESUME / EXIT TO MENU. The menu takes the buttons; the game sees none,
   except what a choice sends it:
     RESUME        Start for one frame -- the game's own unpause
     EXIT TO MENU  (after ARE YOU SURE? -> YES) A+B+C, then A+B+C+Start -- the game's own quit (0x1FC38: Start with A, B
                   and C held ends the game, play_level 0xA1E, back to the title)
   It runs on the combined buttons of every player after the online exchange, so every copy
   steps it the same way. Quest mode's pause opens its map screen instead: not there. */
static int pm_active, pm_cursor, pm_step, pm_choice, pm_confirm, pm_yes; static uint8_t pm_prev;   /* pm_confirm: EXIT TO MENU asks
                                            ARE YOU SURE? first (user 2026-11-30: too easy to quit by accident); pm_yes = YES lit */
long pause_end_frame = -1000;            /* (the frame the pause loop last ended: g4mods' Battle pause) */
int in_pause_loop;                        /* 0x1FB80 is running (the flag alone is also set
                                            elsewhere, e.g. by Start in Record's name entry) */
static void (*orig_pause_loop)(M68K *);
int zoom_quit_hold;                       /* quit from the pause menu / CAMP: the game shows the maze ~20 frames more
                                            without playing it before the screen goes black -- the zoomed view stays
                                            (user 2026-12-02: it flashed back to the standard zoom); g4mods.cpp reads it */
static void pause_loop(M68K *c)
{
    in_pause_loop++; orig_pause_loop(c); in_pause_loop--; pause_end_frame = frame_no;
    if (mods_take_camp_quit()) c->z = 1;                /* Z = 1: quit */
    if (c->z) { zoom_quit_hold = 1; mods_quest_quit(c); }
}

static int pause_menu_applies(void)
{
    uint16_t mode = rd16(0xFFE838);
    if (!mods_enabled || !in_pause_loop || !rd8(0xFFE81E)) return 0;
    if (mode == 1 || (mode == 2 && rd16(0xFFE966) == 2)) return 0;   /* these show a map */
    return 1;
}

/* RESUME, [COLOURS when arcade_colours.txt was found,] MUSIC, SONGS (the music set, left / right), EFFECTS, VOICE
   (volumes 0-10, left / right; saved to launcher.cfg), EXIT TO MENU */
enum { PM_RESUME, PM_COLOURS, PM_MUSIC, PM_SFX, PM_VOICE, PM_EXIT, PM_MSET, PM_EDITOR, PM_ZOOM, PM_WALLS };
static int pm_list[12];
static int ed_quit_pending, ed_start_hold; /* MAZE EDITOR's SAVE + EXIT: Start held to pause, then the pause loop's exit */
static int pm_items(void)
{
    int n = 0;
    pm_list[n++] = PM_RESUME;
    if (mods_editor_mode()) pm_list[n++] = PM_EDITOR;  /* (MAZE EDITOR's test play: back to editing) */
    if (n_ac) pm_list[n++] = PM_COLOURS;
    if (mods_g2_walls_here(frame_no)) pm_list[n++] = PM_WALLS;   /* (16-bit Gauntlet II walls: only where they are drawn) */
    pm_list[n++] = PM_MUSIC; pm_list[n++] = PM_MSET; pm_list[n++] = PM_SFX; pm_list[n++] = PM_VOICE;
    if (mods_zoom_menu(NULL) > 0) pm_list[n++] = PM_ZOOM;   /* (a zoom level owned; offline: user 2026-12-15) */
    pm_list[n++] = PM_EXIT;
    return n;
}
static void pm_volume(int kind, int d)
{
    int *v = kind == PM_MUSIC ? &audio_vol_music : kind == PM_SFX ? &audio_vol_sfx : &audio_vol_voice;
    *v += d; if (*v < 0) *v = 0; if (*v > 10) *v = 10;
    launch_save_volumes(launch_base, audio_vol_music, audio_vol_sfx, audio_vol_voice);
}

void host_volume_step(int kind, int d) { pm_volume(kind == 0 ? PM_MUSIC : kind == 1 ? PM_SFX : PM_VOICE, d); }
/* MUSIC SETS (user 2026-12-09, g4music.h): the pause menu's SONGS line and CAMP > Options step through them; the
   choice is saved to launcher.cfg (music_set=) and the tune playing starts again from the new set */
static const char *music_base(void) { const char *b = mods_music_base(); return b && b[0] ? b : launch_base; }
void host_music_set_step(int d)
{
    static char sets[64][128]; int n = music_sets(music_base(), sets, 64), cur = 0, k;
    if (n <= 0) return;
    for (k = 0; k < n; k++) if (!strcmp(mods_music_set_get(), sets[k])) cur = k;
    mods_music_set(sets[(cur + d + n) % n]);
    launch_save_music_set(launch_base, mods_music_set_get());
}
void host_music_set_name(char *out, int width)          /* the set's name for the game's font, at most width letters */
{
    const char *l = music_set_label(mods_music_set_get()); int i;
    for (i = 0; l[i] && i < width; i++) out[i] = (l[i] > 32 && l[i] < 127) ? (char)toupper((unsigned char)l[i]) : ' ';   /* (capitals:
                                                           the play font's lowercase is other pictures) */
    out[i] = 0;
}

static uint8_t pm_inject;                 /* menu press for the heroes' button bytes (P_ bits) */
static void pause_menu_input(void)
{
    uint8_t all = (uint8_t)(held[0] | held[1] | held[2] | held[3]), pressed, send = 0;
    int i;
    if (mods_editor_quit_take()) ed_quit_pending = 1;
    if (!pause_menu_applies()) { pm_active = 0; if (ed_quit_pending && !in_pause_loop && !ed_start_hold) ed_start_hold = 8; return; }
    if (!pm_active) { pm_active = 1; pm_cursor = 0; pm_step = 0; pm_confirm = 0; pm_prev = all; }
    if (ed_quit_pending) { ed_quit_pending = 0; pm_choice = 1; pm_step = 1; pm_confirm = 0; }   /* (straight to the exit) */
    pressed = (uint8_t)(all & ~pm_prev);
    pm_prev = all;
    if (pm_step == 0 && pm_confirm) {                    /* ARE YOU SURE?  NO / YES (NO lit first) */
        if (pressed & (P_LEFT | P_RIGHT | P_UP | P_DOWN)) pm_yes ^= 1;
        if (pressed & P_B) pm_confirm = 0;
        else if (pressed & (P_START | P_A | P_C)) {
            pm_confirm = 0;
            if (pm_yes) { pm_choice = 1; pm_step = 1; }
        }
    }
    else if (pm_step == 0) {
        int n = pm_items();
        if (pressed & P_UP) pm_cursor = (pm_cursor + n - 1) % n;
        if (pressed & P_DOWN) pm_cursor = (pm_cursor + 1) % n;
        {   int kind = pm_list[pm_cursor];
            if (kind >= PM_MUSIC && kind <= PM_VOICE) {
                if (pressed & P_LEFT) pm_volume(kind, -1);
                if (pressed & P_RIGHT) pm_volume(kind, +1);
            }
            else if (kind == PM_ZOOM) {
                if (pressed & P_LEFT) mods_zoom_step(-1);
                if (pressed & P_RIGHT) mods_zoom_step(+1);
            }
            else if (kind == PM_MSET) {
                if (pressed & P_LEFT) host_music_set_step(-1);
                if (pressed & (P_RIGHT | P_A | P_C)) host_music_set_step(+1);
            }
            else if (pressed & (P_START | P_A | P_C)) {
                if (kind == PM_COLOURS) arcade_colours ^= 1;                           /* colours: stay */
                else if (kind == PM_WALLS) { mods_walls16 ^= 1; launch_save_walls16(launch_base, mods_walls16); }
                else if (kind == PM_EXIT) { pm_confirm = 1; pm_yes = 0; }
                else if (kind == PM_EDITOR) { mods_editor_resume(); pm_choice = 0; pm_step = 1; }
                else { pm_choice = 0; pm_step = 1; }
            }
        }
    }
    if (pm_step > 0) {
        if (pm_choice == 0) { send = P_START; pm_step = 0; pm_active = 0; }         /* resume */
        else if (pm_step == 1) { send = P_A | P_B | P_C; pm_step = 2; }             /* exit */
        else { send = P_A | P_B | P_C | P_START; pm_step = 0; pm_active = 0; }
    }
    for (i = 0; i < 4; i++) held[i] = 0;                 /* the controllers stay quiet while the menu is up */
    pm_inject = send;                                    /* ... and the menu's press goes straight to the
                                                            heroes (after the VBlank, see host_wait_vblank) */
}

/* text in the game's font (tile table 0x321CE, 0x323CE in play: ROM words per character;
   letters in colour 2 on 1), drawn in fixed colours: the level palettes vary */
static void pm_text(int x, int y, const char *s, uint32_t colour)
{
    uint32_t table = rd8(0xFFE798) ? 0x323CE : 0x321CE;
    for (; *s; s++, x += 8) {
        uint16_t tile = (uint16_t)(rd16(table + 2u * (uint8_t)*s) & 0x7FF);
        int r, k, bg = vdp.vram[tile * 32u + 31] & 15;  /* the font's background colour (1): its last pixel */
        for (r = 0; r < 8; r++)
            for (k = 0; k < 8; k++) {
                uint32_t a = tile * 32u + (uint32_t)r * 4u + (uint32_t)k / 2u;
                int px = (k & 1) ? (vdp.vram[a] & 15) : (vdp.vram[a] >> 4);
                if (px != bg && y + r < 224 && x + k < 320) fb[y + r][x + k] = colour;
            }
    }
}

static void logo_edit(int kind);
static void hub_labels(void);
static void pause_menu_draw(void)
{
    char item[10][32]; int n = pm_items(), h = 6 + 12 * n;
    int x, y, i, cx = 108, top = 112 - h / 2 + 30;
    if (!pm_active || pm_step) return;
    for (i = 0; i < n; i++) {
        int k = pm_list[i], v = k == PM_MUSIC ? audio_vol_music : k == PM_SFX ? audio_vol_sfx : audio_vol_voice;
        const char *lab = k == PM_MUSIC ? "MUSIC" : k == PM_SFX ? "EFFECTS" : "VOICE";
        if (k == PM_MSET) { char nm[16]; host_music_set_name(nm, 12); snprintf(item[i], sizeof item[i], i == pm_cursor ? "SONGS < %s >" : "SONGS   %s  ", nm); }
        else if (k == PM_RESUME) snprintf(item[i], sizeof item[i], "RESUME");
        else if (k == PM_EXIT) snprintf(item[i], sizeof item[i], "EXIT TO MENU");
        else if (k == PM_EDITOR) snprintf(item[i], sizeof item[i], "BACK TO EDITOR");
        else if (k == PM_ZOOM) { char z[8]; int t = 0; mods_zoom_menu(&t); mods_zoom_label(z, sizeof z, t);
            snprintf(item[i], sizeof item[i], i == pm_cursor ? "ZOOM    < %4s >" : "ZOOM      %4s  ", z); }
        else if (k == PM_COLOURS) snprintf(item[i], sizeof item[i], "%s", arcade_colours ? "COLOURS: ARCADE" : "COLOURS: MEGA DRIVE");
        else if (k == PM_WALLS) snprintf(item[i], sizeof item[i], "%s", mods_walls16 ? "WALLS: 16-BIT" : "WALLS: ARCADE");
        else snprintf(item[i], sizeof item[i], i == pm_cursor ? "%-7s < %2d >" : "%-7s   %2d  ", lab, v);
    }
    if (pm_confirm) {                                    /* ARE YOU SURE?  NO  YES */
        h = 30; top = 112 - h / 2 + 30;
        for (y = top; y < top + h; y++)
            for (x = cx - 84; x < cx + 84; x++) fb[y][x] = (y == top || y == top + h - 1 || x == cx - 84 || x == cx + 83) ? 0xFFFFFF : 0;
        pm_text(cx - 52, top + 5, "ARE YOU SURE?", 0xFFFFFF);
        pm_text(cx - 36, top + 17, "NO", pm_yes ? 0xB0B0B0 : 0xFFE040);
        pm_text(cx + 12, top + 17, "YES", pm_yes ? 0xFFE040 : 0xB0B0B0);
        pm_text(pm_yes ? cx : cx - 48, top + 17, ">", 0xFFE040);
        return;
    }
    for (y = top; y < top + h; y++)                      /* (200 wide: the SONGS line holds a set's name) */
        for (x = cx - 100; x < cx + 100; x++) fb[y][x] = (y == top || y == top + h - 1 || x == cx - 100 || x == cx + 99) ? 0xFFFFFF : 0;
    for (i = 0; i < n; i++) {
        int w = (int)strlen(item[i]) * 8;
        pm_text(cx - w / 2, top + 6 + 12 * i, item[i], i == pm_cursor ? 0xFFE040 : 0xB0B0B0);
        if (i == pm_cursor) pm_text(cx - w / 2 - 12, top + 6 + 12 * i, ">", 0xFFE040);
    }
}

/* Quest CAMP "Options" page (g4mods.cpp camp_opt_*): the game draws the page; the volumes are this
   computer's own settings, so their numbers are drawn here, over the game's picture (column 13). */
static void camp_opt_draw(void)
{
    int p, i;
    for (p = 0; p < 4; p++) {
        if (!camp_opt_shown[p]) continue;
        for (i = 0; i < 3; i++) {
            char v[4]; int n = i == 0 ? audio_vol_music : i == 1 ? audio_vol_sfx : audio_vol_voice;
            snprintf(v, sizeof v, "%2d", n);
            pm_text(13 * 8, (5 * p + 6 + i) * 8, v, 0xFFFFFF);
        }
        {   char nm[16]; host_music_set_name(nm, 10);        /* the music set, under SONGS */
            pm_text(16 * 8, (5 * p + 7) * 8, nm, 0xFFFFFF); }
        {   int t = 0; char z[8];                            /* the zoom, beside ZOOM (g4mods.cpp camp_opt_page) */
            if (mods_zoom_menu(&t) > 0) { mods_zoom_label(z, sizeof z, t); pm_text(21 * 8, (5 * p + 8) * 8, z, 0xFFFFFF); } }
    }
}

/* ------------------------------------------------------------------ frame */
static int shots[64], nshots;
static struct { int button, from, to, player; } presses[1024]; static int npresses;
static long max_frames = 600;

/* Graphics packs: the frame at the pack's resolution. A pixel from a background tile that the pack
   replaces (and that no menu or message was drawn over: fb == fb_base) takes the pack picture's
   pixel; everything else is the game's pixel, enlarged. With --dump-tiles each tile seen is saved. */
static uint32_t slot_key[2048 * 4]; static long slot_key_frame[2048 * 4];
static uint8_t slot_lab[2048][16];                      /* palette packs: shape-colour number -> the tile's colour number */
/* Floors and walls: Gauntlet 4 copies them from the cartridge through a 16-entry recolouring table (0x1FF64, hooked
   below), often merging colours (a wall's top becomes one flat colour: no shape to know it by). So each VRAM slot it
   fills remembers its cartridge tile and table; a palette pack picture keyed by the CARTRIDGE tile (CRC32 of its 32
   bytes + byte 0x5A) holds the cartridge's colour numbers, which go through that table, then the palette. */
static uint32_t fsrc[2048]; static uint8_t ftab[2048][16], fsrc_plain[2048];   /* fsrc_plain: copied by the plain copier (as is) */
static uint8_t slot_shade[2048][16];                     /* per colour number: brightness x 128 (128 = as is), see tile_key */
static uint8_t slot_shaded[2048];
static uint8_t slot_hero[2048];                          /* the tile's picture is a per-frame hero picture (game colour numbers) */
static uint8_t slot_flip[2048];                          /* palette packs: the picture is of the tile mirrored (1) / upside
                                                           down (2) -- packs need not hold the mirrored shapes too */                        /* slot_shade applies (a wall tile from the cartridge) */
/* HERO FRAMES (user 2026-12-06, HERO VIEWER: black squares, jagged / dislocated pixels in the XBLA heroes): one tile
   shape can sit in several hero frames, and the arcade drew it differently in each, so a picture per SHAPE can't fit
   them all. The VBlank copies each hero's frame from the cartridge ($52 -> VRAM $58, 9 tiles; through the colour table
   0x1B2DE while $63 is set: the hit flash) -- hero_src_hook remembers the source of each tile, and a pack picture keyed
   by that cartridge ADDRESS (hero_key) is used first: make_hd_pack.py (hero_frames.py) makes them from the tile's own
   arcade frame. The hero viewer (g4mods) reports its frames the same way (host_hero_src). */
static uint32_t hsrc[2048]; static uint8_t hrec[2048];  /* per VRAM tile: cartridge address of the hero (or thief) tile copied there */
void host_hero_src(int tile, uint32_t addr, int recolour)
{
    int k;
    for (k = 0; k < 9; k++) if (tile + k >= 0 && tile + k < 2048) { hsrc[tile + k] = addr ? addr + 32u * (uint32_t)k : 0; hrec[tile + k] = (uint8_t)(recolour != 0); }
}
void host_plain_src(int tile, uint32_t addr, int n)    /* g4mods' viewer: tiles copied as is from the cartridge (as 0x1FF12) */
{
    int i, k;
    for (i = 0; i < n; i++) { int t = (tile + i) & 0x7FF; fsrc[t] = addr + 32u * (uint32_t)i; fsrc_plain[t] = 1; hsrc[t] = 0;
        for (k = 0; k < 16; k++) ftab[t][k] = (uint8_t)k; }
}
static uint32_t hero_key(uint32_t addr)
{
    uint8_t b[32] = {'H', 'E', 'R', 'O', (uint8_t)(addr >> 24), (uint8_t)(addr >> 16), (uint8_t)(addr >> 8), (uint8_t)addr};
    return pack_key(b, 0x48);
}
static uint32_t tile_key(uint16_t ent)               /* a tile's fingerprint, at most once a frame */
{
    int slot = ent & 0x7FF, pal = (ent >> 13) & 3, k = slot * 4 + pal;
    if (slot_key_frame[k] != frame_no + 1) {
        slot_shaded[slot] = 0; slot_flip[slot] = 0; slot_hero[slot] = 0;
        /* (MONSTERS too, user 2026-12-07: the XBLA monster faults -- a monster tile loaded by the plain copier 0x1FF12,
           still as copied, or the thief's streamed frame: a picture keyed by its cartridge address, as the heroes') */
        uint32_t haddr = hsrc[slot] ? hsrc[slot] : (fsrc[slot] && fsrc_plain[slot] && slot >= 0x80) ? fsrc[slot] : 0;
        if (pack_palette && !pack_dumping && haddr && haddr < 0x400000 && !getenv("G4NOHEROKEY")) {
            const uint8_t *src = g4_mem + haddr; int i, ok = 1, rec = hsrc[slot] ? hrec[slot] : 0;
            for (i = 0; i < 32 && ok; i++) ok = vdp.vram[slot * 32 + i] == (rec ? g4_mem[0x1B2DE + src[i]] : src[i]);
            if (!ok && !hsrc[slot]) haddr = 0;
            if (ok) {
                uint32_t hk = hero_key(haddr);
                if (pack_has(hk)) {
                    int v;                                 /* labels = the game's own colour numbers (through the hit
                                                              flash's table while it is on) */
                    for (v = 0; v < 16; v++) slot_lab[slot][v] = (uint8_t)(rec ? g4_mem[0x1B2DE + (v << 4 | v)] & 15 : v);
                    slot_key[k] = hk; slot_key_frame[k] = frame_no + 1; slot_hero[slot] = 1;
                    return hk;
                }
            }
        }
        if (pack_palette && !pack_dumping && fsrc[slot]) {   /* a floor / wall tile from the cartridge, still as copied */
            int i, ok = 1; const uint8_t *src = g4_mem + fsrc[slot];
            for (i = 0; i < 32 && ok; i++) ok = vdp.vram[slot * 32 + i] == (uint8_t)(ftab[slot][src[i] >> 4] << 4 | ftab[slot][src[i] & 15]);
            if (ok) {
                uint32_t sk = pack_key(src, 0x5A);
                if (pack_get(PACK_TILE, sk, 8, 8)) {
                    int v, w;
                    memcpy(slot_lab[slot], ftab[slot], 16);
                    /* walls (cartridge tiles 432 on from 0x4AD56): where the level's table merges several of the
                       arcade's shades into one colour, spread them from light to dark around that colour, so the HD
                       stone texture shows (user 2026-11-30: "bring texture back") */
                    slot_shaded[slot] = fsrc[slot] >= 0x4AD56 + 432 * 32 && fsrc[slot] < 0x4AD56 + 672 * 32;
                    for (v = 0; v < 16; v++) {
                        int n = 0, r = 0;
                        for (w = 1; w < 16; w++) if (ftab[slot][w] == ftab[slot][v]) { if (w < v) r++; n++; }
                        /* lightest x1.25 .. darkest x0.75 across the merged group; lower numbers lighter (Gauntlet 4's
                           own tables: on level 1 the lowest source numbers make the light top, higher ones the edges) */
                        slot_shade[slot][v] = (uint8_t)(v && n > 1 ? 160 - 64 * r / (n - 1) : 128);
                    }
                    slot_key[k] = sk; slot_key_frame[k] = frame_no + 1;
                    return sk;
                }
            } else fsrc[slot] = 0;                         /* the slot now holds something else */
        }
        if (pack_palette && !pack_dumping) {           /* palette packs: by SHAPE (colours renumbered by first appearance) */
            uint8_t sh[32], m[16], n; int i, b, f;
            for (f = 0; f < 4; f++) {                    /* as is; else its mirrored / upside-down shapes */
                n = 0; memset(m, 0xFF, sizeof m);
                for (i = 0; i < 64; i++) {
                    int y = i >> 3, x = i & 7, j = ((f & 2) ? 7 - y : y) * 8 + ((f & 1) ? 7 - x : x);
                    b = (vdp.vram[slot * 32 + j / 2] >> (j & 1 ? 0 : 4)) & 15;
                    if (m[b] == 0xFF) { m[b] = n; slot_lab[slot][n] = (uint8_t)b; n++; }
                    if (i & 1) sh[i / 2] |= m[b]; else sh[i / 2] = (uint8_t)(m[b] << 4);
                }
                slot_key[k] = pack_key(sh, 0); slot_flip[slot] = (uint8_t)f;
                if (pack_has(slot_key[k])) break;
            }
            if (f == 4) {                                /* none: back to the shape as is (not in the pack) */
                n = 0; memset(m, 0xFF, sizeof m);
                for (i = 0; i < 64; i++) {
                    b = (vdp.vram[slot * 32 + i / 2] >> (i & 1 ? 0 : 4)) & 15;
                    if (m[b] == 0xFF) { m[b] = n; slot_lab[slot][n] = (uint8_t)b; n++; }
                    if (i & 1) sh[i / 2] |= m[b]; else sh[i / 2] = (uint8_t)(m[b] << 4);
                }
                slot_key[k] = pack_key(sh, 0); slot_flip[slot] = 0;
            }
        } else slot_key[k] = pack_key(&vdp.vram[slot * 32], pal);
        slot_key_frame[k] = frame_no + 1;
    }
    return slot_key[k];
}
/* Colours of replaced pictures follow the game's palette: per CRAM entry a "normal" colour (ref) is
   kept; when the game dims, brightens or pulses an entry, a pack pixel drawn over that entry changes
   by the same amount (dimming: x cur/ref; brightening: towards white). A brighter colour or a big jump
   (a new palette, not a fade step) becomes the new normal at once, a dimmer one after 20 steady
   frames. Entries 64-67 = each palette line on average (for pack pixels where the original was
   see-through). */
static uint32_t pal_ref[68], pal_cur[68]; static uint8_t pal_steady[64], pal_moved[68]; static int pal_init;
static int lum(uint32_t c) { return (int)((c >> 16) & 255) * 3 + (int)((c >> 8) & 255) * 6 + (int)(c & 255); }
static void pal_track(void)
{
    int i, l, ch;
    for (i = 0; i < 64; i++) {
        uint32_t cur = ((ovr_mask >> i) & 1) ? ovr_rgb[i] : rgb(vdp.cram[i]);
        if (!pal_init) { pal_ref[i] = cur; pal_steady[i] = 0; }
        else if (cur == pal_cur[i]) { if (pal_steady[i] < 255) pal_steady[i]++; if (pal_steady[i] >= 20) pal_ref[i] = cur; }
        else {
            int big = 0;
            for (ch = 0; ch < 24; ch += 8) { int d = (int)((cur >> ch) & 255) - (int)((pal_cur[i] >> ch) & 255); if (d > 40 || d < -40) big = 1; }
            pal_steady[i] = 0;
            if (big || lum(cur) >= lum(pal_ref[i])) pal_ref[i] = cur;
        }
        pal_cur[i] = cur; pal_moved[i] = cur != pal_ref[i];
    }
    for (l = 0; l < 4; l++) {
        unsigned sr[3] = {0, 0, 0}, sc[3] = {0, 0, 0};
        for (i = 1; i < 16; i++) for (ch = 0; ch < 3; ch++) { sr[ch] += (pal_ref[l * 16 + i] >> (16 - 8 * ch)) & 255; sc[ch] += (pal_cur[l * 16 + i] >> (16 - 8 * ch)) & 255; }
        pal_ref[64 + l] = (sr[0] / 15) << 16 | (sr[1] / 15) << 8 | sr[2] / 15;
        pal_cur[64 + l] = (sc[0] / 15) << 16 | (sc[1] / 15) << 8 | sc[2] / 15;
        pal_moved[64 + l] = pal_ref[64 + l] != pal_cur[64 + l];
    }
    pal_init = 1;
}
static uint32_t pal_follow(uint32_t p, int idx)
{
    uint32_t out = 0; int ch;
    if (!pal_moved[idx]) return p;
    for (ch = 16; ch >= 0; ch -= 8) {
        int v = (p >> ch) & 255, r = (pal_ref[idx] >> ch) & 255, c = (pal_cur[idx] >> ch) & 255;
        if (c <= r) v = r ? v * c / r : v;
        else v = v + (255 - v) * (c - r) / (255 - r);
        out |= (uint32_t)v << ch;
    }
    return out;
}
static int pix_entry(uint16_t ent, int lx, int ly)     /* the CRAM entry the original pixel used */
{
    int ci = tile_px(ent, lx, ly);
    return ci ? ((ent >> 13) & 3) * 16 + ci : 64 + ((ent >> 13) & 3);
}
static int hero_skin_fix(int slot)                       /* (pal_px_skin) the hero in this slot is a Valkyrie or Wizard */
{
    extern int16_t g4_hero_class_tab[4];
    int cls = g4_hero_class_tab[slot & 3];
    return cls >= 0 && ((cls & 3) == 1 || (cls & 3) == 2);
}
/* a replaced hero drawn in its player's colour (as hero_recolour does for the game's own): pack pixels
   close in hue to the hero's own colour take the player's hue at the same brightness */
static int hero_pack_recolour(int slot, uint32_t p, uint32_t *out, int src, int exact)   /* src: the original pixel's CRAM
                                                           entry (pix_entry), -1 = unknown; exact: src is the PACK pixel's own
                                                           colour (a per-frame hero picture): team colours recoloured, nothing else */
{
    extern int16_t g4_hero_class_tab[4];
    static const uint16_t team[4] = {1u << 11, 1u << 6 | 1u << 7 | 1u << 8, 1u << 5 | 1u << 4, 1u << 9 | 1u << 10};   /* as hero_recolour */
    static const int main_ci[4] = {11, 7, 5, 9};            /* Warrior red, Valkyrie blue, Wizard yellow, Elf green */
    int alt[3], own = mods_hero_colour(slot, alt), ccls = g4_hero_class_tab[slot] >= 0 ? g4_hero_class_tab[slot] & 3 : slot;   /* (HERO
                                                           COLOURS: as hero_recolour) */
    int team_px = src < 0 || (src < 64 && (g4_hero_class_tab[slot] >= 0 || own) && ((team[ccls] >> (src & 15)) & 1));
    if (exact) {                                         /* (user 2026-12-06: red Valkyrie with a blue shield, red Wizard
                                                           with a beige robe -- the HD drawing's finer team colours over
                                                           the game's outline pixels) */
        int v;
        static const int hue_x[4][3] = {{7, 1, 1}, {3, 5, 7}, {7, 7, 3}, {2, 7, 2}};
        const int *h3 = own ? alt : hue_x[slot];
        if ((!own && ccls == slot) || !team_px || src < 0) return 0;
        v = (p >> 16) & 255; if (((p >> 8) & 255) > (uint32_t)v) v = (p >> 8) & 255; if ((p & 255) > (uint32_t)v) v = p & 255;
        *out = (uint32_t)((h3[0] * v / 7) << 16 | (h3[1] * v / 7) << 8 | (h3[2] * v / 7));
        return 1;
    }
    if (!team_px && ccls == 0)
        return 0;                                        /* the Warrior: only where the game's own pixel is the team
                                                           colour -- by hue alone, skin and hair near red turned blue
                                                           too (user 2026-12-01: "the Blue Warrior had blue skin and
                                                           blue hair"). The others' green/blue/yellow are far from skin,
                                                           and the pack's finer picture has team-coloured pixels over
                                                           the game's outline/skin ones (user 2026-12-02: Red Elf with
                                                           green left on the cap and tunic): those go by hue, closer. */
    static const int hue[4][3] = {{7, 1, 1}, {3, 5, 7}, {7, 7, 3}, {2, 7, 2}};
    int cls = ccls, i, h[2], v, mn, d;
    uint32_t c[2];
    const int *h3 = own ? alt : hue[slot];
    if (!own && cls == slot) return 0;
    c[0] = p; c[1] = rgb(vdp.cram[main_ci[cls & 3]]);
    for (i = 0; i < 2; i++) {                                /* hue in degrees; -1 = too grey */
        int r = (c[i] >> 16) & 255, g = (c[i] >> 8) & 255, b = c[i] & 255, mx = r > g ? r : g, hh;
        if (b > mx) mx = b;
        mn = r < g ? r : g; if (b < mn) mn = b;
        if (mx == 0 || (mx - mn) * 4 < mx) { h[i] = -1; continue; }
        if (mx == r) hh = 60 * (g - b) / (mx - mn); else if (mx == g) hh = 120 + 60 * (b - r) / (mx - mn); else hh = 240 + 60 * (r - g) / (mx - mn);
        h[i] = (hh + 360) % 360;
    }
    if (h[0] < 0 || h[1] < 0) return 0;
    d = h[0] - h[1]; if (d < 0) d = -d; if (d > 180) d = 360 - d;
    if (d > (team_px ? 40 : 20)) return 0;
    v = (p >> 16) & 255; if (((p >> 8) & 255) > (uint32_t)v) v = (p >> 8) & 255; if ((p & 255) > (uint32_t)v) v = p & 255;
    *out = (uint32_t)((h3[0] * v / 7) << 16 | (h3[1] * v / 7) << 8 | (h3[2] * v / 7));
    return 1;
}
/* HERO COLOURS on the panel (user 2026-12-17: "should include the player name on the status panel. If black, or a dark
   enough color that would blend in with the black status bar, there should be a white outline around the text"): the
   player's name row (window row 5p+5; Arcade col 32, Quest col 30+) right of the play area: its coloured (not grey)
   pixels take the shop colour at their own brightness; a dark colour (brightness < 96 at full) gets a white ring
   round the letters on the black. buf = w x h pixels at scale sc (1 = the game's picture, else the pack's). Display only. */
static int panel_shown(void);
static void name_paint(uint32_t *buf, int w, int h, int sc)
{
    int p;
    if (!panel_shown() || (vdp.reg[17] & 0x9F) != 0x9B) return;   /* (the panel: 27 cells of play area on the left) */
    for (p = 0; p < 4; p++) {
        int alt[3], k = mods_hero_colour(p, alt), y0 = (5 * p + 5) * 8 * sc, y1 = y0 + (getenv("G4NAMEONLY") ? 8 : 40) * sc, x0 = 216 * sc, x, y, dark, ring;
        static uint8_t *nm; static size_t nm_n;
        size_t need = (size_t)(y1 - y0 + 2 * sc + 2) * (size_t)(w - x0);
        if (!k || y1 > h || x0 >= w) continue;
        dark = (alt[0] * 3 + alt[1] * 6 + alt[2]) * 36 / 10 < 96;
        if (nm_n < need) { free(nm); nm = (uint8_t *)calloc(need, 1); nm_n = nm ? need : 0; if (!nm) return; }
        memset(nm, 0, need);
        for (y = y0; y < y1; y++) for (x = x0; x < w; x++) {
            uint32_t c = buf[(size_t)y * w + x]; int r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255, mx = r > g ? r : g, mn = r < g ? r : g;
            if (b > mx) mx = b; if (b < mn) mn = b;
            if (mx < 40 || (mx - mn) * 4 < mx) continue;      /* black or grey: not the name's colour */
            buf[(size_t)y * w + x] = (uint32_t)((alt[0] * mx / 7) << 16 | (alt[1] * mx / 7) << 8 | (alt[2] * mx / 7));
            nm[(size_t)(y - y0 + sc + 1) * (w - x0) + (x - x0)] = (uint8_t)(mx > 255 ? 255 : mx);
        }
        if (!dark) continue;
        ring = sc > 1 ? sc / 2 : 1;                      /* (one game pixel = sc pack pixels: a ring half a game pixel wide) */
        {   int style = getenv("G4OUTLINE") ? atoi(getenv("G4OUTLINE")) : sc > 1 ? 0 : 1;   /* 0 a ring round each letter
                                                           (packs: their letters have room), 1 a white plate (the game's font:
                                                           1-pixel gaps -- user's choice pending, see CLAUDE.md (153)), 2 the
                                                           word's contour (tried: messy); test aid G4OUTLINE=n */
            if (style == 2) {                            /* the WORD's contour: above each column's top letter pixel, below its
                                                           bottom one, and beside the word's ends -- the game's font has
                                                           1-pixel gaps, so a ring round each letter filled them */
                int lx = -1, rx = -1;
                for (x = x0; x < w; x++) {
                    int top = -1, bot = -1;
                    for (y = y0; y < y1; y++) if (nm[(size_t)(y - y0 + sc + 1) * (w - x0) + (x - x0)]) { if (top < 0) top = y; bot = y; }
                    if (top < 0) continue;
                    if (lx < 0) lx = x; rx = x;
                    for (int t = 1; t <= ring; t++) {
                        uint8_t v = nm[(size_t)(top - y0 + sc + 1) * (w - x0) + (x - x0)];
                        if (top - t >= 0) buf[(size_t)(top - t) * w + x] = (uint32_t)(v << 16 | v << 8 | v);
                        v = nm[(size_t)(bot - y0 + sc + 1) * (w - x0) + (x - x0)];
                        if (bot + t < h) buf[(size_t)(bot + t) * w + x] = (uint32_t)(v << 16 | v << 8 | v);
                    }
                }
                if (lx >= 0) for (y = y0; y < y1; y++) for (int t = 1; t <= ring; t++) {
                    uint8_t v = nm[(size_t)(y - y0 + sc + 1) * (w - x0) + (lx - x0)];
                    if (v && lx - t >= x0) buf[(size_t)y * w + lx - t] = (uint32_t)(v << 16 | v << 8 | v);
                    v = nm[(size_t)(y - y0 + sc + 1) * (w - x0) + (rx - x0)];
                    if (v && rx + t < w) buf[(size_t)y * w + rx + t] = (uint32_t)(v << 16 | v << 8 | v);
                }
                continue;
            }
            if (style == 1) {                            /* a white plate behind the word (its gaps white) */
                for (y = y0 - ring; y < y1 + ring; y++) { if (y < 0 || y >= h) continue;
                    for (x = x0; x < w; x++) { int dx, dy, best = 0;
                        if (y >= y0 && y < y1 && nm[(size_t)(y - y0 + sc + 1) * (w - x0) + (x - x0)]) continue;
                        if ((buf[(size_t)y * w + x] & 0xFFFFFF) > 0x101010) continue;
                        for (dy = -ring; dy <= ring; dy++) for (dx = -ring; dx <= ring; dx++) {
                            int yy = y + dy, xx = x + dx; uint8_t v;
                            if (yy < y0 || yy >= y1 || xx < x0 || xx >= w) continue;
                            v = nm[(size_t)(yy - y0 + sc + 1) * (w - x0) + (xx - x0)]; if (v > best) best = v; }
                        if (best) buf[(size_t)y * w + x] = (uint32_t)(best << 16 | best << 8 | best); } }
                continue;
            }
        }
        for (y = y0 - ring; y < y1 + ring; y++) {
            if (y < 0 || y >= h) continue;
            for (x = x0; x < w; x++) {
                int dx, dy, best = 0; uint32_t c = buf[(size_t)y * w + x];
                if (y >= y0 && y < y1 && nm[(size_t)(y - y0 + sc + 1) * (w - x0) + (x - x0)]) continue;   /* a letter pixel */
                if ((c & 0xFFFFFF) > 0x101010) continue;     /* only the black background */
#define NM(yy, xx) ((yy) >= y0 && (yy) < y1 && (xx) >= x0 && (xx) < w ? nm[(size_t)((yy) - y0 + sc + 1) * (w - x0) + ((xx) - x0)] : 0)
                if ((NM(y, x - ring) && NM(y, x + ring)) || (NM(y - ring, x) && NM(y + ring, x))) continue;   /* (a gap between or
                                                           inside letters -- the game's font has 1-pixel gaps: filling them
                                                           made the name a white box -- stays black: only the outer edge) */
                for (dy = -ring; dy <= ring && best < 255; dy++) for (dx = -ring; dx <= ring; dx++) {
                    uint8_t v;
                    if (dx && dy) continue;                  /* (straight neighbours: a thinner ring) */
                    v = NM(y + dy, x + dx);
                    if (v > best) best = v;
                }
#undef NM
                if (best) buf[(size_t)y * w + x] = (uint32_t)(best << 16 | best << 8 | best);   /* white, as bright as the letter */
            }
        }
    }
}
/* a palette-pack pixel that is see-through: the tile's colour 0 (not a shadow) -- the game's sprite colour 0 shows
   what is behind, so no tint or recolour may land on it */
static int pal_clear(const uint8_t *p, uint16_t ent) { return pack_palette && p[2] < 128 && !slot_lab[ent & 0x7FF][((p[0] + 8) / 17) & 15]; }
/* a "palette" pack pixel (pack.txt colours = palette): the shape-colour number -> the tile's own colour number in
   its palette line, now, with the picture's shade; colour 0 = what is behind ("under"); B 255 = a shadow over it */
static uint32_t pal_px_skin(const uint8_t *p, uint16_t ent, uint32_t under, int y, int skin);
static uint32_t pal_px(const uint8_t *p, uint16_t ent, uint32_t under, int y) { return pal_px_skin(p, ent, under, y, 0); }
/* skin = 1: a Valkyrie or Wizard of the pack -- Gauntlet 4 draws their skin in colour 3 (pink-red FC4848, which reads
   as skin at the game's size); the pack's shaded skin in it looked deep red (user 2026-12-06: "Valkyrie and Wizard's
   skin are red, and don't match the Warrior and Elf"), so it takes the Warrior's and Elf's skin, colour 12 */
static uint32_t pal_px_skin(const uint8_t *p, uint16_t ent, uint32_t under, int y, int skin)
{
    int lab = (p[0] + 8) / 17, s = p[1], ch, idx; uint32_t c, out = 0;
    idx = p[2] >= 128 ? 0 : slot_lab[ent & 0x7FF][lab & 15];
    if (skin && idx == 3 && !(ent & 0x6000)) idx = 12;
    if (p[2] < 128 && slot_shaded[ent & 0x7FF]) s = s * slot_shade[ent & 0x7FF][lab & 15] / 128;   /* merged wall shades */
    if (!idx) { c = under; if (p[2] < 128) return c; }
    else c = line_rgb[y][((ent >> 13) & 3) * 16 + idx];   /* the colours this line was drawn with */
    if (s == 128) return c;
    if (!c && s > 128) {                               /* black, a lighter shade: none while the tile's whole palette line is
                                                          black (a fade-out or a blanked screen -- user 2026-12-02: after the
                                                          TENGEN logo the game loads the next screen's tiles under the logo's
                                                          still-shown layout, and the lightened black showed them) */
        const uint32_t *pl = &line_rgb[y][((ent >> 13) & 3) * 16]; int k, lit = 0;
        for (k = 1; k < 16 && !lit; k++) lit = pl[k] != 0;
        if (!lit) return 0;
    }
    for (ch = 16; ch >= 0; ch -= 8) {
        int v = (int)((c >> ch) & 255) * s / 128;
        if (s > 128) v += (s - 128) / 3;               /* lighter: a little towards white too (keeps reds from clipping flat) */
        out |= (uint32_t)(v > 255 ? 255 : v) << ch;
    }
    return out;
}
/* the sprite BEHIND the front one at this pixel (the game's pixel came from it): its pack picture's pixel, else the
   background "c" when that picture is see-through there, else (no picture) the game's pixel */
/* a tile's pack picture, looked up at most once a frame (the pack's list is long; a frame asks for the same few
   hundred tiles over and over) */
static const uint8_t *simg_p[2][2048 * 4]; static long simg_frame[2][2048 * 4];
static const uint8_t *slot_img(uint16_t ent, int kind)
{
    int k = (ent & 0x7FF) * 4 + ((ent >> 13) & 3), i = kind == PACK_SPRITE; uint32_t key = tile_key(ent);
    if (simg_frame[i][k] != frame_no + 1) { simg_p[i][k] = pack_get(kind, key, 8, 8); simg_frame[i][k] = frame_no + 1; }
    return simg_p[i][k];
}
static uint32_t behind_px(int y, int x, int sx, int sy, int s, uint32_t c, uint32_t game)
{
    uint16_t ent = swin_ent[y][x]; const uint8_t *img = slot_img(ent, PACK_SPRITE), *p;
    int ix, iy;
    if (!img) return game;
    ix = (swin_lxy[y][x] & 7) * s + sx; iy = (swin_lxy[y][x] >> 3) * s + sy;
    if (((ent >> 11) ^ slot_flip[ent & 0x7FF]) & 1) ix = 8 * s - 1 - ix;
    if (((ent >> 11) ^ slot_flip[ent & 0x7FF]) & 2) iy = 8 * s - 1 - iy;
    p = img + 4 * (iy * 8 * s + ix);
    if (p[3] < 128 || pal_clear(p, ent)) return c;
    c = pack_palette ? pal_px(p, ent, c, y) : pal_follow((uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2], pix_entry(ent, swin_lxy[y][x] & 7, swin_lxy[y][x] >> 3));
    {   int lv = gen_level(ent);                         /* (as the front sprite gets them: a generator's level shade -- user
                                                           2026-12-07: generators under a lobber's grenade showed bright --
                                                           and the super sorcerer's tint) */
        if (lv) c = gen_shade(c, lv);
        else if (!(!(ent & 0x6000) && (ent & 0x7FF) < 52) && swin_t[y][x]) c = maroon(c); }
    if (!(ent & 0x6000) && (ent & 0x7FF) < 52) {        /* a hero behind another sprite's square: still in its player's
                                                           colour (user 2026-12-12: a red Wizard turned yellow beside the
                                                           Valkyrie) */
        int t = ent & 0x7FF, hs = t < 36 ? t / 9 : (t - 36) / 4; uint32_t rc;
        int ex = pack_palette && slot_hero[t] && p[2] < 128;
        int src = ex ? ((ent >> 13) & 3) * 16 + slot_lab[t][((p[0] + 8) / 17) & 15] : pix_entry(ent, swin_lxy[y][x] & 7, swin_lxy[y][x] >> 3);
        if (hero_pack_recolour(hs, c, &rc, src, ex)) c = rc;
    }
    return c;
}
/* a screen rectangle (w x h from the top-left, as just rendered) at the pack's scale into dst (dw pixels a row) at
   (ox, oy); in_pass: a ZOOM pass (nothing is drawn on top of it) */
static uint32_t wall_px(const uint8_t *p, const uint32_t *pal)   /* a wall pixel in colour numbers + shade */
{
    uint32_t c = pal[((p[0] + 8) / 17) & 15], out = 0; int s = p[1], ch;
    if (s == 128) return c;
    for (ch = 16; ch >= 0; ch -= 8) {
        int v = (int)((c >> ch) & 255) * s / 128;
        if (s > 128) v += (s - 128) / 3;
        out |= (uint32_t)(v > 255 ? 255 : v) << ch;
    }
    return out;
}
static void pack_compose(uint32_t *dst, int dw, int ox, int oy, int x0, int y0, int w, int h, int in_pass, int ds)
{
    uint32_t wall_pal[16]; int wall_ok = mods_wall_colours(wall_pal);                                                        /* (only the part from x0, y0 on: the rest is left as it is;
                                                           ds: the output's scale, at most the pack's -- a zoomed-out view
                                                           needs no more detail than it shows) */
    int s = pack_scale > 0 ? pack_scale : 1, x, y, sx, sy, dx, dy, sxt[8], syt[8];
    if (ds < 1 || ds > s) ds = s;
    for (dx = 0; dx < ds && dx < 8; dx++) sxt[dx] = ds == s ? dx : (2 * dx + 1) * s / (2 * ds);   /* picture pixel per output pixel */
    memcpy(syt, sxt, sizeof syt);
    for (y = y0; y < h; y++) for (x = x0; x < w; x++) {
        const uint8_t *timg = NULL, *pimg = NULL, *simg = NULL; uint16_t tent = 0, sent = 0;
        int pw = 8, ph = 8, psc = 256, tidx = 0, sidx = 0, hslot = -1, tint = 0, glv = 0, won = spr_won[y][x], wall = 0;
        uint32_t game = fb[y][x]; int over = !in_pass && (game != fb_base[y][x] || fb_over[y][x]);
        if (!over) {                  /* nothing (menu, message) drawn on top of it */
            if (pinfo_has[y][x] == PI_PLANE) {
                tent = pinfo_ent[y][x]; timg = slot_img(tent, PACK_TILE);
                if (timg) tidx = pix_entry(tent, pinfo_lx[y][x], pinfo_ly[y][x]);
            }
            if (pic_id1[y][x] && mods_pic_size(pic_id1[y][x] - 1, &pw, &ph)) { pimg = pack_pic_anim(pic_id1[y][x] - 1u, pw, ph, frame_no); psc = pic_sc8[y][x] * 2; }
            if (pic_id1[y][x] >= 181 && pic_id1[y][x] <= 186 && wall_ok) {   /* a Gauntlet II wall (styles 0-5): the pack's
                                                           sheet in colour numbers (palette packs), else ours enlarged */
                if (!pimg) { pimg = mods_wall_sheet_up(pic_id1[y][x] - 1, s); wall = pimg != NULL; }
                else wall = pack_palette;
            }
            if (scov_has[y][x]) {
                sent = scov_ent[y][x]; simg = slot_img(sent, PACK_SPRITE);
                if (simg) {
                    int t = sent & 0x7FF;
                    sidx = pix_entry(sent, scov_lxy[y][x] & 7, scov_lxy[y][x] >> 3);
                    if (!(sent & 0x6000) && t < 52) hslot = t < 36 ? t / 9 : (t - 36) / 4;
                    else tint = scov_t[y][x];
                    glv = gen_level(sent);
                }
            }
        }
        for (dy = 0; dy < ds; dy++) for (dx = 0; dx < ds; dx++) {
            uint32_t c, bg; const uint8_t *p;
            sx = sxt[dx]; sy = syt[dy];
            if (over) { dst[(oy + y * ds + dy) * (size_t)dw + ox + x * ds + dx] = game; continue; }
            bg = fb_plane[y][x];
            if (timg) {                                /* the background tile */
                int ix = pinfo_lx[y][x] * s + sx, iy = pinfo_ly[y][x] * s + sy;
                if (((tent >> 11) ^ slot_flip[tent & 0x7FF]) & 1) ix = 8 * s - 1 - ix;
                if (((tent >> 11) ^ slot_flip[tent & 0x7FF]) & 2) iy = 8 * s - 1 - iy;
                p = timg + 4 * (iy * 8 * s + ix);
                if (p[3] >= 128) bg = pack_palette ? pal_px(p, tent, bg, y) : pal_follow((uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2], tidx);
            }
            c = bg;
            if (pimg) {                                /* a Gauntlet II picture or shape: all of its box */
                p = pimg + 4 * ((pic_ly[y][x] * s + sy) * pw * s + pic_lx[y][x] * s + sx);
                if (wall) c = mods_shade_rgb(p[3] >= 128 && p[2] < 128 ? wall_px(p, wall_pal) : wall_pal[0], psc);   /* (psc: the
                                                           16-bit walls' shading) */   /* (see-through or a
                                                           shadow: the wall's colour 0, as the game draws it) */
                else if (p[3] >= 128) c = psc == 255 || psc == 256 ? ((uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2])
                                                : mods_shade_rgb((uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2], psc);
            } else if (ovl_px[y][x]) c = ovl_px[y][x] & 0xFFFFFF;   /* the port's own drawing */
            if (simg) {                                /* a replaced sprite: all of its square */
                int ix = (scov_lxy[y][x] & 7) * s + sx, iy = (scov_lxy[y][x] >> 3) * s + sy;
                if (((sent >> 11) ^ slot_flip[sent & 0x7FF]) & 1) ix = 8 * s - 1 - ix;
                if (((sent >> 11) ^ slot_flip[sent & 0x7FF]) & 2) iy = 8 * s - 1 - iy;
                p = simg + 4 * (iy * 8 * s + ix);
                if (p[3] >= 128 && !pal_clear(p, sent)) {
                    uint32_t rc;
                    c = pack_palette ? pal_px_skin(p, sent, c, y, hslot >= 0 && hero_skin_fix(hslot)) : pal_follow((uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2], sidx);
                    if (hslot >= 0) {
                        int ex = pack_palette && slot_hero[sent & 0x7FF] && p[2] < 128;
                        int src = ex ? ((sent >> 13) & 3) * 16 + slot_lab[sent & 0x7FF][((p[0] + 8) / 17) & 15] : sidx;
                        if (hero_pack_recolour(hslot, c, &rc, src, ex)) c = rc;
                    }
                    if (tint) c = maroon(c);
                    if (glv) c = gen_shade(c, glv);
                } else if (won && sidx >= 64) c = behind_px(y, x, sx, sy, s, c, game);   /* see-through here and in the front sprite: a sprite behind it */
            } else if (won) c = behind_px(y, x, sx, sy, s, c, game);   /* the game's own sprite pixel (or, behind a sprite the
                                                           pack leaves alone, the replaced sprite it came from) */
            dst[(oy + y * ds + dy) * (size_t)dw + ox + x * ds + dx] = c;
        }
    }
}
/* pack_compose on several cores (SDL build): first every picture the rectangle needs is looked up here, on this thread
   (tile_key, slot_img and the pack's loading write their caches), so the helpers only read; each takes a band of rows */
static void pack_prewarm(int x0, int y0, int w, int h)
{
    int x, y, pw, ph;
    for (y = y0; y < h; y++) {                         /* (a tile spans 8 pixels: each run of one entry is looked up once --
                                                           2026-12-08, this loop alone took 3.4 ms of the whole-maze zoom) */
        int lt = -1, ls = -1, lw = -1, lp = -1;
        for (x = x0; x < w; x++) {
            if (pinfo_has[y][x] == PI_PLANE && pinfo_ent[y][x] != lt) { lt = pinfo_ent[y][x]; slot_img((uint16_t)lt, PACK_TILE); }
            if (scov_has[y][x] && scov_ent[y][x] != ls) { ls = scov_ent[y][x]; slot_img((uint16_t)ls, PACK_SPRITE); }
            if (spr_won[y][x] && swin_ent[y][x] != lw) { lw = swin_ent[y][x]; slot_img((uint16_t)lw, PACK_SPRITE); }
            if (pic_id1[y][x] && pic_id1[y][x] != lp && mods_pic_size(pic_id1[y][x] - 1, &pw, &ph)) { lp = pic_id1[y][x]; pack_pic_anim(pic_id1[y][x] - 1u, pw, ph, frame_no); }
        }
    }
}
#ifdef G4_SDL
typedef struct { uint32_t *dst; int dw, ox, oy, x0, y0, w, h, in_pass, ds, kind; } cjob_t;   /* kind 1: zoom lines */
#define CW_MAX 15                                        /* helpers: g4mods keeps per-thread state for 16 (pxc[16]) */
static SDL_Semaphore *cw_go[CW_MAX], *cw_done; static cjob_t cw_job[CW_MAX]; static int cw_n = -1;
static void zoom_lines(uint32_t *dst, int dw, int ox, int oy, int y0, int y1, int w, int slot);
static void zoom_pic_rows(int y0, int y1);
static int SDLCALL cw_main(void *arg)
{
    cjob_t *j = &cw_job[(int)(intptr_t)arg];
    for (;;) {
        SDL_WaitSemaphore(cw_go[j - cw_job]);
        if (j->kind == 1) zoom_lines(j->dst, j->dw, j->ox, j->oy, j->y0, j->h, j->w, (int)(j - cw_job) + 1);
        else if (j->kind == 2) zoom_pic_rows(j->y0, j->h);
        else pack_compose(j->dst, j->dw, j->ox, j->oy, j->x0, j->y0, j->w, j->h, j->in_pass, j->ds);
        SDL_SignalSemaphore(cw_done);
    }
    return 0;
}
static void cw_init(void)
{
    if (cw_n < 0) {                                      /* helpers: one per core but this one, at most 8 (G4THREADS=n: up to
                                                           CW_MAX) */
        int i, n = SDL_GetNumLogicalCPUCores() - 1;
        if (n > 8) n = 8;                                /* (measured 2026-12-08: no gain past 4-8 helpers, 16 a bit slower) */
        if (getenv("G4THREADS")) n = atoi(getenv("G4THREADS")) - 1;
        if (n > CW_MAX) n = CW_MAX;
        cw_n = 0;
        if (n > 0 && (cw_done = SDL_CreateSemaphore(0)))
            for (i = 0; i < n; i++) {
                if (!(cw_go[i] = SDL_CreateSemaphore(0)) || !SDL_CreateThread(cw_main, "compose", (void *)(intptr_t)i)) break;
                cw_n = i + 1;
            }
    }
}
#endif
/* ZOOM pass lines y0..y1-1 (w pixels) rendered and copied into dst (dw a row) at (ox, oy + y); several threads at once
   (user 2026-12-01: Gauntlet II mazes zoomed out were "slow and scratchy" -- only the pack's compose was threaded) */
static void zoom_lines(uint32_t *dst, int dw, int ox, int oy, int y0, int y1, int w, int slot)
{
    int y, x;
    for (y = y0; y < y1; y++) {
        render_line(y, slot);
        for (x = 0; x < w; x++) dst[(size_t)(oy + y) * dw + ox + x] = fb[y][x];
    }
}
static void zoom_lines_mt(uint32_t *dst, int dw, int ox, int oy, int h, int w)
{
#ifdef G4_SDL
    cw_init();
    if (cw_n > 0 && h >= 16) {
        int parts = cw_n + 1, i, a = 0;
        for (i = 0; i < cw_n; i++) {
            int b = h * (i + 1) / parts;
            cjob_t j = { dst, dw, ox, oy, 0, a, w, b, 1, 1, 1 };
            cw_job[i] = j; a = b;
            SDL_SignalSemaphore(cw_go[i]);
        }
        zoom_lines(dst, dw, ox, oy, a, h, w, 0);
        for (i = 0; i < cw_n; i++) SDL_WaitSemaphore(cw_done);
        return;
    }
#endif
    zoom_lines(dst, dw, ox, oy, 0, h, w, 0);
}
static uint32_t *zview; static int zv_w, zv_h; static double zprof_r, zprof_c, zprof_p, zprof_w;   /* (G4PROF: wall-clock ms) */
static double wall_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }          /* the wider view of the play area (zoom_frame) */
static struct { int *zxt, pwx, pk, vh, vw, zs, s, pwv, pw; uint32_t *zhd;
    int np, nx, ny; struct { int x0, y0, w, h, mx0, my0, fp; int *cm; } pane[4]; } zp;   /* + PLAYER CAMERAS: the views */   /* zoom_frame's picture, for the rows */
static void zoom_pic_rows(int y0, int y1)               /* the play area of rows y0..y1-1 of zout: the view, or what is
                                                           drawn over it (centred) */
{
    int y, x;
    for (y = y0; y < y1; y++) {
        int fy = y / zp.s, fx0 = (zp.pwv - zp.pw) / 2;
        uint32_t *o = zout + (size_t)y * zo_w;
        const uint32_t *zr = zp.pk ? zp.zhd + (size_t)((long)y * zp.vh * zp.zs / (224 * zp.s)) * zp.vw * zp.zs
                                   : zview + (size_t)((long)y * zp.vh / (224 * zp.s)) * zp.vw;
        if (zp.np) {                                     /* PLAYER CAMERAS: each view, cut from the whole maze */
            int p, W = 512 * zp.zs, lw = zp.s > 1 ? zp.s / 2 + 1 : 1;
            for (x = 0; x < zp.pwx; x++) o[x] = 0;
            for (p = 0; p < zp.np; p++) {
                int v = y - zp.pane[p].y0, my, u;
                const uint32_t *row;
                if (v < 0 || v >= zp.pane[p].h) continue;
                my = zp.pane[p].my0 + (int)((long)v * zp.pane[p].fp * zp.zs / (1000L * zp.s)); if (my >= W) my -= W;
                row = zp.pk ? zp.zhd + (size_t)my * W : zview + (size_t)my * 512;
                for (u = 0; u < zp.pane[p].w; u++) { int mx = zp.pane[p].mx0 + zp.pane[p].cm[u]; if (mx >= W) mx -= W; o[zp.pane[p].x0 + u] = row[mx]; }
            }
            if (zp.ny > 1 && y >= 224 * zp.s / 2 - lw && y < 224 * zp.s / 2 + lw) for (x = 0; x < zp.pwx; x++) o[x] = 0x505060;   /* the dividers */
            else if (zp.nx > 1) for (x = zp.pwx / 2 - lw; x < zp.pwx / 2 + lw; x++) o[x] = 0x505060;
        } else
        for (x = 0; x < zp.pwx; x++) o[x] = zr[zp.zxt[x]];
        for (x = 0; x < zp.pw; x++) if (fb[fy][x] != fb_base[fy][x] || fb_over[fy][x] || win_opq[fy][x]) {   /* drawn over */
            int k, gx = fx0 + x;
            if (gx < 0 || gx >= zp.pwv) continue;
            for (k = 0; k < zp.s; k++) o[gx * zp.s + k] = zp.pk && win_opq[fy][x] ? fb_hd[(size_t)y * hd_w + x * zp.s + k] : fb[fy][x];
        }
    }
}
static void zoom_pic_mt(int h)
{
#ifdef G4_SDL
    cw_init();
    if (cw_n > 0 && h >= 64) {
        int parts = cw_n + 1, i, a = 0;
        for (i = 0; i < cw_n; i++) {
            int b = h * (i + 1) / parts;
            cjob_t j = { NULL, 0, 0, 0, 0, a, 0, b, 0, 1, 2 };
            cw_job[i] = j; a = b;
            SDL_SignalSemaphore(cw_go[i]);
        }
        zoom_pic_rows(a, h);
        for (i = 0; i < cw_n; i++) SDL_WaitSemaphore(cw_done);
        return;
    }
#endif
    zoom_pic_rows(0, h);
}
static void pack_compose_mt(uint32_t *dst, int dw, int ox, int oy, int x0, int y0, int w, int h, int in_pass, int ds)
{
#ifdef G4_SDL
    cw_init();
    if (cw_n > 0 && h - y0 >= 16) {
        int parts = cw_n + 1, i, a = y0;
        { double q0 = wall_ms(); pack_prewarm(x0, y0, w, h); zprof_w += wall_ms() - q0; }
        for (i = 0; i < cw_n; i++) {
            int b = y0 + (h - y0) * (i + 1) / parts;
            cjob_t j = { dst, dw, ox, oy, x0, a, w, b, in_pass, ds, 0 };
            cw_job[i] = j; a = b;
            SDL_SignalSemaphore(cw_go[i]);
        }
        pack_compose(dst, dw, ox, oy, x0, a, w, h, in_pass, ds);
        for (i = 0; i < cw_n; i++) SDL_WaitSemaphore(cw_done);
        return;
    }
#endif
    pack_compose(dst, dw, ox, oy, x0, y0, w, h, in_pass, ds);
}
static void pack_frame(void)
{
    int W = screen_w(), s = pack_scale > 0 ? pack_scale : 1, x, y, sx, sy, i;
    if (pack_dumping) {
        static uint8_t shp[16][32 * 32 * 4]; static uint8_t shp_dirty[16];   /* shapes 100-115, built from the screen */
        for (y = 0; y < 224; y++) for (x = 0; x < W; x++) {
            int kind = -1, id = pic_id1[y][x] - 1; uint16_t ent = 0; uint32_t prgb[16];
            if (spr_won[y][x] && scov_has[y][x]) { kind = PACK_SPRITE; ent = scov_ent[y][x]; }
            else if (!spr_won[y][x] && pinfo_has[y][x] == PI_PLANE && !ovl_px[y][x]) { kind = PACK_TILE; ent = pinfo_ent[y][x]; }
            if (id >= 100 && id < 116 && !spr_won[y][x] && (ovl_px[y][x] || id == 115)) {
                int w, h; uint8_t *q;
                if (mods_pic_size(id, &w, &h) && pic_lx[y][x] < w && pic_ly[y][x] < h) {
                    uint32_t c = ovl_px[y][x] ? ovl_px[y][x] & 0xFFFFFF : fb_plane[y][x];
                    q = &shp[id - 100][4 * (pic_ly[y][x] * w + pic_lx[y][x])];
                    if (!q[3]) { q[0] = (uint8_t)(c >> 16); q[1] = (uint8_t)(c >> 8); q[2] = (uint8_t)c; q[3] = 255; shp_dirty[id - 100] = 1; }
                }
            }
            if (kind < 0) continue;
            for (i = 0; i < 16; i++) { int ix = ((ent >> 13) & 3) * 16 + i; prgb[i] = ((ovr_mask >> ix) & 1) ? ovr_rgb[ix] : rgb(vdp.cram[ix]); }
            pack_dump_kind(kind, tile_key(ent), &vdp.vram[(ent & 0x7FF) * 32], prgb);
        }
        for (i = 0; i < 16; i++) if (shp_dirty[i]) { int w, h; shp_dirty[i] = 0; if (mods_pic_size(100 + i, &w, &h)) pack_dump_shape(100 + i, w, h, shp[i]); }
    }
    if (pack_scale <= 0) return;
    pal_track();
    if (!fb_hd || hd_w != W * s) { free(fb_hd); hd_w = W * s; hd_h = 224 * s; fb_hd = (uint32_t *)malloc(sizeof *fb_hd * (size_t)(hd_w * hd_h)); }
    if (mods_view_zoom() >= 1000 && W == 320) {         /* zoomed: zoom_frame draws the play area itself and takes from
                                                           here only the panel and the window plane's boxes (hint boxes) */
        int pw = (vdp.reg[17] & 0x80) ? (vdp.reg[17] & 0x1F) * 8 : 320, y0 = -1, y1 = 0;
        if (pw <= 0 || pw > 320) pw = 216;
        for (y = 0; y < 224; y++) for (x = 0; x < pw; x++) if (win_opq[y][x]) { if (y0 < 0) y0 = y; y1 = y + 1; break; }
        pack_compose_mt(fb_hd, hd_w, 0, 0, pw, 0, W, 224, 0, s);
        if (y0 >= 0) pack_compose_mt(fb_hd, hd_w, 0, 0, 0, y0, pw, y1, 0, s);
    } else pack_compose_mt(fb_hd, hd_w, 0, 0, 0, 0, W, 224, 0, s);
    if (getenv("G4PACKLOG") && frame_no % 50 == 0) {   /* test aid: how many shown pixels the pack replaces */
        int pl = 0, hit = 0, sp = 0, shit = 0;
        for (y = 0; y < 224; y++) for (x = 0; x < W; x++) {
            if (pinfo_has[y][x] == PI_PLANE) { pl++; if (pack_get(PACK_TILE, tile_key(pinfo_ent[y][x]), 8, 8)) hit++; }
            if (scov_has[y][x]) { sp++; if (pack_get(PACK_SPRITE, tile_key(scov_ent[y][x]), 8, 8)) shit++; }
        }
        fprintf(stderr, "packlog f%ld plane %d replaced %d, sprite %d replaced %d\n", frame_no, pl, hit, sp, shit);
    }
}
/* The status panel is on screen: its logo's first tile (0x683, as logo_edit finds it) in the window's top rows. Title,
   intro and Quest story screens also set the panel's window layout (reg 17 = 0x9B) but show a picture there (user
   2026-12-01: "bizarre title screen", "the Quest mode intro has a weird visual bug") */
static int panel_shown(void)
{
    uint16_t base = (uint16_t)((vdp.reg[3] & 0x3C) << 10); int r, col;
    if ((vdp.reg[17] & 0x9F) != 0x9B) return 0;
    for (r = 0; r < 6; r++) for (col = 20; col < 40; col++) {
        uint16_t e = (uint16_t)((vdp.vram[(base + (r * 64 + col) * 2) & 0xFFFF] << 8) | vdp.vram[(base + (r * 64 + col) * 2 + 1) & 0xFFFF]);
        if ((e & 0x7FF) == 0x683) return 1;
    }
    return 0;
}
/* MAZE EDITOR (g4mods.cpp ed_loop): the cursor drawn on the zoomed picture (the whole maze), and the mouse turned into
   the cell under it. A map pixel X shows at column ((X - zmx) & 511) * pwv * s / vw of zout (zoom_frame's mapping). */
static int ed_cell_to_out(int cx, int cy, int *x0, int *y0, int *x1, int *y1)
{
    int pwx = zp.pwv * zp.s, X, Y;
    if (!zoom_on || !zout || zp.vw <= 0 || zp.vh <= 0) return 0;
    X = (cx * 16 - (zmx < 0 ? 0 : zmx)) & 511; Y = (cy * 16 - (zmy < 0 ? 0 : zmy)) & 511;
    *x0 = X * pwx / zp.vw; *x1 = (X + 16) * pwx / zp.vw; *y0 = Y * zo_h / zp.vh; *y1 = (Y + 16) * zo_h / zp.vh;
    return *x0 < pwx;
}
static void ed_cursor_draw(void)
{
    int cx, cy, x0, y0, x1, y1, x, y, t, pwx = zp.pwv * zp.s; uint32_t col;
    if (!mods_editor_cursor(&cx, &cy) || !ed_cell_to_out(cx, cy, &x0, &y0, &x1, &y1)) return;
    t = zp.s > 2 ? zp.s / 2 : 1; col = (frame_no / 8) & 1 ? 0xFFFF40 : 0xFFFFFF;
    for (y = y0 - t; y < y1 + t; y++) for (x = x0 - t; x < x1 + t; x++) {
        if (y < 0 || y >= zo_h || x < 0 || x >= pwx) continue;
        if (y >= y0 && y < y1 && x >= x0 && x < x1) continue;
        zout[(size_t)y * zo_w + x] = col;
    }
}
/* Secret walls a little blue, trap walls and their trap tiles a little green (a shade per group) (mods_editor_cell_tint): 30 % of the tint mixed in */
static void ed_tint_draw(void)
{
    int cell, x0, y0, x1, y1, x, y, pwx = zp.pwv * zp.s;
    for (cell = 32; cell < 1024; cell++) {
        int k = mods_editor_cell_tint(cell); uint32_t t;
        if (!k || !ed_cell_to_out(cell & 31, cell >> 5, &x0, &y0, &x1, &y1)) continue;
        {   static const uint32_t tint[5] = {0, 0x3070FF, 0xC0FF30, 0x30FF30, 0x00C0A0};   /* secret blue; trap groups 1-3:
                                                           yellow-green, green, teal */
            t = tint[k < 5 ? k : 4]; }
        for (y = y0; y < y1; y++) for (x = x0; x < x1; x++) {
            uint32_t *p, c; int r, g, b;
            if (y < 0 || y >= zo_h || x < 0 || x >= pwx) continue;
            p = &zout[(size_t)y * zo_w + x]; c = *p;
            r = (int)(((c >> 16) & 255) * 7 + ((t >> 16) & 255) * 3) / 10;
            g = (int)(((c >> 8) & 255) * 7 + ((t >> 8) & 255) * 3) / 10;
            b = (int)((c & 255) * 7 + (t & 255) * 3) / 10;
            *p = (c & 0xFF000000u) | (uint32_t)(r << 16 | g << 8 | b);
        }
    }
}
static int ed_pic_width(void) { return zoom_on && zout ? zo_pw : 0; }
/* PIECE PICKER (g4mods.cpp ed_catalog): every piece's picture, copied from the catalogue maze at the full map's cell size,
   drawn as a grid in the panel (the whole panel column is the editor's). */
static uint32_t *ed_icons; static int ed_isz, ed_icon_n;  /* the pictures, ed_isz x ed_isz each */
static int ed_gx0, ed_gsz, ed_gn = 0;                    /* the grid as last drawn (zout pixels) */
static int ed_ipos[128][2];                              /* each picture's corner (zout pixels) */
static int ed_cell_size(void)
{
    int x0, y0, x1, y1;
    if (!ed_cell_to_out(1, 1, &x0, &y0, &x1, &y1)) return 0;
    return x1 - x0 < y1 - y0 ? x1 - x0 : y1 - y0;
}
static void ed_capture(void)
{
    int n = mods_editor_pieces(), sz = ed_cell_size(), k, x, y;
    if (sz < 4) return;
    free(ed_icons); ed_icons = (uint32_t *)malloc(sizeof *ed_icons * (size_t)(n * sz * sz)); ed_icon_n = 0;
    if (!ed_icons) return;
    for (k = 0; k < n; k++) {
        int big, cell = mods_editor_piece_cell(k, &big), cx = cell & 31, cy = cell >> 5, a0, b0, a1, b1, t0, t1;
        if (big) { ed_cell_to_out(cx, cy - 1, &a0, &b0, &t0, &t1); ed_cell_to_out(cx + 1, cy, &t0, &t1, &a1, &b1); }
        else ed_cell_to_out(cx, cy, &a0, &b0, &a1, &b1);
        if (mods_editor_piece_is_start(k)) {             /* (the start: hero 1, parked on (30,30) for the catalogue -- its
                                                           24 x 24 picture, 4 pixels left of the cell and 8 above) */
            ed_cell_to_out(30, 30, &a0, &b0, &a1, &b1);
            t0 = a1 - a0; a0 -= t0 / 4; a1 += t0 / 4; b0 -= (b1 - b0) / 2;
        }
        for (y = 0; y < sz; y++) for (x = 0; x < sz; x++) {
            int sx = a0 + x * (a1 - a0) / sz, sy = b0 + y * (b1 - b0) / sz;
            ed_icons[((size_t)k * sz + y) * sz + x] = sx >= 0 && sx < zo_w && sy >= 0 && sy < zo_h ? zout[(size_t)sy * zo_w + sx] : 0;
        }
    }
    ed_isz = sz; ed_icon_n = n;
}
static void zo_text(int x, int y, const char *s, uint32_t colour, int k)   /* pm_text, k times as big, into zout */
{
    uint32_t table = rd8(0xFFE798) ? 0x323CE : 0x321CE;
    for (; *s; s++, x += 8 * k) {
        uint16_t tile = (uint16_t)(rd16(table + 2u * (uint8_t)*s) & 0x7FF);
        int r, c2, bg = vdp.vram[tile * 32u + 31] & 15, i, j;
        for (r = 0; r < 8; r++) for (c2 = 0; c2 < 8; c2++) {
            uint32_t a = tile * 32u + (uint32_t)r * 4u + (uint32_t)c2 / 2u;
            int px = (c2 & 1) ? (vdp.vram[a] & 15) : (vdp.vram[a] >> 4);
            if (px == bg) continue;
            for (i = 0; i < k; i++) for (j = 0; j < k; j++) {
                int yy = y + r * k + i, xx = x + c2 * k + j;
                if (yy >= 0 && yy < zo_h && xx >= 0 && xx < zo_w) zout[(size_t)yy * zo_w + xx] = colour;
            }
        }
    }
}
static void ed_panel_draw(void)
{
    char el[32][16]; int n, i, x0, cw, kt, lh, ga = -1, x, y;
    if (!mods_editor_on() || !zoom_on || !zout) return;
    if (mods_editor_catalog_now()) ed_capture();
    if (mods_editor_catalog_busy()) return;
    if (ed_icon_n && ed_cell_size() != ed_isz && ed_cell_size() >= 4) mods_editor_catalog_request();   /* (the layout changed) */
    x0 = zp.pwv * zp.s; cw = zo_w - x0;
    if (cw <= 0) return;
    kt = cw / 104 < zo_h / 224 ? cw / 104 : zo_h / 224; if (kt < 1) kt = 1;
    lh = 9 * kt;
    for (y = 0; y < zo_h; y++) for (x = x0; x < zo_w; x++) zout[(size_t)y * zo_w + x] = 0;
    n = mods_editor_lines(el, 32);
    for (i = 0; i < n; i++) if (el[i][0] == 1) ga = i;
    for (i = 0; i < n; i++) {
        uint32_t col = i == 0 || el[i][0] == '>' ? 0xFFE040 : 0xD0D0D0;
        if (i == ga) continue;
        y = ga < 0 || i < ga ? 4 * kt + i * lh : zo_h - (n - i) * lh - 2 * kt;
        zo_text(x0 + (cw - 104 * kt) / 2, y, el[i], col, kt);
    }
    ed_gn = 0;
    if (ga >= 0 && ed_icon_n) {                          /* the grid: every piece at the map's own size (smaller if it must),
                                                           in groups, each under its name */
        int gy0 = 4 * kt + ga * lh + 2 * kt, gy1 = zo_h - (n - 1 - ga) * lh - 6 * kt, sz = ed_isz, gap, p, cols, sel = mods_editor_piece_now(), k;
        int hk = kt > 1 ? kt - 1 : 1, hh = 9 * hk + 2, h, col, row, yy;   /* (the group names: a size smaller) */
        const char *nm;
        for (;;) {                                       /* (the height: rows of pictures + the names) */
            gap = sz / 5 > 2 ? sz / 5 : 2; p = sz + gap;
            cols = (cw - 4 * kt + gap) / p; if (cols < 1) cols = 1;
            for (h = 0, col = cols, k = 0; k < ed_icon_n; k++) {
                mods_editor_section(k, &nm);
                if (nm) { h += hh + (k ? gap * 2 : 0) + p; col = 0; }
                else if (col == cols) { col = 0; h += p; }
                col++;
            }
            if (h <= gy1 - gy0 || sz <= 4) break;
            sz--;
        }
        ed_gx0 = x0 + (cw - (cols * p - gap)) / 2; ed_gsz = sz; ed_gn = ed_icon_n;
        mods_editor_set_cols(cols);
        for (yy = gy0, row = -1, col = cols, k = 0; k < ed_icon_n && k < 128; k++) {
            int bx, by, t = gap / 2 > 1 ? gap / 2 : 1;
            mods_editor_section(k, &nm);
            if (nm) {                                    /* (a group: its name, then a new row) */
                if (k) yy += p + gap * 2;
                zo_text(ed_gx0, yy, nm, 0x60C0FF, hk); yy += hh; col = 0; row++;
            } else if (col == cols) { col = 0; yy += p; row++; }
            bx = ed_gx0 + col * p; by = yy;
            ed_ipos[k][0] = bx; ed_ipos[k][1] = by;
            mods_editor_set_pos(k, row, col);
            col++;
            for (y = 0; y < sz; y++) for (x = 0; x < sz; x++)
                if (by + y < zo_h && bx + x < zo_w) zout[(size_t)(by + y) * zo_w + bx + x] = ed_icons[((size_t)k * ed_isz + y * ed_isz / sz) * ed_isz + x * ed_isz / sz];
            if (k == sel) {                              /* the chosen piece: a blinking frame */
                uint32_t fc = (frame_no / 8) & 1 ? 0xFFFF40 : 0xFFFFFF;
                for (y = by - t; y < by + sz + t; y++) for (x = bx - t; x < bx + sz + t; x++) {
                    if (y >= by && y < by + sz && x >= bx && x < bx + sz) continue;
                    if (y >= 0 && y < zo_h && x >= x0 && x < zo_w) zout[(size_t)y * zo_w + x] = fc;
                }
            }
        }
    }
}
static int ed_pick_at(float u, float v)
{
    int zx, zy, k;
    if (!ed_gn || !zoom_on || !zout || zo_pw <= 0) return -1;
    zx = (int)(u * zo_w / zo_pw); zy = (int)(v * zo_h / 224);
    for (k = 0; k < ed_gn && k < 128; k++)
        if (zx >= ed_ipos[k][0] && zx < ed_ipos[k][0] + ed_gsz && zy >= ed_ipos[k][1] && zy < ed_ipos[k][1] + ed_gsz) return k;
    return -1;
}
static int ed_pic_to_cell(float u, float v, int *cx, int *cy)   /* game pixels on the picture -> the maze cell */
{
    int X, Y;
    if (!zoom_on || !zout || zp.vw <= 0 || u < 0 || v < 0 || u >= zp.pwv || v >= 224) return 0;
    X = ((int)(u * zp.vw / zp.pwv) + (zmx < 0 ? 0 : zmx)) & 511; Y = ((int)(v * zp.vh / 224) + (zmy < 0 ? 0 : zmy)) & 511;
    *cx = X / 16; *cy = Y / 16; return 1;
}
static int zoom_frame(void)                              /* 1 = fb_hd holds the zoomed frame */
{
    static uint32_t keep[224][320];
    int zs, f = mods_view_zoom(), pw, pwv, vw, vh, ox, oy, y, x, s = 3, W = screen_w(), pk = pack_scale > 0 && fb_hd, ow, compact;
    static uint32_t *zhd; static size_t zhd_n;           /* with a graphics pack: the wider view at the pack's scale */
    int lay = 0, wide;                                   /* lay: the layout only (no wider maze: not playing) */
    if (W != 320) return 0;
    if (zoom_quit_hold) {                                /* after a quit: until the game's own picture is black */
        static long since; int dark = 1;
        if (zoom_quit_hold == 1) { zoom_quit_hold = 2; since = frame_no; }
        for (y = 0; y < 224 && dark; y += 2) for (x = 0; x < 216; x += 2) if (fb[y][x] & 0xFFFFFF) { dark = 0; break; }
        if (dark || mods_played_now() || frame_no - since > 120) { zoom_quit_hold = 0; f = mods_view_zoom(); }
    }
    if (f < 1000) {
        if (mods_layout_zoom() < 1000 || (vdp.reg[17] & 0x9F) != 0x9B) return 0;   /* (the panel: 27 cells on the right) */
        if (!panel_shown()) return 0;                    /* (the title, intros, Quest story: their own picture) */
        lay = 1; f = 1000;
    }
    wide = lay ? mods_layout_wide() : mods_zoom_wide();
    compact = mods_compact();                            /* the compact HD panel: half size, 52 pixels; the view +52 */
    if (pk) s = pack_scale; else if (compact) s = 4;     /* (half-size panel pixels: an even scale) */
    pw = (vdp.reg[17] & 0x80) ? (vdp.reg[17] & 0x1F) * 8 : 320;    /* the play area: left of the panel (in play reg 17 =
                                                           0x9B: 27 cells = 216 pixels) */
    if (pw <= 0 || pw > 320) pw = 216;
    pwv = pw + (compact ? 52 : 0) + (wide ? 78 : 0);   /* widescreen: a 16:9 picture (398 x 224: play area 294 +
                                                           panel); compact panel: the 52 pixels it frees */
    {   int ex = lay ? 0 : mods_zoom_edge(0), ey = lay ? 0 : mods_zoom_edge(1);   /* (a maze closed by its column / row 0:
                                                           the whole-map view takes one more cell to show that wall again) */
        if (!lay && 224 * f / 1000 >= 511) f = (512 + ey) * 1000 / 224 + 1;   /* (whole map: the full height) */
        vw = pwv * f / 1000; vh = 224 * f / 1000;
        if (vw > 512 + ex) vw = 512 + ex;
        if (vh > 512 + ey) vh = 512 + ey;
        if (!lay && mods_pcam()) vw = vh = 512; }         /* PLAYER CAMERAS: the whole maze, the views cut from it */
    if (!zview || zv_w != vw || zv_h != vh) { free(zview); zv_w = vw; zv_h = vh; zview = (uint32_t *)malloc(sizeof *zview * (size_t)(vw * vh)); if (!zview) return 0; }
    if (lay) {                                           /* the game's screen as it is, centred; black at the sides */
        int fx0 = (pwv - pw) / 2;
        zs = pk ? s : 1;
        if (pk && zhd_n < (size_t)vw * zs * vh * zs) { free(zhd); zhd_n = (size_t)vw * zs * vh * zs; if (!(zhd = (uint32_t *)malloc(sizeof *zhd * zhd_n))) { zhd_n = 0; return 0; } }
        for (y = 0; y < vh; y++) for (x = 0; x < vw; x++) zview[y * vw + x] = x >= fx0 && x < fx0 + pw ? fb[y][x - fx0] : 0;
        if (pk) for (y = 0; y < vh * zs; y++) for (x = 0; x < vw * zs; x++)
            zhd[(size_t)y * vw * zs + x] = x >= fx0 * zs && x < (fx0 + pw) * zs ? fb_hd[(size_t)y * hd_w + x - fx0 * zs] : 0;
        goto picture;
    }
    {   static int held_vw, held_vh, held_zs, held_ok;   /* the game held (camp, pause, hint / talk box): its menus may
                                                           load their font over tiles the off-screen maze uses (user
                                                           2026-12-01: letters all over the zoomed maze at CAMP) -- the
                                                           last played frame's view stays, the menu drawn over it */
        int zs2 = pk ? (s * 1000 + f - 1) / f : 1; if (zs2 < 1) zs2 = 1;
        {   static int run; static long last_f;           /* played frames since this view came up (not in a row: a
                                                           dragon's death runs the game only every few frames -- user
                                                           2026-12-08: back to 1x there); frames that never got here (a
                                                           room's title screen) start it again */
            int gap = frame_no != last_f + 1, pl = mods_played_now();
            last_f = frame_no;
            run = gap ? pl : run + pl;
            if (gap) held_ok = 0;                        /* (a picture from before the break is another room's) */
            if (!pl && held_ok && held_vw == vw && held_vh == vh && held_zs == zs2) { zs = zs2; goto picture; }
            /* (none from SETTLED play yet -- a talk box as a room starts, the Orb chamber's: its first frame, the
               off-screen part not drawn yet, held = streaks behind the box): drawn live, zoomed (user: not back to 1x) */
            if (!pl) { held_ok = 0; goto live; }        /* (the live picture overwrites the held one's buffers: a size
                                                           change while held -- the pause menu's ZOOM, OFF -> 5% -> OFF --
                                                           must not show it again at the old size = streaks; user 2026-12-15) */
            held_ok = run >= 30; }
        held_vw = vw; held_vh = vh; held_zs = zs2;
    }
    live:
    {   static uint16_t rec[1500 * 4]; int m = mods_zoom_records(rec, 1500), i, j;   /* every active object's sprite record */
        uint32_t sat = (uint32_t)(vdp.reg[5] & 0x7E) << 9;
        int chain[80], nch = 0, sl = 0;                  /* the table's entries the hardware draws: the link chain from entry 0
                                                           (entries past its end are left-overs -- a mid-frame rewrite of the
                                                           table in crowded scenes leaves old ones there; matching records
                                                           against those dropped whole groups of monsters for a frame) */
        do { chain[nch++] = sl; sl = vdp.vram[sat + (uint32_t)sl * 8 + 3] & 0x7F; } while (sl && sl < 80 && nch < 80);
        n_zextra = 0;                                    /* the zoom passes draw these, in this order (not the table:
                                                           crowded, the HBlank interrupt rewrites it mid-frame, so it held
                                                           only half the sprites -- user: shots "appearing elsewhere") */
        for (i = 0; i < m && n_zextra < 1600; i++) {
            uint8_t *z = zextra[n_zextra++];
            z[0] = (uint8_t)(rec[4 * i] >> 8); z[1] = (uint8_t)rec[4 * i]; z[2] = (uint8_t)(rec[4 * i + 1] >> 8); z[3] = 0;
            z[4] = (uint8_t)(rec[4 * i + 2] >> 8); z[5] = (uint8_t)rec[4 * i + 2]; z[6] = (uint8_t)(rec[4 * i + 3] >> 8); z[7] = (uint8_t)rec[4 * i + 3];
        }
        for (j = 0; j < nch && n_zextra < 1600; j++) {    /* + table entries that are none of them (drawn after) */
            const uint8_t *e = vdp.vram + sat + (uint32_t)chain[j] * 8; int found = 0;
            for (i = 0; i < m && !found; i++)
                if ((uint16_t)(e[4] << 8 | e[5]) == rec[4 * i + 2] && ((e[6] << 8 | e[7]) & 0x1FF) == (rec[4 * i + 3] & 0x1FF)
                    && ((e[0] << 8 | e[1]) & 0x3FF) == (rec[4 * i] & 0x3FF)) found = 1;
            if (!found && ((e[0] << 8 | e[1]) & 0x3FF) < 0x60) found = 1;   /* parked above the screen (y 0: the
                                                           game hides spare pieces there, e.g. the Valkyrie's hair -- zoomed,
                                                           the wrap put them on the map; user: "a clone of the top of the
                                                           Valkyrie's head floating about") */
            if (!found) { uint8_t *z = zextra[n_zextra++]; memcpy(z, e, 8); z[3] = 0;
                if (getenv("G4ZSHOTLOG")) fprintf(stderr, "  unmatched f%ld slot %d y%d x%d size %02X attr %04X\n", frame_no, chain[j],
                    ((e[0] << 8 | e[1]) & 0x3FF), ((e[6] << 8 | e[7]) & 0x1FF), e[2], e[4] << 8 | e[5]); }
        }
        {   static int zl = -1; if (zl < 0) zl = getenv("G4ZSPRLOG") != NULL;   /* test aid: sprite counts when zoomed */
            if (zl) {
                fprintf(stderr, "zspr f%ld act %d rec %d extra %d chain %d lists %d/%d crowd %d\n", frame_no, (int16_t)rd16(0xFFAF14) + 1, m, n_zextra, nch,
                    rd16(0xFFEB74), rd16(0xFFEB76), g4_mem[0xFFEB5D]);
                if (getenv("G4ZSHOTLOG")) { int k, cmx = (int16_t)rd16(0xFFE740), cmy = (int16_t)rd16(0xFFE742);   /* the 24 shot slots */
                    for (k = 0; k < 24; k++) { uint32_t o = 0xFFAF16 + 0x22u * (uint32_t)k; int inch = 0;
                        if (!rd16(o)) continue;
                        for (j = 0; j < nch; j++) { const uint8_t *e = vdp.vram + sat + (uint32_t)chain[j] * 8;
                            if ((uint16_t)(e[4] << 8 | e[5]) == rd16(o + 10) && ((e[6] << 8 | e[7]) & 0x1FF) == (rd16(o + 12) & 0x1FF)) inch = 1; }
                        fprintf(stderr, "  shot%d f%ld obj %d,%d +%d,%d cam %d,%d rec x%d y%d chain %d\n", k, frame_no, (int16_t)rd16(o + 2), (int16_t)rd16(o + 4),
                            (int16_t)rd16(o + 0xE), (int16_t)rd16(o + 0x10), cmx, cmy, rd16(o + 12) & 0x1FF, rd16(o + 6) & 0x3FF, inch); }
                    if (getenv("G4ZOBJLOG")) for (k = 0; k <= (int16_t)rd16(0xFFAF14); k++) { uint32_t o = rd32(0xFFAA64 + 4u * (uint32_t)k) & 0xFFFFFF;
                        if (!rd16(o)) continue;
                        fprintf(stderr, "  obj%d f%ld @%06X type %04X pos %d,%d +%d,%d rec x%d y%d\n", k, frame_no, o, rd16(o), (int16_t)rd16(o + 2), (int16_t)rd16(o + 4),
                            (int16_t)rd16(o + 0xE), (int16_t)rd16(o + 0x10), rd16(o + 12) & 0x1FF, rd16(o + 6) & 0x3FF); }
                    for (k = 0; k <= (int16_t)rd16(0xFF0B60) && k < 4; k++) { uint32_t o = rd32(0xFF0B50 + 4u * (uint32_t)k) & 0xFFFFFF; int inch = 0;
                        if (!rd16(o + 0x5A)) continue;
                        for (j = 0; j < nch; j++) { const uint8_t *e = vdp.vram + sat + (uint32_t)chain[j] * 8;
                            if ((uint16_t)(e[4] << 8 | e[5]) == rd16(o + 10) && ((e[6] << 8 | e[7]) & 0x1FF) == (rd16(o + 12) & 0x1FF) && ((e[0] << 8 | e[1]) & 0x3FF) == (rd16(o + 6) & 0x3FF)) inch = 1; }
                        fprintf(stderr, "  b50.%d f%ld @%06X pos %d,%d cam %d,%d rec x%d y%d chain %d\n", k, frame_no, o, (int16_t)rd16(o + 2), (int16_t)rd16(o + 4),
                            cmx, cmy, rd16(o + 12) & 0x1FF, rd16(o + 6) & 0x3FF, inch); }
                    for (k = 0; k < 4; k++) { uint32_t o = 0xFF0040 + 0x2C4u * (uint32_t)k, a = o + 0x7E; int inch = -1;
                        if (!g4_mem[o + 0x69]) continue;
                        for (j = 0; j < nch; j++) { const uint8_t *e = vdp.vram + sat + (uint32_t)chain[j] * 8;
                            if ((uint16_t)(e[4] << 8 | e[5]) == rd16(a + 4) && ((e[6] << 8 | e[7]) & 0x1FF) == (rd16(a + 6) & 0x1FF) && ((e[0] << 8 | e[1]) & 0x3FF) == (rd16(a) & 0x3FF)) inch = j; }
                        fprintf(stderr, "  pshot%d f%ld pos %d,%d cam %d,%d rec x%d y%d chain %d\n", k, frame_no, rd16(o + 0x6C) >> 6, rd16(o + 0x6E) >> 6,
                            cmx, cmy, rd16(a + 6) & 0x1FF, rd16(a) & 0x3FF, inch); }
                    for (k = 0; k < 20; k++) { uint32_t o = 0xFFA834 + 0x1Cu * (uint32_t)k, a = o + 0x14; int inch = 0;
                        if (!g4_mem[o]) continue;
                        for (j = 0; j < nch; j++) { const uint8_t *e = vdp.vram + sat + (uint32_t)chain[j] * 8;
                            if ((uint16_t)(e[4] << 8 | e[5]) == rd16(a + 4) && ((e[6] << 8 | e[7]) & 0x1FF) == (rd16(a + 6) & 0x1FF) && ((e[0] << 8 | e[1]) & 0x3FF) == (rd16(a) & 0x3FF)) inch = 1; }
                        fprintf(stderr, "  a834.%d f%ld pos %d,%d cam %d,%d rec x%d y%d chain %d\n", k, frame_no, rd16(o + 4) >> 6, rd16(o + 6) >> 6,
                            cmx, cmy, rd16(a + 6) & 0x1FF, rd16(a) & 0x3FF, inch); } } } }
    }
    zs = pk ? (s * 1000 + f - 1) / f : 1;                  /* the view's own detail: what the shrunk picture can show */
    if (zs < 1) zs = 1;
    if (pk && zhd_n < (size_t)vw * zs * vh * zs) { free(zhd); zhd_n = (size_t)vw * zs * vh * zs; if (!(zhd = (uint32_t *)malloc(sizeof *zhd * zhd_n))) { zhd_n = 0; return 0; } }
    {   int camx = (int16_t)rd16(0xFFE740), camy = (int16_t)rd16(0xFFE742);   /* the view's corner, relative to the screen's */
        int pcv = vw == 512 && vh == 512 && mods_pcam();  /* (player cameras: the whole maze from its corner) */
        zsx = mods_zoom_start(0, pcv ? 0 : camx + pw / 2 - vw / 2, vw) - camx; zsy = mods_zoom_start(1, pcv ? 0 : camy + 112 - vh / 2, vh) - camy;
        zmx = rd8(0xFFE7B6) ? -1 : (camx + zsx) & 511; zmy = rd8(0xFFE7B7) ? -1 : (camy + zsy) & 511;
        if (getenv("G4ZVIEWLOG") && frame_no % 60 == 0) fprintf(stderr, "zview f%ld f%d vw %d vh %d pw %d pwv %d cam %d,%d zs %d,%d zm %d,%d wrap %d,%d\n",
            frame_no, f, vw, vh, pw, pwv, camx, camy, zsx, zsy, zmx, zmy, rd8(0xFFE7B6), rd8(0xFFE7B7)); }
    memcpy(keep, fb, sizeof fb);
    zoom_pass = 1;
    for (oy = 0; oy < vh; oy += 224) for (ox = 0; ox < vw; ox += 320) {
        int pwid = vw - ox < 320 ? vw - ox : 320, phei = vh - oy < 224 ? vh - oy : 224;
        zdx = zsx + ox; zdy = zsy + oy;
        double q0 = wall_ms();
        zoom_line_w = pwid;
        zoom_lines_mt(zview, vw, ox, oy, phei, pwid);   /* (several threads) */
        zprof_r += wall_ms() - q0; q0 = wall_ms();
        if (pk) pack_compose_mt(zhd, vw * zs, ox * zs, oy * zs, 0, 0, pwid, phei, 1, zs);   /* the pack's pictures, this pass */
        zprof_c += wall_ms() - q0;
    }
    zoom_pass = 0; zdx = zdy = 0;
    memcpy(fb, keep, sizeof fb);
picture:
    ow = pwv + (compact ? 52 : W - pw);                  /* the picture: the (wider) play area, then the panel */
    if (!zout || zo_w != ow * s || zo_h != 224 * s) { free(zout); zo_w = ow * s; zo_h = 224 * s; zout = (uint32_t *)malloc(sizeof *zout * (size_t)(zo_w * zo_h)); if (!zout) return 0; }
    zo_pw = ow;
    {   static int *zxt; static int zxt_n;               /* per output column: its place in the view (no divisions per pixel) */
        int pwx = pwv * s;
        if (zxt_n < pwx) { free(zxt); zxt_n = pwx; if (!(zxt = (int *)malloc(sizeof *zxt * (size_t)pwx))) { zxt_n = 0; return 0; } }
        for (x = 0; x < pwx; x++) zxt[x] = pk ? (int)((long)x * vw * zs / (pwv * s)) : (int)((long)x * vw / (pwv * s));
        zp.zxt = zxt; zp.pwx = pwx; zp.pk = pk; zp.zhd = zhd; zp.vh = vh; zp.vw = vw; zp.zs = zs; zp.s = s; zp.pwv = pwv; zp.pw = pw;
        zp.np = 0;
        if (!lay && vw == 512 && vh == 512 && mods_pcam()) {   /* PLAYER CAMERAS (user 2026-12-04): a view per hero --
                                                           split screen here (2: side by side, or one above the other when
                                                           the play area is narrower than tall; 3-4: quarters), online only
                                                           this computer's own hero. Display only: the game is the same. */
            static int cmb[4][1600]; int hero[4], hx[4], hy[4], nh = 0, k, rec, p;
            for (k = 0; k < 4; k++) { int a, b2; if ((rec = mods_pcam_hero(k, &a, &b2)) >= 0) { hero[nh] = rec; hx[nh] = a; hy[nh] = b2; nh++; } }
            for (k = 1; k < nh; k++) for (p = k; p > 0 && hero[p - 1] > hero[p]; p--) {   /* (in player order) */
                int t2 = hero[p]; hero[p] = hero[p - 1]; hero[p - 1] = t2; t2 = hx[p]; hx[p] = hx[p - 1]; hx[p - 1] = t2; t2 = hy[p]; hy[p] = hy[p - 1]; hy[p - 1] = t2; }
            if (net_active) {                            /* online: this computer's player only */
                int me = net_seat[net_player] & 3, at = -1;
                for (k = 0; k < nh; k++) if (hero[k] == me) at = k;
                if (at < 0) { hx[0] = ((int16_t)rd16(0xFFE740) + pw / 2 - 8) & 511; hy[0] = ((int16_t)rd16(0xFFE742) + 104) & 511; }   /* (not in play: the shared camera's centre) */
                else { hx[0] = hx[at]; hy[0] = hy[at]; }
                nh = 1;
            }
            zp.nx = nh >= 3 || (nh == 2 && pwv >= 224) ? 2 : 1; zp.ny = nh >= 3 || (nh == 2 && pwv < 224) ? 2 : 1;
            for (p = 0; p < nh && pwx <= 1600; p++) {
                int w = pwx / zp.nx, h = zo_h / zp.ny, fp = f < 1000 ? 1000 : f, wm, hm, ox2, oy2, u;
                zp.pane[p].x0 = (p % zp.nx) * w; zp.pane[p].y0 = (p / zp.nx) * h; zp.pane[p].w = w; zp.pane[p].h = h;
                if ((long)w * fp > 512000L * s) fp = (int)(512000L * s / w);   /* (no more than the whole maze) */
                if ((long)h * fp > 512000L * s) fp = (int)(512000L * s / h);
                wm = (int)((long)w * fp / (1000L * s)); hm = (int)((long)h * fp / (1000L * s));
                ox2 = mods_zoom_start(0, (hx[p] + 8 - wm / 2) & 511, wm); oy2 = mods_zoom_start(1, (hy[p] + 8 - hm / 2) & 511, hm);
                zp.pane[p].mx0 = (ox2 & 511) * zs; zp.pane[p].my0 = (oy2 & 511) * zs; zp.pane[p].fp = fp;
                for (u = 0; u < w; u++) cmb[p][u] = (int)((long)u * fp * zs / (1000L * s));
                zp.pane[p].cm = cmb[p];
            }
            zp.np = p;
        }
        { double q0 = wall_ms(); zoom_pic_mt(zo_h); zprof_p += wall_ms() - q0; }   /* the play area (several threads) */
    }
    for (y = 0; y < zo_h; y++) for (x = pwv * s; x < zo_w; x++) {
        int gx = x / s, fy = y / s; uint32_t c;
        if (compact && mods_editor_on()) {                /* MAZE EDITOR: its panel text (drawn into fb's panel) as a
                                                           plain copy -- the bands below cut its lines apart (user
                                                           screenshot 2026-12-11) */
            int cw = zo_w - pwv * s, k2 = cw / (W - pw) < zo_h / 224 ? cw / (W - pw) : zo_h / 224, sx, sy2;
            if (k2 < 1) k2 = 1;
            sx = (x - pwv * s) / k2; sy2 = y / k2;
            c = sx < W - pw && sy2 < 224 ? fb[sy2][pw + sx] : 0;
        } else if (!compact) {                           /* the panel */
            int px = pw + (gx - pwv);
            c = pk ? fb_hd[(size_t)y * hd_w + px * s + x % s] : fb[fy][px];
        } else {                                         /* the compact panel: the game's own panel at half size, in
                                                           bands spread down the column -- rows 0-4 (logo, level), the
                                                           four players' blocks of 5 rows, rows 25-27 (the foot) */
            static const int band_row[6] = {0, 5, 10, 15, 20, 25}, band_n[6] = {5, 5, 5, 5, 5, 3};
            int gap = (224 * s - 28 * 4 * s) / 7, at = gap, b2 = -1, k, sx = (x - pwv * s) * 2, sy = 0;
            c = 0;
            for (k = 0; k < 6; k++) {
                if (y >= at && y < at + band_n[k] * 4 * s) { b2 = k; sy = band_row[k] * 8 * s + (y - at) * 2; break; }
                at += band_n[k] * 4 * s + gap;
            }
            if (b2 >= 0 && sx >= 0 && sx < (W - pw) * s) {
                if (pk) {                                /* 2 x 2 of the pack's picture, averaged */
                    const uint32_t *q = fb_hd + (size_t)sy * hd_w + pw * s + sx;
                    uint32_t a = q[0], b3 = q[1], d = q[hd_w], e = q[hd_w + 1];
                    c = ((((a >> 16) & 255) + ((b3 >> 16) & 255) + ((d >> 16) & 255) + ((e >> 16) & 255)) / 4) << 16 |
                        ((((a >> 8) & 255) + ((b3 >> 8) & 255) + ((d >> 8) & 255) + ((e >> 8) & 255)) / 4) << 8 |
                        (((a & 255) + (b3 & 255) + (d & 255) + (e & 255)) / 4);
                } else c = fb[sy / s][pw + sx / s];
            }
        }
        zout[(size_t)y * zo_w + x] = c;
    }
    return 1;
}
static void save_frame(void)
{
    char name[512]; FILE *f; int y, x, W = screen_w(), gw, gh;
    const uint32_t *g2 = mods_g2_attract_frame(&gw, &gh);
    snprintf(name, sizeof name, "%s/frame_%05ld.ppm", outdir, frame_no);
    f = fopen(name, "wb");
    if (!f) { perror(name); return; }
    if (g2) {                                            /* a Gauntlet II attract picture is showing */
        fprintf(f, "P6\n%d %d\n255\n", gw, gh);
        for (y = 0; y < gw * gh; y++) { fputc(g2[y] >> 16, f); fputc((g2[y] >> 8) & 255, f); fputc(g2[y] & 255, f); }
        fclose(f); return;
    }
    if (zoom_on && zout) {                              /* ZOOM: its picture */
        fprintf(f, "P6\n%d %d\n255\n", zo_w, zo_h);
        for (y = 0; y < zo_w * zo_h; y++) { uint32_t p = zout[y]; fputc(p >> 16, f); fputc((p >> 8) & 255, f); fputc(p & 255, f); }
        fclose(f); return;
    }
    if (pack_scale > 0 && fb_hd) {                      /* a graphics pack: the picture at its resolution */
        fprintf(f, "P6\n%d %d\n255\n", hd_w, hd_h);
        for (y = 0; y < hd_w * hd_h; y++) { uint32_t p = fb_hd[y]; fputc(p >> 16, f); fputc((p >> 8) & 255, f); fputc(p & 255, f); }
        fclose(f); return;
    }
    fprintf(f, "P6\n%d 224\n255\n", W);
    for (y = 0; y < 224; y++)
        for (x = 0; x < W; x++) { uint32_t p = fb[y][x]; fputc(p >> 16, f); fputc((p >> 8) & 255, f); fputc(p & 255, f); }
    fclose(f);
}

/* time: a frame also runs when this many instructions have run without one (G4_TICK build):
   about one frame of 68000 time, so code that waits for interrupt-driven RAM sees time pass */
#define TICKS_PER_FRAME 25000
long g4_ticks = TICKS_PER_FRAME;
static int in_frame;
static void run_frame(void);
uint32_t g4_tick_pc;

/* sound time within a frame: lines of audio made so far. The frame loop brings it up to each
   line; code running inside the frame (interrupt handlers) also moves it on, one line per
   about one line of 68000 time, so a handler that waits for the Z80 sees the Z80 run */
#define INSTR_PER_LINE 60
static int audio_done;
static void audio_to(int line) { while (audio_done < line) { audio_line(); audio_done++; } }

extern "C" void g4_tick_frame(M68K *c)
{
    (void)c;
    if (in_frame) { g4_ticks = INSTR_PER_LINE; audio_line(); audio_done++; return; }
    run_frame();
}

/* ---- services for the in-game lobby (g4mods.cpp lobby_run) */
static uint8_t lobby_prev;
uint8_t host_local_pressed(void)                         /* buttons newly pressed on this machine's controls */
{
    uint8_t all = (uint8_t)(held[0] | held[1] | held[2] | held[3]), p = (uint8_t)(all & ~lobby_prev);
    lobby_prev = all;
    return p;
}
void host_text_begin(void)
{
    char *e;
    text_done = 0; text_buf[0] = 0;
    launch_load_join(launch_base, text_buf, sizeof text_buf);   /* the last address used */
    if ((e = getenv("G4JOINADDR"))) { snprintf(text_buf, sizeof text_buf, "%s", e); text_done = 1; }   /* test aid */
    text_active = 1;
#ifdef G4_SDL
    if (use_window && win) SDL_StartTextInput(win);
#endif
}
void host_text_begin_with(const char *init)             /* typing something else (the maze editor's NAME): starts with init */
{
    host_text_begin();
    snprintf(text_buf, sizeof text_buf, "%s", init ? init : ""); text_done = 0;
}
void host_text_set(const char *s) { snprintf(text_buf, sizeof text_buf, "%s", s); }
int host_text_state(void) { return text_done; }          /* 0 typing, 1 Enter, -1 Esc */
const char *host_text(void) { return text_buf; }
void host_text_end(void)
{
    text_active = 0; text_done = 0;
#ifdef G4_SDL
    if (use_window && win) SDL_StopTextInput(win);
#endif
}
static uint32_t rom_hash_value;                          /* the ROM + level set, as online play checks */
uint32_t host_rom_hash(void) { return rom_hash_value; }
/* restart the program online: the same options, plus --host / --join with the lobby's outcome */
static int saved_argc; static char **saved_argv;
void host_relaunch(int hosting, int players, int seat, const char *addr)
{
    static char *av[64], pl[8], st[8], jn[300]; int n = 0, i;
    for (i = 0; i < saved_argc && n < 50; i++) {
        const char *a = saved_argv[i];
        if (!strcmp(a, "--host") || !strcmp(a, "--join") || !strcmp(a, "--players") || !strcmp(a, "--seat") || !strcmp(a, "--frames") ||
            !strcmp(a, "--press")) { i++; continue; }        /* (scripted test presses are not repeated) */
        if (!strcmp(a, "--online-start")) continue;
        av[n++] = saved_argv[i];
    }
    av[n++] = "--frames"; av[n++] = "0"; av[n++] = "--online-start";
    if (hosting) { snprintf(pl, sizeof pl, "%d", players); av[n++] = "--host"; av[n++] = "47100"; av[n++] = "--players"; av[n++] = pl; }
    else { snprintf(st, sizeof st, "%d", seat); snprintf(jn, sizeof jn, "%s:47100", addr); av[n++] = "--join"; av[n++] = jn; av[n++] = "--seat"; av[n++] = st; }
    av[n] = NULL;
    fprintf(stderr, "lobby: restarting online (%s)\n", hosting ? "host" : "join");
    if (wav) wav_close();
#ifdef G4_SDL
    {   SDL_Process *p = SDL_CreateProcess((const char *const *)av, false);   /* a fresh copy, then this one ends */
        if (!p) { fprintf(stderr, "lobby: could not restart: %s\n", SDL_GetError()); exit(1); }
        SDL_Quit(); exit(0); }
#else
    {   extern int execv(const char *, char *const *); execv(av[0], av); }
    perror("lobby: could not restart");
    exit(1);
#endif
}
static void run_frame(void)
{
    int y, k, hcount;
    g4_ticks = TICKS_PER_FRAME;
    if (in_frame) return;
    in_frame = 1;
    g4_ticks = INSTR_PER_LINE;
    status_reads_since_frame = 0;
    if (getenv("G4PADDEBUG") && frame_no % 30 == 0) {                /* the game's pad RAM */
        int i; fprintf(stderr, "f%ld ffeb0c=%04x port1:", frame_no, rd16(0xFFEB0C));
        for (i = 0; i < 16; i++) fprintf(stderr, " %02x", rd8(0xFFEB0E + i));
        fprintf(stderr, "  cnt=%d\n", port[0].counter);
    }
    if (getenv("G4PEEK") && frame_no % (getenv("G4PEEKEVERY") ? atoi(getenv("G4PEEKEVERY")) : 60) == 0) {   /* G4PEEK=ffe758,ffe760: RAM words */
        char buf[256], *p; snprintf(buf, sizeof buf, "%s", getenv("G4PEEK"));
        fprintf(stderr, "f%ld", frame_no);
        for (p = strtok(buf, ","); p; p = strtok(NULL, ",")) fprintf(stderr, " %s=%04X", p, rd16((uint32_t)strtoul(p, NULL, 16) | 0xFF0000u));
        if (getenv("G4PEEKVDP")) { int r; fprintf(stderr, " vdp"); for (r = 0; r < 19; r++) fprintf(stderr, " %02X", vdp.reg[r]); }
        fprintf(stderr, "\n");
    }
    if (getenv("G4SNDDEBUG") && frame_no % 60 == 0) {
        fprintf(stderr, "f%ld ym68k=%ld ymz80=%ld dac=%ld maxq=%ld psg=%ld z80T=%ld z80pc=%04X busreq=%d\n", frame_no,
                audio_stat[0], audio_stat[1], audio_stat[2], audio_stat[3], audio_stat[4], audio_stat[5], audio_z80_pc(), z80_busreq);
        memset(audio_stat, 0, sizeof audio_stat);
    }
    if (net_active && getenv("G4NETBREAK") && frame_no == atol(getenv("G4NETBREAK")))
        g4_mem[0xFFF800] ^= 1;                           /* test only: make this copy differ */
    if (net_active && frame_no % 60 == 0)                /* state check: 68000 RAM and Z80 RAM */
        net_hash(frame_no, hash_bytes(hash_bytes(2166136261u, g4_mem + 0xFF0000, 0x10000), g4z80_ram, 0x2000));
    memset(held, 0, sizeof held);
    if (use_window) {
        Uint64 ti = frame_log_f ? SDL_GetPerformanceCounter() : 0;
        window_input();
        if (frame_log_f) { double ms = (double)(SDL_GetPerformanceCounter() - ti) * 1000.0 / (double)SDL_GetPerformanceFrequency(); input_ms_sum += ms; if (ms > input_ms_max) input_ms_max = ms; }
    }
    for (k = 0; k < npresses; k++)
        if (frame_no >= presses[k].from && frame_no <= presses[k].to) held[presses[k].player] |= (uint8_t)presses[k].button;
    if (ed_start_hold > 0) { if (ed_start_hold > 4) held[0] |= P_START; ed_start_hold--; }   /* (Start down 4 frames, up 4) */
    mods_online = net_active;
    if (net_active) { int k; pad2_present = 0; for (k = 0; k < net_players; k++) if (net_seat[k] == 1) pad2_present = 1; }   /* online: the same on every copy */
    if (!net_active) {                                   /* (the seats people use: CPUs take the others) */
        int k; for (k = 0; k < 4; k++) if (held[k] & P_START) human_seen |= 1u << k;   /* (Start only: a stray player-2 key
                                                           made the Battle CPUs leave seat 2 for nobody -- user 2026-12-16) */
#ifdef G4_SDL
        if (use_window) for (k = 1; k < 4; k++) if (ctl[k]) human_seen |= 1u << k;
#endif
    }
    if (net_active) cpu_tp = 0;
    else if (mods_cpu_active()) {                        /* CPU OPPONENTS: their "pads" (seat 2 on port 2; seats 3-4 through a
                                                           Team Player, user 2026-12-16: up to three CPUs) */
        unsigned m = mods_cpu_seats(); int k;
        for (k = 0; k < 4; k++) if (m >> k & 1) held[k] = mods_cpu_buttons(k);
        cpu_tp = (m & 0xC) != 0;
        if (m & 2) pad2_present = 1;
        if (cpu_tp && held[1]) pad2_present = 1;
    }
    else if ((cpu_tp = 0), held[1]) pad2_present = 1;    /* stays once seen */
#ifdef G4_SDL
    else if (use_window && ctl[1]) pad2_present = 1;     /* a second gamepad */
#endif
    if (net_active) {                                    /* online: all local controls are this player */
        uint8_t local = (uint8_t)(held[0] | held[1] | held[2] | held[3]);
        uint8_t dat[4];
        net_frame(frame_no, local, mods_data_out(net_seat[net_player] & 3), held, dat);
        if (mods_menu_host_only) { int k; for (k = 0; k < 4; k++) if (k != net_seat[0]) held[k] = 0; }   /* menus: the host only */
        mods_data_in(dat);
    } else {                                             /* (offline: every player's data byte at once) */
        uint8_t dat[4]; int k;
        for (k = 0; k < 4; k++) dat[k] = mods_data_out(k);
        mods_data_in(dat);
    }
    pause_menu_input();
    arcade_colours_frame();
    {   uint32_t trgb[64]; uint64_t tm = 0; int i;               /* OPTIONS > Screen Test: its own colours */
        if (mods_test_colours(trgb, &tm)) for (i = 0; i < 64; i++) if ((tm >> i) & 1) { ovr_rgb[i] = trgb[i]; ovr_mask |= 1ull << i; } }
    hcount = vdp.reg[10];
    for (y = 0; y < 224; y++) {
        vdp.line = y;
        render_line(y);
        audio_to(y + 1);
        if (--hcount < 0) {
            hcount = vdp.reg[10];
            if (vdp.reg[0] & 0x10) interrupt(4, hblank_handler);
        }
    }
    vdp.line = 224;
    {   static int luma_on = -1;                         /* test aid: G4LUMALOG=1 -- each frame's mean brightness (0-255)
                                                            of the play area, for finding flashing (seizure safety) */
        if (luma_on < 0) luma_on = getenv("G4LUMALOG") != NULL;
        if (luma_on) { long sum = 0; int yy, xx;
            for (yy = 0; yy < 224; yy += 2) for (xx = 0; xx < 216; xx += 3) { uint32_t c = fb[yy][xx]; sum += ((c >> 16 & 255) * 3 + (c >> 8 & 255) * 6 + (c & 255)) / 10; }
            fprintf(stderr, "luma f%ld %ld\n", frame_no, sum / (112 * 72)); } }
    if (vdp.reg[1] & 0x20) interrupt(6, g4_lookup(rd32(0x78)));
    mods_after_vblank(frame_no);                         /* pads read, game logic not yet run */
    hub_labels();
    name_paint(&fb[0][0], 320, 224, 1);                  /* HERO COLOURS: the panel name */
    audio_to(262);                                       /* the VBlank lines */
    audio_done = 0;
    audio_out();
    if (extract_music_active && extract_frame(frame_no)) exit(0);
    if (pack_info_on || mods_view_zoom() >= 1000) memcpy(fb_base, fb, sizeof fb);   /* (graphics packs, zoom: before anything is drawn on top) */
    logo_edit(mods_logo_kind());
    {   int yy, xx; int mk = pack_info_on || mods_view_zoom() >= 1000;
        if (mk) for (yy = 0; yy < 224; yy++) for (xx = 0; xx < 320; xx++) fb[yy][xx] |= FB_MARK;
    pause_menu_draw();
    camp_opt_draw();
    {   const char *ll[10]; int n = mods_lobby_lines(ll, 10), k, x, y;   /* the in-game lobby (ONLINE) */
        if (n) {
            for (y = 40; y < 52 + 12 * n; y++) for (x = 10; x < 210; x++) fb[y][x] = (y == 40 || y == 51 + 12 * n || x == 10 || x == 209) ? 0xFFFFFF : 0;
            for (k = 0; k < n; k++) if (ll[k][0]) pm_text(18, 46 + 12 * k, ll[k], k == 0 ? 0xFFE040 : 0xD0D0D0);
        }
    }
    {   int p;                                           /* LOAD SAVEGAME: a player's save list over their name box */
        for (p = 0; p < 4; p++) {
            char ln[3][32]; int cls = -1, k, x, y, y0 = 41 + 40 * p; uint16_t pal[16];
            for (k = 0; k < 16; k++) pal[k] = vdp.cram[k];   /* (a save from before: the screen's own line 0) */
            if (!mods_save_view(p, ln, &cls, pal)) continue;
            for (y = y0 + 3; y < y0 + 36; y++) for (x = 12; x < 204; x++) fb[y][x] = 0;
            if (cls >= 0) save_hero_icon(14, y0 + 6, cls & 3, p, pal);
            for (k = 0; k < 3; k++) if (ln[k][0]) pm_text(cls >= 0 ? 44 : 20, y0 + 5 + 10 * k, ln[k], k == 0 ? (p == 0 ? 0xFF6060 : p == 1 ? 0x60C0FF : p == 2 ? 0xFFE040 : 0x60FF60) : 0xD0D0D0);
        }
    }
    {   const char *b = mods_banner(frame_no);           /* Gauntlet II pickup message */
        if (b) {
            int w = (int)strlen(b) * 8, x0 = 108 - w / 2, xx, yy;
            if (x0 < 2) x0 = 2;
            for (yy = 18; yy < 32; yy++) for (xx = x0 - 4; xx < x0 + w + 4 && xx < 216; xx++) if (xx >= 0) fb[yy][xx] = 0;
            pm_text(x0, 21, b, 0xFFE040);
        }
    }
    if (mods_editor_on()) {                             /* MAZE EDITOR: its text in the panel */
        char el[24][16]; int n = mods_editor_lines(el, 24), k2, x, y;
        for (y = 0; y < 224; y++) for (x = 216; x < 320; x++) fb[y][x] = 0;
        for (k2 = 0; k2 < n; k2++) if (el[k2][0] != 1) pm_text(216, 6 + 9 * k2, el[k2], k2 == 0 ? 0xFFE040 : el[k2][0] == '>' ? 0xFFE040 : 0xD0D0D0);
    }
    if (panel_shown() && rd16(0xFFE838) <= 3) {         /* SECRET ROOM: the time left in each player's part of the panel
                                                           (its empty last row; user 2026-12-12) */
        int p2; char t[16];
        for (p2 = 0; p2 < 4; p2++) {
            int sec = mods_room_seconds(p2);
            if (sec < 0) continue;
            snprintf(t, sizeof t, "TIME %2d", sec);
            pm_text(216 + (104 - 56) / 2, (5 * p2 + 9) * 8, t, sec < 10 ? 0xFF4040 : 0xFFFFFF);
        }
    }
    {   const char *ml = mods_map_label();               /* MAP LABEL: the maze shown, in the panel's empty bottom-right
                                                            corner (display only) */
        if (ml[0] && panel_shown() && rd16(0xFFE838) <= 3) {
            int w = (int)strlen(ml) * 8;
            pm_text(320 - 4 - w, 216, ml, 0x909090);
        }
    }
        if (mk) for (yy = 0; yy < 224; yy++) for (xx = 0; xx < 320; xx++) { fb_over[yy][xx] = !(fb[yy][xx] & FB_MARK); fb[yy][xx] &= 0xFFFFFF; }
        else memset(fb_over, 0, sizeof fb_over); }
    {   static double t_pack, t_zoom; static int t_n; static int prof = -1; double a = 0, b = 0, c2;
        if (prof < 0) prof = getenv("G4PROF") != NULL;     /* test aid: wall-clock time spent on the pack picture and the zoom */
        if (prof) a = wall_ms();
        if (pack_info_on) { pack_frame(); if (fb_hd) name_paint(fb_hd, hd_w, hd_h, pack_scale > 0 ? pack_scale : 1); }   /* graphics pack
                                                           picture / tile dump (+ HERO COLOURS on its panel name) */
        if (prof) b = wall_ms();
        zoom_on = zoom_frame();                             /* ZOOM: the wider view of the play area */
        if (mods_editor_on() && zoom_on && zout) ed_tint_draw();   /* MAZE EDITOR: secret / trap walls tinted */
        ed_cursor_draw();                                   /* MAZE EDITOR: the cursor on it */
        ed_panel_draw();                                    /* ... and the panel: its text and the piece picker */
        if (prof) {
            c2 = wall_ms();
            t_pack += b - a; t_zoom += c2 - b;
            if (++t_n == 60) { static double last; double now = wall_ms();
                fprintf(stderr, "prof f%ld frame %.2f ms: pack %.2f ms, zoom %.2f ms (render %.2f compose %.2f [prewarm %.2f] scale %.2f) (zoom %d)\n", frame_no,
                        last ? (now - last) / 60 : 0.0, t_pack / 60, t_zoom / 60, zprof_r / 60, zprof_c / 60, zprof_w / 60, zprof_p / 60, zoom_on);
                zprof_r = zprof_c = zprof_p = zprof_w = 0; last = now; t_pack = t_zoom = 0; t_n = 0; }
        }
    }
    {   long vf; int vt, vn;                             /* test aid: G4VRAMFILL=frame,tile,count -- those tiles filled with
                                                           a pattern (as a talk box's font left there) */
        if (getenv("G4VRAMFILL") && sscanf(getenv("G4VRAMFILL"), "%ld,%x,%d", &vf, &vt, &vn) == 3 && frame_no == vf)
            for (k = 0; k < vn * 32 && vt * 32 + k < 0x10000; k++) vdp.vram[vt * 32 + k] = (uint8_t)((k & 4) ? 0x5A : 0xA5); }
    for (k = 0; k < nshots; k++) if (shots[k] == frame_no) {
        save_frame();
        if (getenv("G4RAMDUMP")) {                       /* debug: 68000 RAM next to the picture */
            char name[512]; FILE *rf;
            snprintf(name, sizeof name, "%s/ram_%05ld.bin", outdir, frame_no);
            if ((rf = fopen(name, "wb"))) { fwrite(g4_mem + 0xFF0000, 1, 0x10000, rf); fclose(rf); }
            snprintf(name, sizeof name, "%s/vram_%05ld.bin", outdir, frame_no);
            if ((rf = fopen(name, "wb"))) { fwrite(vdp.vram, 1, 0x10000, rf); fclose(rf); }
            snprintf(name, sizeof name, "%s/cram_%05ld.bin", outdir, frame_no);
            if ((rf = fopen(name, "wb"))) { fwrite(vdp.cram, 2, 64, rf); fclose(rf); }
        }
        if (getenv("G4VDPDEBUG"))
            fprintf(stderr, "frame %ld: reg1=%02X (display %s) reg7=%02X backdrop CRAM=%03X\n", frame_no, vdp.reg[1],
                    (vdp.reg[1] & 0x40) ? "on" : "off", vdp.reg[7], vdp.cram[vdp.reg[7] & 0x3F]);
        if (getenv("G4VDPDEBUG")) { int r; fprintf(stderr, "regs"); for (r = 0; r < 24; r++) fprintf(stderr, " %02X", vdp.reg[r]); fprintf(stderr, "\n"); }
    }
    if (use_window && !mods_editor_catalog_busy()) window_present();   /* (not the editor's catalogue frames) */
    if (getenv("G4CRAMDUMP") && atol(getenv("G4CRAMDUMP")) == frame_no) {   /* test aid: the 64 colours at that frame */
        int i; for (i = 0; i < 64; i++) fprintf(stderr, "cram %2d %06X%s", i, rgb(vdp.cram[i]), i % 4 == 3 ? "\n" : "  ");
    }
    frame_no++;
    if (max_frames && frame_no >= max_frames) { fprintf(stderr, "%ld frames run\n", frame_no); exit(0); }
    in_frame = 0;
    g4_ticks = TICKS_PER_FRAME;
}

/* The side panel's logo (window plane, its first tile is 0x683) reads "GAUNTLET 4". In Arcade and
   Record mode the host names the game actually being played: the "4" (the blue strokes joined to
   the point (70,7) of the logo, and the outline around them) is erased, and then "GAUNTLET" is
   centred (arcade Gauntlet mazes, kind 1) or a plain "II" is drawn in the logo's colours (the
   Gauntlet II mazes, kind 2). Only the picture the ROM drew is used. The logo's colours cycle
   (fading through black), so they are read every frame and the "II" follows them. */
static void logo_edit(int kind)
{
    static uint8_t four[24][82];                         /* the 4: 1 blue, 2 outline (the same every frame) */
    static int have_mask;
    uint16_t base = (uint16_t)((vdp.reg[3] & 0x3C) << 10);
    int r, col, X = -1, Y = 0, x, y, dx, dy, sp = 0;
    static int stack[24 * 82];
    uint32_t blue, white, bg;
    if (!kind) return;
    for (r = 0; r < 6 && X < 0; r++) for (col = 20; col < 40; col++) {
        uint16_t e = (uint16_t)((vdp.vram[(base + (r * 64 + col) * 2) & 0xFFFF] << 8) | vdp.vram[(base + (r * 64 + col) * 2 + 1) & 0xFFFF]);
        if ((e & 0x7FF) == 0x683) { X = col * 8; Y = r * 8; break; }
    }
    if (X < 0 || X + 82 > 320 || Y + 24 > 224) return;
    blue = fb[Y + 7][X + 70]; bg = fb[Y + 2][X + 78];
    if (blue == bg && !have_mask) return;                /* the colour cycle is at black: no shape yet */
    white = bg;
    for (y = 0; y < 24; y++) for (x = 0; x < 82; x++) if (fb[Y + y][X + x] != bg && fb[Y + y][X + x] != blue) { white = fb[Y + y][X + x]; y = 24; break; }
    if (blue == bg) goto erase;                          /* black moment of the cycle: the shape found before */
    memset(four, 0, sizeof four); have_mask = 1;
    four[7][70] = 1; stack[sp++] = 7 * 82 + 70;          /* the 4's blue strokes */
    while (sp) {
        int v = stack[--sp], k; static const int d[8][2] = {{1,0},{-1,0},{0,1},{0,-1},{1,1},{-1,1},{1,-1},{-1,-1}};
        for (k = 0; k < (v % 82 >= 63 ? 8 : 4); k++) {   /* corners too right of the E (the tail's tip) */
            x = v % 82 + d[k][0]; y = v / 82 + d[k][1];
            if (x < 0 || x >= 82 || y < 0 || y >= 24 || four[y][x] || fb[Y + y][X + x] != blue) continue;
            four[y][x] = 1; stack[sp++] = y * 82 + x;
        }
    }
    for (y = 0; y < 24; y++) for (x = 0; x < 82; x++) {
        int near4 = 0, nearother = 0;
        if (four[y][x] == 1) continue;
        if (fb[Y + y][X + x] != white) continue;
        for (dy = -1; dy <= 1; dy++) for (dx = -1; dx <= 1; dx++) {
            int xx = x + dx, yy = y + dy;
            if (xx < 0 || xx >= 82 || yy < 0 || yy >= 24) continue;
            if (four[yy][xx] == 1) near4 = 1;
            else if (fb[Y + yy][X + xx] == blue) nearother = 1;
        }
        if (near4 && !nearother) four[y][x] = 2;         /* the 4's outline */
    }
erase:
    for (y = 0; y < 24; y++) for (x = 0; x < 82; x++) if (four[y][x]) fb[Y + y][X + x] = bg;
    if (kind == 1) {                                     /* centre "GAUNTLET" */
        for (y = 0; y < 24; y++) {
            for (x = 81; x >= 6; x--) fb[Y + y][X + x] = fb[Y + y][X + x - 6];
            for (x = 0; x < 6; x++) fb[Y + y][X + x] = bg;
        }
    } else {                                             /* "II" / "III": bars, outline and blue like the letters */
        int i;
        for (i = 0; i < (kind == 3 ? 3 : 2); i++) for (y = 2; y <= 16; y++) for (x = 0; x < 4; x++) {
            int edge = (y == 2 || y == 16 || x == 0 || x == 3);
            fb[Y + y][X + 66 + 5 * i + x] = edge ? white : blue;
        }
    }
}

/* GAUNTLET III's Quest Hub (user, 2026-11-27): Gauntlet 4's hub (quest level 0x8E, $FFE842 = 1) with the
   towers renamed as the NES quest's Labyrinths -- clockwise from the upper right FOREST, DUNGEON, WATER,
   COURT (user swapped WATER and DUNGEON, so WATER is in G4's Water tower's place), and the VAULT in the castle's place; the MAGICAL ROOM (the way in and out) stays. The hub is
   plane A at 0xE000 (64 x 64 tiles = the whole map, drawn once). Each name sits in a black box 6 tiles
   wide on one row: FIRE, WIND and CASTLE are the game's font (tile 0x600 + char - 0x1F, palette 2;
   0x1CCFA list 0x24FCE), EARTH and WATER are tiles 0x501.. / 0x500.. (every second one) from the level's
   tile set. Names of up to 6 letters are written in the font (5 letters with a space after, like the
   game's own "WATER "); DUNGEON (7) is drawn into the old EARTH tiles with the letters packed closer
   (their own pixels, from the font tiles). Only VRAM changes: the game itself (and an
   online game) is unaffected. Rewritten every frame while the hub is on screen. */
static void hub_labels(void)
{
    static const struct { int x, y; const char *name; } L[5] = {
        {0x36, 0x16, "FOREST"}, {0x36, 0x38, "DUNGEON"}, {6, 0x38, "WATER"}, {6, 0x16, "COURT"}, {0x1E, 6, "VAULT"} };
    int k, i, own = 0;
    if (!mods_quest_nes() || rd16(0xFFE842) != 1 || ((vdp.reg[2] & 0x38) << 10) != 0xE000) return;
#define NT(x, y) (0xE000 + ((y) * 64 + (x)) * 2)
#define GETNT(x, y) (uint16_t)((vdp.vram[NT(x, y)] << 8) | vdp.vram[NT(x, y) + 1])
    /* the hub's own frame round the boxes: the floor edge left and right of the four side boxes */
    if (GETNT(0x35, 0x16) != 0x6035 || GETNT(0x3C, 0x16) != 0x6034 || GETNT(5, 0x38) != 0x6035 || GETNT(0x0C, 0x38) != 0x6034) return;
    for (k = 0; k < 5; k++) {
        const char *n = L[k].name; int len = (int)strlen(n);
        uint16_t e[6];
        if (len <= 6) for (i = 0; i < 6; i++) {
            int c = i - (6 - len) / 2;                   /* centred; an odd space goes after */
            e[i] = (uint16_t)(0x4600 + (c >= 0 && c < len ? n[c] : ' ') - 0x1F);
        } else {                                         /* our own 6 tiles: 0x501.. (step 2) */
            uint8_t px[8][48]; int w[8], x0[8], c, x, y, total = 0, gap, pos;
            uint16_t t0 = (uint16_t)(0x501 - own++);
            memset(px, 0, sizeof px);
            for (c = 0; c < len; c++) {                  /* each letter's used columns */
                uint32_t a = (uint32_t)(0x600 + n[c] - 0x1F) * 32; int lo = 8, hi = -1;
                for (y = 0; y < 8; y++) for (x = 0; x < 8; x++) if ((vdp.vram[a + y * 4 + x / 2] >> ((x & 1) ? 0 : 4)) & 15) { if (x < lo) lo = x; if (x > hi) hi = x; }
                if (hi < lo) lo = 0, hi = 3;
                x0[c] = lo; w[c] = hi - lo + 1; total += w[c];
            }
            gap = (total + (len - 1) * 2 <= 46) ? 2 : (total + (len - 1) <= 48) ? 1 : 0;
            pos = (48 - total - (len - 1) * gap) / 2;
            for (c = 0; c < len; c++) {
                uint32_t a = (uint32_t)(0x600 + n[c] - 0x1F) * 32;
                for (y = 0; y < 8; y++) for (x = 0; x < w[c]; x++) {
                    int sx = x0[c] + x, X = pos + x;
                    if (X >= 0 && X < 48) px[y][X] = (uint8_t)((vdp.vram[a + y * 4 + sx / 2] >> ((sx & 1) ? 0 : 4)) & 15);
                }
                pos += w[c] + gap;
            }
            for (i = 0; i < 6; i++) {                    /* back into tiles: 4 bits a pixel, high nibble first */
                uint32_t a = (uint32_t)(t0 + 2 * i) * 32;
                for (y = 0; y < 8; y++) for (x = 0; x < 8; x += 2) vdp.vram[a + y * 4 + x / 2] = (uint8_t)((px[y][i * 8 + x] << 4) | px[y][i * 8 + x + 1]);
                e[i] = (uint16_t)(0x4000 + t0 + 2 * i);
            }
        }
        for (i = 0; i < 6; i++) { vdp.vram[NT(L[k].x + i, L[k].y)] = (uint8_t)(e[i] >> 8); vdp.vram[NT(L[k].x + i, L[k].y) + 1] = (uint8_t)e[i]; }
    }
#undef NT
#undef GETNT
}

/* The pause loop 0x1FB80 reads each active hero's button byte (+$22 of the records listed at
   $FF0B50, count-1 at $FF0B60; active low, S A C B R L D U). The menu's press is written there after
   the VBlank has read the pads, so it reaches whichever hero each controller plays (the record is
   the hero, not the controller number) and no empty slot's Start can add a hero. */
static void host_wait_vblank(M68K *c)
{
    (void)c; run_frame();
    if (pm_inject) {
        int n = (int16_t)rd16(0xFF0B60), k;
        uint8_t clear = (uint8_t)(((pm_inject & P_START) ? 0x80 : 0) | ((pm_inject & P_A) ? 0x40 : 0) |
                                  ((pm_inject & P_C) ? 0x20 : 0) | ((pm_inject & P_B) ? 0x10 : 0));
        for (k = 0; k <= n && k < 4; k++) {
            uint32_t rec = rd32(0xFF0B50 + 4u * (uint32_t)k);
            if (rec >= 0xFF0040 && rec < 0xFF0040 + 4 * 0x2C4) wr8(rec + 0x22, (uint8_t)(rd8(rec + 0x22) & ~clear));
        }
        pm_inject = 0;
    }
}
extern void (*g4_host_override)(uint32_t addr, void (**fn)(M68K *));
void host_plane_a_swap(int lo, int hi, uint16_t entry)    /* plane A entries showing tiles lo..hi -> entry (g4mods: credits) */
{
    uint32_t base = (uint32_t)(vdp.reg[2] & 0x38) << 10, i;
    for (i = 0; i < 64 * 64; i++) {
        uint32_t a = (base + 2 * i) & 0xFFFE; int t = ((vdp.vram[a] << 8) | vdp.vram[a + 1]) & 0x7FF;
        if (t >= lo && t <= hi) { vdp.vram[a] = (uint8_t)(entry >> 8); vdp.vram[a + 1] = (uint8_t)entry; }
    }
}
uint16_t host_cram(int i) { return vdp.cram[i & 63]; }
void host_cram_set(int i, uint16_t v) { vdp.cram[i & 63] = v & 0x0EEE; }   /* (g4mods: the hero & monster viewer's level colours) */
uint8_t *host_vram(void) { return vdp.vram; }                    /* (g4mods: the HERO VIEWER writes frames and sprites) */
int host_vdp_reg(int r) { return vdp.reg[r & 31]; }
int host_vsram(int i) { return vdp.vsram[i % 40]; }
void host_vdp_set(int r, int v) { vdp.reg[r & 31] = (uint8_t)v; }   /* (g4mods SCREEN TEST: the window off while shown) */   /* a palette entry (g4mods: floors follow the fades) */
uint16_t host_plane_b_entry(int tx, int ty)            /* plane B's name-table entry at tile (tx, ty) (g4mods: floors) */
{
    int psw = (vdp.reg[16] & 3) == 3 ? 128 : (vdp.reg[16] & 3) == 1 ? 64 : 32;
    int psh = ((vdp.reg[16] >> 4) & 3) == 3 ? 128 : ((vdp.reg[16] >> 4) & 3) == 1 ? 64 : 32;
    uint32_t bb = (uint32_t)(vdp.reg[4] & 7) << 13, a = bb + (uint32_t)(((ty & (psh - 1)) * psw) + (tx & (psw - 1))) * 2;
    return (uint16_t)(vdp.vram[a & 0xFFFF] << 8 | vdp.vram[(a + 1) & 0xFFFF]);
}
static uint32_t dbg_last_call, dbg_calls[8]; static int dbg_ncall;
uint32_t vtrace_ret;                                    /* G4VTRACE: who called the VRAM-address routine 0x205CE */
static void (*orig_vaddr)(M68K *);
static void (*orig_ftile)(M68K *), (*orig_ptile)(M68K *);
static void ptile_hook(M68K *c)                        /* the plain tile copier 0x1FF12(first, VRAM tile, source, count):
                                                           remember each slot's source too (table = as is) */
{
    uint32_t sp = c->a[7] & 0xFFFFFF, i, k;
    #define W16(a) ((uint32_t)g4_mem[(a)] << 8 | g4_mem[(a) + 1])
    uint32_t first = W16(sp + 4), vt = W16(sp + 6) & 0x7FF, src = W16(sp + 8) << 16 | W16(sp + 10), n = W16(sp + 12);
    for (i = 0; i < n && i < 2048; i++) {
        uint32_t slot = (vt + i) & 0x7FF, a = (src + (first + i) * 32) & 0xFFFFFF;
        fsrc[slot] = a < 0x400000 ? a : 0; fsrc_plain[slot] = 1;
        for (k = 0; k < 16; k++) ftab[slot][k] = (uint8_t)k;
    }
    if (getenv("G4VTRACE")) fprintf(stderr, "ptile first %u vram tile %03X src %06X count %u\n", first, vt, src, n);
    #undef W16
    orig_ptile(c);
}
static void ftile_hook(M68K *c)                        /* the recolouring tile copier 0x1FF64(first tile, VRAM tile, source,
                                                           count, table): remember each slot's source + table (above) */
{
    uint32_t sp = c->a[7] & 0xFFFFFF, i, k;
    #define W16(a) ((uint32_t)g4_mem[(a)] << 8 | g4_mem[(a) + 1])
    uint32_t first = W16(sp + 4), vt = W16(sp + 6) & 0x7FF, src = W16(sp + 8) << 16 | W16(sp + 10), n = W16(sp + 12),
             tab = W16(sp + 14) << 16 | W16(sp + 16);
    for (i = 0; i < n && i < 2048; i++) {
        uint32_t slot = (vt + i) & 0x7FF, a = (src + (first + i) * 32) & 0xFFFFFF;
        fsrc[slot] = a < 0x400000 ? a : 0; fsrc_plain[slot] = 0;   /* cartridge sources only */
        for (k = 0; k < 16; k++) ftab[slot][k] = (uint8_t)(W16(tab + 2 * k) & 15);
    }
    if (getenv("G4VTRACE")) {                            /* test aid: its arguments */
        fprintf(stderr, "ftile first %u vram tile %03X src %06X count %u table %06X:", first, vt, src, n, tab);
        for (i = 0; i < 16; i++) fprintf(stderr, " %X", ftab[vt][i]);
        fprintf(stderr, "\n");
    }
    #undef W16
    orig_ftile(c);
}
static void vaddr_trace(M68K *c)                        /* 0x205CE (VRAM address d0): G4VTRACE's caller, and the heroes'
                                                           frame copies (called from 0x1A9C4: a0 player, a1 frame) */
{
    uint32_t a = c->a[7] & 0xFFFFFF, ret = (uint32_t)g4_mem[a] << 24 | g4_mem[a + 1] << 16 | g4_mem[a + 2] << 8 | g4_mem[a + 3];
    vtrace_ret = ret;
    if ((ret & 0xFFFFFF) == 0x01B52C) {                   /* the thief's frame (0x1B526: $26 -> VRAM $2C) */
        uint32_t f = c->a[1] & 0xFFFFFF;
        host_hero_src((int)(c->d[0] & 0xFFFF) / 32, f < 0x400000 ? f : 0, 0);
    }
    if ((ret & 0xFFFFFF) == 0x01A9CA && (c->d[0] & 0xFFFF) < 64 * 32) {
        uint32_t f = c->a[1] & 0xFFFFFF;
        host_hero_src((int)(c->d[0] & 0xFFFF) / 32, f < 0x400000 ? f : 0, g4_mem[(c->a[0] + 0x63) & 0xFFFFFF]);
    }
    orig_vaddr(c);
}
uint32_t dbg_last_call_x(void) { return dbg_last_call; }
uint32_t dbg_call_back(int k) { return dbg_calls[(dbg_ncall - 1 - k) & 7]; }   /* k-th call before the last (debug) */
static void override(uint32_t addr, void (**fn)(M68K *))
{
    dbg_last_call = addr; dbg_calls[dbg_ncall++ & 7] = addr;
    if (addr == 0x01FF12) { if (*fn != ptile_hook) { orig_ptile = *fn; *fn = ptile_hook; } return; }
    if (addr == 0x01FF64) { if (*fn != ftile_hook) { orig_ftile = *fn; *fn = ftile_hook; } return; }   /* (mods_override has none) */
    if (addr == 0x0205CE) { if (*fn != vaddr_trace) { orig_vaddr = *fn; *fn = vaddr_trace; } return; }
    if (addr == 0x020496) { *fn = host_wait_vblank; return; }
    if (addr == 0x01FB80 && mods_enabled) { if (*fn != pause_loop) { orig_pause_loop = *fn; *fn = pause_loop; } return; }
    mods_override(addr, fn);
}

/* ------------------------------------------------------------------ main */
static int button(const char *s)
{
    static const char *names[] = {"up", "down", "left", "right", "a", "b", "c", "start"};
    int i;
    for (i = 0; i < 8; i++) if (!strcmp(s, names[i])) return 1 << i;
    fprintf(stderr, "unknown button %s\n", s); exit(1);
}

/* The port is translated from the September 1993 ROM and uses its addresses everywhere. Refuse the
   August 1993 ROM (a different revision: code moved and changed) with a clear message, and warn
   about any other ROM (patched, hacked or unknown) but still try it. */
static uint32_t crc32_of(const uint8_t *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu; size_t i; int k;
    for (i = 0; i < n; i++) { c ^= p[i]; for (k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1))); }
    return ~c;
}

static void rom_message(const char *title, const char *text)
{
    fprintf(stderr, "%s: %s\n", title, text);
#ifdef G4_SDL
    if (!getenv("G4HIDDEN"))                            /* G4HIDDEN (test aid): no box on the desktop */
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, title, text, NULL);
#endif
}

static void rom_check(const char *path, long size)
{
    uint32_t crc = crc32_of(g4_mem, 0x100000);
    char text[512];
    if (size == 0x100000 && crc == 0xF9D60510u) return;              /* September 1993: the right one */
    if (size == 0x100000 && crc == 0x3BF46DCEu) {
        snprintf(text, sizeof text, "%s is the August 1993 version of Gauntlet 4, which this program "
                 "does not support.\n\nPlease use the September 1993 version "
                 "(1,048,576 bytes, CRC32 f9d60510).", path);
        rom_message("Wrong Gauntlet 4 version", text);
        exit(1);
    }
    snprintf(text, sizeof text, "%s is not the September 1993 Gauntlet 4 ROM this program was made from "
             "(found %ld bytes, CRC32 %08x; expected 1,048,576 bytes, CRC32 f9d60510).\n\n"
             "It will try to run it anyway, but it may glitch or crash.", path, size, (unsigned)crc);
    rom_message("Unrecognised ROM", text);
}

/* SESSION LOG (user 2026-12-15: "Do we have session logging? If not, probably should."): a game started from the
   launcher writes everything it prints (stderr: start-up, ROM check, data files, levels, online, errors) to
   ghost_log.txt next to the program -- on Windows those messages had nowhere to go. The previous session's log is kept
   as ghost_log_prev.txt (a crash is not lost by starting again). The file starts with the version, the date and time
   and the options; it ends with "session ended" -- or "CRASHED" when the program fails, so a log with neither line
   means it was killed. The online restart (host_relaunch) carries --log on and adds to the same file. Runs started
   by hand (tests) log only with --log FILE. */
static int session_log_on;
static void session_time(char *out, size_t n)
{
    time_t t = time(NULL); struct tm *lt = localtime(&t);
    if (!lt || !strftime(out, n, "%Y-%m-%d %H:%M:%S", lt)) snprintf(out, n, "?");
}
static void session_log_end(void)
{
    char tm[32];
    if (!session_log_on) return;
    session_time(tm, sizeof tm);
    fprintf(stderr, "session ended %s (frame %ld)\n", tm, frame_no);
}
static void session_log_crash(int sig)
{
    const char *what = sig == SIGSEGV ? "memory access fault" : sig == SIGFPE ? "arithmetic fault" : sig == SIGILL ? "illegal instruction" : sig == SIGABRT ? "abort" : "signal";
    char tm[32];
    session_time(tm, sizeof tm);
    fprintf(stderr, "CRASHED %s: %s (signal %d) at frame %ld\n", tm, what, sig, frame_no);
    session_log_on = 0;                                  /* (no "session ended" after it) */
    signal(sig, SIG_DFL); raise(sig);
}
static void session_log_open(const char *path, int append, int argc, char **argv)
{
    char tm[32], prev[1200]; const char *dot = strrchr(path, '.'); int a;
    if (session_log_on || !path || !path[0]) return;
    if (!append) {                                       /* keep the last session as ..._prev.txt */
        snprintf(prev, sizeof prev, "%.*s_prev%s", dot ? (int)(dot - path) : (int)strlen(path), path, dot ? dot : "");
        remove(prev); rename(path, prev);
    }
    if (!freopen(path, append ? "a" : "w", stderr)) return;
    setvbuf(stderr, NULL, _IONBF, 0);
    session_log_on = 1;
    session_time(tm, sizeof tm);
    fprintf(stderr, "%sGhost %s session log, %s %s%s\n", append ? "\n" : "", GHOST_VERSION, append ? "continued" : "started", tm,
#ifdef _WIN32
            " (Windows)"
#else
            " (Linux)"
#endif
            );
    if (argc > 1) { fprintf(stderr, "options:"); for (a = 2; a < argc; a++) fprintf(stderr, " %s", argv[a]); fprintf(stderr, "\n"); }
    atexit(session_log_end);
    signal(SIGSEGV, session_log_crash); signal(SIGFPE, session_log_crash); signal(SIGILL, session_log_crash); signal(SIGABRT, session_log_crash);
}
void host_quit(void)                                     /* EXIT GAME (SELECT PLAY): as closing the window */
{
#ifdef G4_SDL
    SDL_Quit();
#endif
    exit(0);
}
int main(int argc, char **argv)
{
    const char *upscale_dir = NULL, *progress_file = NULL;   /* --build-upscaled DIR, --progress FILE */
    FILE *f; int i, net_mode = 0, net_port = 0, net_want = 2, net_want_seat = 0, online_start = 0; char net_addr[256]; const char *colours_file = NULL, *g2_file = NULL;
    setvbuf(stderr, NULL, _IONBF, 0);                    /* messages at once, also into a pipe (Windows) */
    net_fine_timing();                                   /* (Windows: sleeps of 1 ms, not 15.6; see g4net.cpp) */
    if (argc == 2 && !strcmp(argv[1], "--version")) { printf("Ghost %s\n", GHOST_VERSION); return 0; }
    if (argc == 4 && !strcmp(argv[1], "--music-wav")) return music_to_wav(argv[2], argv[3]);   /* no ROM needed */
    if (argc == 4 && !strcmp(argv[1], "--zip-pack")) {      /* a pack folder -> one zip (g4pack.cpp); no ROM needed */
        char m[300]; int r = pack_zip_folder(argv[2], argv[3], m, sizeof m); fprintf(stderr, "%s\n", m); return r < 0; }
    if (argc == 3 && !strcmp(argv[1], "--scan")) return launch_scan_cli(argv[2]);              /* launcher: ROM finder */
    if (argc == 4 && !strcmp(argv[1], "--build-mazes")) {   /* data step (test): arcade_g2.json from a ROM folder */
        static launch_roms r; launch_scan(argv[2], &r);
        return data_g2_mazes_json(&r, argv[3]) ? 0 : 1;
    }
    if (argc == 4 && !strcmp(argv[1], "--sfx-wavs")) return data_g2_sfx_wavs(argv[2], argv[3]) ? 0 : 1;
    if (argc == 3 && !strcmp(argv[1], "--chd-check")) {   /* test: decode every block of a CHD and check its CRC */
        chd *cc = chd_open(argv[2]); int bad;
        if (!cc) { fprintf(stderr, "not a CHD this reader handles\n"); return 1; }
        bad = chd_check_all(cc, NULL); chd_close(cc);
        printf("%d blocks failed\n", bad); return bad ? 1 : 0;
    }
    if (argc == 4 && !strcmp(argv[1], "--disc-voice")) return mat_disc_g2_voice(argv[2], argv[3]) ? 0 : 1;   /* test: from a MAT2 disc */
    if (argc == 4 && !strcmp(argv[1], "--disc-sfx")) return mat_disc_g2_sfx(argv[2], argv[3]) ? 0 : 1;
    if (argc == 4 && !strcmp(argv[1], "--build-sfx")) { static launch_roms r; launch_scan(argv[2], &r); return data_g2_sfx(launch_zip_for(&r, "136043-1120.16r"), launch_zip_for(&r, "136043-1119.16s"), argv[3], 74) ? 0 : 1; }
    if (argc == 5 && !strcmp(argv[1], "--build-nes")) return data_nes_levels(argv[2], argv[3], argv[4]) ? 0 : 1;   /* NESROM G4ROM OUT */
    if (argc == 5 && !strcmp(argv[1], "--build-nes-music")) return data_nes_music(argv[2], argv[3], argv[4]) ? 0 : 1;   /* NESROM G4ROM OUT */
    if (argc == 4 && !strcmp(argv[1], "--build-g3")) { static launch_roms r; launch_scan(argv[2], &r); fprintf(stderr, "Atari side 2: %s\nDeeper Dungeons: %s\n", r.atr_orig[0] ? r.atr_orig : "-", r.atr_dd[0] ? r.atr_dd : "-"); return data_g3_levels(&r, argv[3]) ? 0 : 1; }
    if (argc == 4 && !strcmp(argv[1], "--build-levels")) { static launch_roms r; launch_scan(argv[2], &r); return data_g2_levels(&r, argv[3]) ? 0 : 1; }
    if (argc == 5 && !strcmp(argv[1], "--build-all-colours")) {   /* test: both parts of arcade_colours.txt */
        static launch_roms r; launch_scan(argv[2], &r);
        return data_g1_colours(&r, argv[4]) && data_g2_colours(&r, argv[3], argv[4]) ? 0 : 1;
    }
    if (argc == 4 && !strcmp(argv[1], "--build-attract")) { static launch_roms r; launch_scan(argv[2], &r); return data_g2_attract(&r, argv[3], NULL) ? 0 : 1; }
    if (argc == 3 && !strcmp(argv[1], "--dragons")) { static launch_roms r; launch_scan(argv[2], &r); return data_g2_dragons_check(&r) ? 0 : 1; }
    if (argc == 3 && !strcmp(argv[1], "--g2-walls-probe")) { extern int data_g2_walls_probe(const launch_roms *); static launch_roms r; launch_scan(argv[2], &r); return data_g2_walls_probe(&r) ? 0 : 1; }   /* test aid */
    if (argc == 4 && !strcmp(argv[1], "--build-sprites")) { static launch_roms r; launch_scan(argv[2], &r); return data_g2_sprites(&r, argv[3]) ? 0 : 1; }
    if (argc == 5 && !strcmp(argv[1], "--build-colours")) { static launch_roms r; launch_scan(argv[2], &r); return data_g2_colours(&r, argv[3], argv[4]) ? 0 : 1; }
    if (argc == 4 && !strcmp(argv[1], "--build-speech"))   /* data step (test): g2_speech.bin from a gauntlet2.zip */
        return data_speech(argv[2], argv[2], argv[3]) ? 0 : 1;
    if (argc < 2 || !strcmp(argv[1], "--launcher")) {     /* no ROM given: the launcher picks one (g4launch.cpp) */
        static launch_choice ch; static char *av[64], port_arg[16], join_arg[300];
        char base[1024]; const char *slash = strrchr(argv[0], '/'), *bs = strrchr(argv[0], '\\');
        int n = 0;
        if (bs > slash) slash = bs;
        snprintf(base, sizeof base, "%.*s", slash ? (int)(slash - argv[0] + 1) : 0, argv[0]);
        {   static char lp[1200]; snprintf(lp, sizeof lp, "%sghost_log.txt", base);   /* SESSION LOG: launcher + game */
            if (!getenv("G4NOSESSIONLOG")) session_log_open(lp, 0, 0, NULL); }   /* (test aid: G4NOSESSIONLOG=1 none) */
        if (!launch_run(base, &ch)) return 0;
        fprintf(stderr, "launcher: start %s (mode %d)\n", ch.rom, ch.mode);
        av[n++] = argv[0]; av[n++] = ch.rom; av[n++] = "--window"; av[n++] = "--frames"; av[n++] = "0";
        {   static char vm[8], ve[8], vv[8];
            snprintf(vm, sizeof vm, "%d", ch.vol_music); snprintf(ve, sizeof ve, "%d", ch.vol_sfx); snprintf(vv, sizeof vv, "%d", ch.vol_voice);
            /* (no --nomusic for volume 0 any more: the game watches the volume, so turning it up in the pause menu brings the music) */
            av[n++] = "--music-volume"; av[n++] = vm; av[n++] = "--sfx-volume"; av[n++] = ve; av[n++] = "--voice-volume"; av[n++] = vv; }
        {   static char res[32]; static const char *disp[3] = {"window", "fullscreen", "borderless"}, *asp[4] = {"4:3", "square", "stretch", "sharp"};
            snprintf(res, sizeof res, "%dx%d", launch_resolutions[ch.res][0], launch_resolutions[ch.res][1]);
            av[n++] = "--resolution"; av[n++] = res; av[n++] = "--display"; av[n++] = (char *)disp[ch.display];
            av[n++] = "--aspect"; av[n++] = (char *)asp[ch.aspect];
            if (ch.pack[0]) { av[n++] = "--pack"; av[n++] = ch.pack; }
            if (ch.wide) av[n++] = "--widescreen";
            if (ch.panel) av[n++] = "--compact-panel";
            if (ch.wrap) av[n++] = "--screen-wrap";
            if (ch.split) av[n++] = "--split-screen"; }
        {   static char sb[16], dl[16], ml[1200], td[1200];   /* (user 2026-12-06: the old .bat files' jobs, from the launcher) */
            if (ch.teamplayer) av[n++] = "--teamplayer";
            av[n++] = (char *)"--pads-background"; av[n++] = (char *)(ch.pads_bg ? "on" : "off");
            if (ch.sound_ms > 0) { snprintf(sb, sizeof sb, "%d", ch.sound_ms); av[n++] = "--sound-buffer"; av[n++] = sb; }
            if (ch.net_delay > 0) { snprintf(dl, sizeof dl, "%d", ch.net_delay); av[n++] = "--delay"; av[n++] = dl; }
            if (ch.music_log) { snprintf(ml, sizeof ml, "%smusic_log.txt", base); av[n++] = "--music-log"; av[n++] = ml; }
            if (ch.frame_log) { static char fl[1200]; snprintf(fl, sizeof fl, "%sframe_log.txt", base); av[n++] = (char *)"--frame-log"; av[n++] = fl; }
            if (ch.dump_tiles) { snprintf(td, sizeof td, "%stiles_dump", base); 
#ifdef G4_SDL
                SDL_CreateDirectory(td);
#endif
                av[n++] = "--dump-tiles"; av[n++] = td; } }
        if (session_log_on) { static char lp2[1200]; snprintf(lp2, sizeof lp2, "%sghost_log.txt", base); av[n++] = (char *)"--log"; av[n++] = lp2; }
        if (ch.mode == LAUNCH_HOST) { snprintf(port_arg, sizeof port_arg, "%d", ch.players); av[n++] = "--host"; av[n++] = "47100"; av[n++] = "--players"; av[n++] = port_arg; }
        if (ch.mode == LAUNCH_JOIN) { snprintf(join_arg, sizeof join_arg, "%s%s", ch.join, strchr(ch.join, ':') ? "" : ":47100"); av[n++] = "--join"; av[n++] = join_arg; }
        av[n] = NULL; argc = n; argv = av;
        if (session_log_on) { int a; fprintf(stderr, "options:"); for (a = 2; a < argc; a++) fprintf(stderr, " %s", argv[a]); fprintf(stderr, "\n"); }
    }
    for (i = 2; i + 1 < argc; i++) if (!strcmp(argv[i], "--log")) session_log_open(argv[i + 1], 1, argc, argv);   /* (already open from the
                                                           launcher: nothing; the online restart / by hand: add to it) */
    {   const char *slash = strrchr(argv[0], '/'), *bs = strrchr(argv[0], '\\');
        if (bs > slash) slash = bs;
        snprintf(launch_base, sizeof launch_base, "%.*s", slash ? (int)(slash - argv[0] + 1) : 0, argv[0]);
        snprintf(mods_base, sizeof mods_base, "%s", launch_base);
        launch_load_volumes(launch_base, &audio_vol_music, &audio_vol_sfx, &audio_vol_voice);   /* (options below win) */
        {   char ms[128] = ""; launch_load_music_set(launch_base, ms, sizeof ms); mods_music_set(ms); }
        mods_walls16 = launch_load_walls16(launch_base);
        if (getenv("G4WALLS16")) mods_walls16 = atoi(getenv("G4WALLS16")) != 0; }   /* (test aid: 0 arcade, 1 16-bit) */
    g4_mem = (uint8_t *)calloc(1, 0x1000000);
    f = fopen(argv[1], "rb");
    if (!f || fread(g4_mem, 1, 0x100000, f) == 0) {
        char text[512];
        snprintf(text, sizeof text, "Could not read the ROM %s.\n\nPut your Gauntlet 4 ROM (September 1993 "
                 "version) next to ghost.exe and name it gauntlet4.bin.", argv[1]);
        rom_message("ROM not found", text);
        return 1;
    }
    fseek(f, 0, SEEK_END);
    rom_check(argv[1], ftell(f));
    fclose(f);
    for (i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--frames") && i + 1 < argc) max_frames = atol(argv[++i]);
        else if (!strcmp(argv[i], "--teamplayer")) teamplayer = 1;
        else if (!strcmp(argv[i], "--log") && i + 1 < argc) i++;   /* (opened above) */
        else if (!strcmp(argv[i], "--frame-log") && i + 1 < argc) {   /* launcher Tools: frame times, for slowdowns */
            if ((frame_log_f = fopen(argv[++i], "w"))) {
                int a; fprintf(frame_log_f, "Ghost %s frame log. Started with:", GHOST_VERSION);
                for (a = 2; a < argc; a++) if (strcmp(argv[a], "--frame-log")) fprintf(frame_log_f, " %s", a > 0 && !strcmp(argv[a - 1], "--frame-log") ? "(this file)" : argv[a]);
                fprintf(frame_log_f, "\nEvery line covers 120 frames (2 seconds); full speed is 59.9 fps.\n");
            }
        }
        else if (!strcmp(argv[i], "--pads-background") && i + 1 < argc) pads_background = strcmp(argv[++i], "off") != 0;
        else if (!strcmp(argv[i], "--sound-buffer") && i + 1 < argc) sound_buffer_ms = atoi(argv[++i]);   /* ms (launcher Audio) */
        else if (!strcmp(argv[i], "--music-log") && i + 1 < argc) {   /* launcher Tools: the music tracks, by number */
            FILE *ml = fopen(argv[++i], "w");
            if (ml) { setvbuf(ml, NULL, _IONBF, 0); fprintf(ml, "Music tracks the game starts (name an MP3 music\\g4_XX.mp3 after the number):\n"); mods_music_log = ml; }
        }
        else if (!strcmp(argv[i], "--wav") && i + 1 < argc) wav_open(argv[++i]);
        else if (!strcmp(argv[i], "--extract-music") && i + 1 < argc) extract_music_start(argv[++i]);
        else if (!strcmp(argv[i], "--progress") && i + 1 < argc) { progress_file = argv[i + 1]; extract_progress_file(argv[++i]); }
        else if (!strcmp(argv[i], "--build-upscaled") && i + 1 < argc) upscale_dir = argv[++i];   /* the Upscaled pack (g4upscale.cpp) */
        else if (!strcmp(argv[i], "--nosound")) no_sound = 1;
        else if (!strcmp(argv[i], "--nomusic")) mods_no_music = 1;
        else if (!strcmp(argv[i], "--resolution") && i + 1 < argc) { int w, h; if (sscanf(argv[++i], "%dx%d", &w, &h) == 2 && w >= 320 && h >= 224) { video_w = w; video_h = h; } }
        else if (!strcmp(argv[i], "--display") && i + 1 < argc) { const char *v = argv[++i]; video_display = !strcmp(v, "fullscreen") ? 1 : !strcmp(v, "borderless") ? 2 : 0; }
        else if (!strcmp(argv[i], "--aspect") && i + 1 < argc) { const char *v = argv[++i]; video_aspect = !strcmp(v, "square") ? 1 : !strcmp(v, "stretch") ? 2 : !strcmp(v, "sharp") ? 3 : 0; }
        else if (!strcmp(argv[i], "--pack") && i + 1 < argc) snprintf(video_pack, sizeof video_pack, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--widescreen")) video_wide = 1;
        else if (!strcmp(argv[i], "--compact-panel")) video_compact = 1;
        else if (!strcmp(argv[i], "--screen-wrap")) opt_screen_wrap = 1;
        else if (!strcmp(argv[i], "--split-screen")) opt_split = 1;
        else if (!strcmp(argv[i], "--dump-tiles") && i + 1 < argc) pack_dump_open(argv[++i]);
        else if (!strcmp(argv[i], "--music-volume") && i + 1 < argc) audio_vol_music = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--music-set") && i + 1 < argc) mods_music_set(argv[++i]);   /* ("original", a folder in "music") */
        else if (!strcmp(argv[i], "--sfx-volume") && i + 1 < argc) audio_vol_sfx = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--voice-volume") && i + 1 < argc) audio_vol_voice = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--original")) mods_enabled = 0;
        else if (!strcmp(argv[i], "--arcade-colours")) arcade_colours = 1;
        else if (!strcmp(argv[i], "--level-set") && i + 1 < argc) {
            const char *set = argv[++i];
            if (!strcmp(set, "gauntlet2")) level_set_g2 = 1;
            else if (!strcmp(set, "gauntlet3") || !strcmp(set, "deeper")) level_set_g2 = level_set_g3 = 1;
            else if (strcmp(set, "gauntlet4")) { fprintf(stderr, "--level-set gauntlet4 | gauntlet2 | gauntlet3\n"); return 1; }
        }
        else if (!strcmp(argv[i], "--g2-levels") && i + 1 < argc) g2_file = argv[++i];
        else if (!strcmp(argv[i], "--colours-file") && i + 1 < argc) colours_file = argv[++i];
        else if (!strcmp(argv[i], "--host") && i + 1 < argc) net_port = atoi(argv[++i]), net_mode = 1;
        else if (!strcmp(argv[i], "--players") && i + 1 < argc) net_want = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--seat") && i + 1 < argc) net_want_seat = atoi(argv[++i]);   /* joiner: 1-3 (2P-4P) */
        else if (!strcmp(argv[i], "--online-start")) online_start = 1;
        else if (!strcmp(argv[i], "--delay") && i + 1 < argc) net_delay = atoi(argv[++i]), net_delay_fixed = 1;
        else if (!strcmp(argv[i], "--join") && i + 1 < argc) {
            char *colon; net_mode = 2;
            snprintf(net_addr, sizeof net_addr, "%s", argv[++i]);
            colon = strrchr(net_addr, ':');
            if (!colon) { fprintf(stderr, "--join HOST:PORT\n"); return 1; }
            *colon = 0; net_port = atoi(colon + 1);
        }
        else if (!strcmp(argv[i], "--window")) { use_window = 1; if (max_frames == 600) max_frames = 0; }
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) outdir = argv[++i];
        else if (!strcmp(argv[i], "--shot") && i + 1 < argc) {
            char *p = argv[++i];
            while (*p && nshots < 64) { shots[nshots++] = (int)strtol(p, &p, 10); if (*p == ',') p++; }
        } else if (!strcmp(argv[i], "--press") && i + 1 < argc && npresses < 1024) {
            char b[16]; int from, to, player = 1; const char *spec = argv[++i];
            if (spec[0] >= '1' && spec[0] <= '4' && spec[1] == ':') { player = spec[0] - '0'; spec += 2; }
            if (sscanf(spec, "%15[a-z]@%d-%d", b, &from, &to) != 3) { fprintf(stderr, "bad --press %s\n", argv[i]); return 1; }
            presses[npresses].button = button(b); presses[npresses].from = from; presses[npresses].to = to;
            presses[npresses].player = player - 1; npresses++;
        }
    }
    if (upscale_dir) {                                   /* --build-upscaled DIR: the Upscaled pack from this ROM, then the
                                                            rest (the launcher runs it with --extract-music in the background) */
        FILE *rf = fopen(argv[1], "rb"); uint8_t *rb; long rn;
        if (!rf) return 1;
        fseek(rf, 0, SEEK_END); rn = ftell(rf); fseek(rf, 0, SEEK_SET);
        rb = (uint8_t *)malloc((size_t)rn);
        if (!rb || fread(rb, 1, (size_t)rn, rf) != (size_t)rn) { fclose(rf); return 1; }
        fclose(rf);
        if (!pack_build_upscaled(rb, (size_t)rn, upscale_dir, progress_file)) fprintf(stderr, "upscaled pack: FAILED\n");
        free(rb);
        if (!extract_music_active) return 0;
    }
    if (getenv("G4MAXFRAMES")) max_frames = atol(getenv("G4MAXFRAMES"));
    if (getenv("G4YMLOG") && (ymlog = fopen(getenv("G4YMLOG"), "w"))) audio_write_hook = ymlog_write;   /* test aid: stop after N frames */
    if (!strcmp(video_pack, "upscaled") && !upscale_dir) {   /* an Upscaled pack made before 2026-12-16 (Scale2x, no "enlarger = xbr"
                                                            line): made again here with xBR, under a second */
        char pt[1400]; FILE *pf; int fresh = 0;
        snprintf(pt, sizeof pt, "%spacks/upscaled/pack.txt", launch_base);
        if ((pf = fopen(pt, "r"))) { char ln[256]; while (fgets(ln, sizeof ln, pf)) if (strstr(ln, "enlarger") && strstr(ln, "xbr")) fresh = 1; fclose(pf); }
        else fresh = 1;                                  /* (no pack there: nothing to remake) */
        if (!fresh) {
            FILE *rf = fopen(argv[1], "rb"); uint8_t *rb = NULL; long rn = 0;
            if (rf) { fseek(rf, 0, SEEK_END); rn = ftell(rf); fseek(rf, 0, SEEK_SET);
                if (rn > 0 && (rb = (uint8_t *)malloc((size_t)rn)) && fread(rb, 1, (size_t)rn, rf) != (size_t)rn) { free(rb); rb = NULL; }
                fclose(rf); }
            snprintf(pt, sizeof pt, "%spacks/upscaled", launch_base);
            fprintf(stderr, "upscaled pack: older enlarger, making it again\n");
            if (!rb || !pack_build_upscaled(rb, (size_t)rn, pt, NULL)) fprintf(stderr, "upscaled pack: FAILED\n");
            free(rb);
        }
    }
    if (video_pack[0]) pack_open(launch_base, video_pack);   /* a graphics pack (g4pack.cpp) */
    pack_info_on = pack_scale > 0 || pack_dumping;
    port[0].th = port[0].tr = port[1].th = port[1].tr = 1;    /* lines float high until driven */
    audio_init();
    audio_debug = getenv("G4SNDDEBUG") != NULL;
    if (mods_enabled) {                                  /* Gauntlet II level set: given file, else next to the program;
                                                            without one the Level Set option does not appear */
        int ok = 0;
        if (g2_file) { if (!mods_load_g2(g2_file)) return 1; ok = 1; }
        else {
            FILE *t = fopen("gauntlet2_levels.bin", "rb");
            if (t) { fclose(t); ok = mods_load_g2("gauntlet2_levels.bin"); }
            else {
                char path[1024]; const char *slash = strrchr(argv[0], '/'), *bs = strrchr(argv[0], '\\');
                if (bs > slash) slash = bs;
                snprintf(path, sizeof path, "%.*sgauntlet2_levels.bin", slash ? (int)(slash - argv[0] + 1) : 0, argv[0]);
                if ((t = fopen(path, "rb"))) { fclose(t); ok = mods_load_g2(path); }
            }
        }
        {   /* GAUNTLET III (the Atari 8-bit mazes): next to the game, else next to the program */
            FILE *t = fopen("gauntlet3_levels.bin", "rb"); int ok3 = 0;
            if (t) { fclose(t); ok3 = mods_load_g3("gauntlet3_levels.bin"); }
            else {
                char path[1024]; const char *slash = strrchr(argv[0], '/'), *bs = strrchr(argv[0], '\\');
                if (bs > slash) slash = bs;
                snprintf(path, sizeof path, "%.*sgauntlet3_levels.bin", slash ? (int)(slash - argv[0] + 1) : 0, argv[0]);
                if ((t = fopen(path, "rb"))) { fclose(t); ok3 = mods_load_g3(path); }
            }
            {   /* GAUNTLET III, the NES quest: nes_levels.bin, same places */
                FILE *tn = fopen("nes_levels.bin", "rb");
                if (tn) { fclose(tn); mods_load_nes("nes_levels.bin"); }
                else {
                    char path[1024]; const char *slash = strrchr(argv[0], '/'), *bs = strrchr(argv[0], '\\');
                    if (bs > slash) slash = bs;
                    snprintf(path, sizeof path, "%.*snes_levels.bin", slash ? (int)(slash - argv[0] + 1) : 0, argv[0]);
                    if ((tn = fopen(path, "rb"))) { fclose(tn); mods_load_nes(path); }
                }
            }
            {   /* the NES Gauntlet's music (Battle Mode's shuffle): nes_music.bin, same places */
                FILE *tm = fopen("nes_music.bin", "rb");
                if (tm) { fclose(tm); mods_load_nes_music("nes_music.bin"); }
                else {
                    char path[1024]; const char *slash = strrchr(argv[0], '/'), *bs = strrchr(argv[0], '\\');
                    if (bs > slash) slash = bs;
                    snprintf(path, sizeof path, "%.*snes_music.bin", slash ? (int)(slash - argv[0] + 1) : 0, argv[0]);
                    if ((tm = fopen(path, "rb"))) { fclose(tm); mods_load_nes_music(path); }
                }
            }
            if (level_set_g3) {
                if (!ok3) { fprintf(stderr, "level set: gauntlet3_levels.bin not found\n"); return 1; }
                mods_use_g3();
                ok = 1;
            }
        }
        if (!ok) {
            if (level_set_g2) { fprintf(stderr, "level set: gauntlet2_levels.bin not found\n"); return 1; }
        }
    } else level_set_g2 = 0;
    mods_init();                                         /* before the online ROM check: it covers the extras */
    if (mods_enabled) {                                  /* arcade colours: given file, else next to the program */
        if (colours_file) arcade_colours_load(colours_file);
        else {
            char path[1024]; const char *slash = strrchr(argv[0], '/'), *bs = strrchr(argv[0], '\\');
            if (bs > slash) slash = bs;
            arcade_colours_load("arcade_colours.txt");
            if (!n_ac && slash) { snprintf(path, sizeof path, "%.*sarcade_colours.txt", (int)(slash - argv[0] + 1), argv[0]); arcade_colours_load(path); }
        }
    }
    if (use_window) window_open();
    rom_hash_value = hash_bytes(hash_bytes(hash_bytes(2166136261u, g4_mem, 0x100000), g4_mem + 0x380000, mods_g2_size()), g4_mem + 0x300000, mods_g3_size()) ^ (mods_nes_size() ? hash_bytes(2166136261u, g4_mem + 0x280000, mods_nes_size()) : 0)
                    ^ (mods_nes_music_size() ? hash_bytes(2166136261u ^ 0x5A5A, g4_mem + NES_MUSIC_AT, mods_nes_music_size()) : 0);
    saved_argc = argc; saved_argv = argv;                 /* (host_relaunch) */
    if (net_mode) {
        uint32_t h = rom_hash_value;                     /* the level set must match too */
        net_idle = net_wait_events;
        mods_shop_mine(net_upg_mine);                    /* this player's shop upgrades travel with them */
        if (net_mode == 1) net_host(net_port, net_want, h); else net_join(net_addr, net_port, h, net_want_seat);
        if (getenv("G4MODDEBUG")) { int q, k; for (q = 0; q < 4; q++) { fprintf(stderr, "net: seat %d shop upgrades", q); for (k = 0; k < NET_UPG; k++) fprintf(stderr, " %d", net_upg[q][k]); fprintf(stderr, "\n"); } }
        if (net_teamplayer) teamplayer = 1;
        if (online_start && getenv("G4ONLINEPRESS") && npresses < 32) {   /* test aid: one press after the restart */
            char b[16]; int from, to;
            if (sscanf(getenv("G4ONLINEPRESS"), "%15[a-z]@%d-%d", b, &from, &to) == 3) {
                presses[npresses].button = button(b); presses[npresses].from = from; presses[npresses].to = to; presses[npresses].player = 0; npresses++;
            }
        }
        if (online_start && net_player == 0 && npresses < 32) {   /* restarted from the lobby: the host's Start
                                                                     skips the title (it travels to everyone) */
            presses[npresses].button = P_START; presses[npresses].from = 400; presses[npresses].to = 403; presses[npresses].player = 0; npresses++;
        }
        if (use_window) window_title();
    }
    g4_io.read = io_read; g4_io.write = io_write;
    g4_host_override = override;
    cpu.a[7] = rd32(0); cpu.sr = 0x2700;
    g4_entry(&cpu);                                      /* reset: never returns; run_frame exits */
    return 0;
}
