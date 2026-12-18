/*
 * g4mods.cpp -- optional extras for the native Gauntlet 4 host, outside the original game.
 * All of them are off with --original. Nothing here changes the translated code: the extras
 * are new data written into unused ROM space (0xFC000-0xFDFFF, zeros in the cartridge) and
 * C routines reached through the dispatcher's override hook.
 *
 * START LEVEL (Arcade and Record): an Options item "Start Level  1 / 8".
 *   The Options screen (0x23F52) reads a per-mode table at 0x24096 -> {items, change
 *   handlers, draw routines, English labels, Japanese labels}. Since the OPTIONS SPLIT (2026-12-02,
 *   see mods_init) Arcade's table is its own five items + Start Level, Record's Start Level alone.
 *   (Ten items would not fit below the OPTIONS box -- rows 7-26 are labels/values, row 26 "PRESS
 *   START TO RETURN" -- so the item list (0x244DE) starts one row higher, on row 6, with ten.)
 *   Effect, both through the game's own level-8 step (arcade_next 0xF06, wrapped so that it
 *   takes the real map 8 instead of the game's random / last-game map): Arcade -- after
 *   setup_arcade (0xC26) the level counter is set to 7, then arcade_next; Record -- the new
 *   record's level counter (+$1AA) is set to 7 after 0x17B2C chose it, and 0x17A70 continues
 *   it like a record at level 7.
 *   Music: Arcade starts its song only on level 1 (0x28AE) and plays it on; a level-8 start
 *   runs that once as on level 1 (0x288E wrapper).
 */
#include <mutex>
#include <atomic>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <stdlib.h>
#include <math.h>
#include "../c/g4_m68k.h"
#include "nesmusic.h"
#include "g4mods.h"
#include "g4pack.h"
#include "g4net.h"
#include <time.h>
#include "nesquest.h"

int mods_enabled = 1;
static char map_label[24];                               /* MAP LABEL (user 2026-12-01: "a debug info line on the lower-right
                                                           corner of the status bar that shows what map is currently
                                                           displayed"): set with each "level N ->" line; display only */
const char *mods_map_label(void) { return map_label; }
static int start_level8;                 /* the option; changed only through the menu, so online
                                            every copy changes it on the same frame */
static uint32_t str_ult_off, str_ult_on, str_ult_locked;
static int g3_alt_music;                 /* Quest Options "GIII Music": 1 = the NES tunes in GAUNTLET III's Labyrinths */
static uint32_t str_g3m_g4, str_g3m_nes;
static int ult_on[2];                    /* Ultimate Challenge switched on: [0] GAUNTLET IV, [1] GAUNTLET III (Quest Options) */
extern int quest_nes;                    /* SELECT GAME in Quest: GAUNTLET III (the NES quest; defined below) */
static uint32_t g2t_str_lbl, g2t_str_no, g2t_line[8];   /* the combined sound test (see sound_test) */
enum { ORB_NONE, ORB_SHUT, ORB_FIGHT, ORB_OPEN, ORB_TAKEN, ORB_GONE, ORB_DRAGON2, ORB_DRAGON2_WON, ORB_EPILOGUE,
       ORB_END2 };
static int orb_state, g3_ending;                         /* GAUNTLET III's Vault finale (see orb_enter) */

/* ------------------------------------------------------------------ addresses */
enum {
    DATA        = 0x0FC000,              /* new tables and strings */
    FN_LEVEL_CHANGE = 0x0FD000,          /* "routines": addresses only, run by the override hook */
    FN_LEVEL_DRAW   = 0x0FD010,
    FN_ULT_CHANGE   = 0x0FD060,          /* Quest Options: Ultimate Challenge (SHOP, user 2026-11-30) */
    FN_ULT_DRAW     = 0x0FD070,
    FN_HERO_TEST    = 0x0FD080,          /* OPTIONS (MODE SELECT): Hero Test, Screen Test (user 2026-12-02) */
    FN_SCREEN_TEST  = 0x0FD090,
    FN_STATS        = 0x0FD0A0,          /* OPTIONS: Statistics (user 2026-12-04, Gauntlet II's service mode) */
    FN_RESET_CHANGE = 0x0FD0B0,          /* OPTIONS: Reset High Scores / Restore Default Options (user 2026-12-04) */
    FN_RESET_DRAW   = 0x0FD0C0,
    FN_RESET_CHANGE2 = 0x0FD0D0,         /* (the second: Restore Default Options) */
    FN_RESET_DRAW2  = 0x0FD0E0,
    FN_G3MUS_CHANGE = 0x0FD0F0,          /* Quest Options: GIII Music (user 2026-12-09) */
    FN_G3MUS_DRAW   = 0x0FD100,
    OPT_TABLE   = 0x024096,              /* per mode: pointer to {items, a2, a3, d6, d7} */
    ARCADE_OPT  = 0x0240A6,
    SHARED_OPT  = 0x0240DE
};

static uint32_t here;                    /* next free byte in DATA */
char mods_base[1024];                    /* the program's folder (g4host.cpp sets it) */
static uint32_t put_string(const char *s)
{
    uint32_t a = here;
    do wr8(here++, (uint8_t)*s); while (*s++);
    here = (here + 1) & ~1u;
    return a;
}
static uint32_t put_long(uint32_t v) { uint32_t a = here; wr32(here, v); here += 4; return a; }

static uint32_t opt_general;             /* the OPTIONS table of MODE SELECT (general_options) */
/* an Options table of n items: {n, change handlers, draw routines, English labels, Japanese labels} */
static uint32_t opt_table(int n, const uint32_t *ch, const uint32_t *dr, const uint32_t *en, const uint32_t *ja)
{
    const uint32_t *col[4] = {ch, dr, en, ja}; uint32_t tab[4], t; int i, k;
    for (i = 0; i < 4; i++) { tab[i] = here; for (k = 0; k < n; k++) put_long(col[i][k]); }
    t = put_long((uint32_t)n);
    for (i = 0; i < 4; i++) put_long(tab[i]);
    return t;
}
static uint32_t str_label_en, str_label_ja, str_1, str_8, str_g4, str_g2, str_g3_1, str_g3_8, str_mx_1, str_mx_8;
static int g2_count, g2_versions = 1;
static uint32_t g2_base = 0x380000;                  /* the level file in use: Gauntlet II (0x380000) or */
#define G2_BASE g2_base                               /* GAUNTLET III (0x300000), switched on SELECT GAME */
int level_set_g2, level_set_g3; static uint32_t g2_end;
static int mix_last;
static char banner[48]; static long banner_until;     /* the play-area message and until when */
static long cur_frame;                                 /* frame number from mods_after_vblank */
static int level_mix;                                 /* FULL RANDOMIZER (Arcade): level_set_g2/g3 change per maze (mix_order_maze) */
static struct { uint32_t base, end; int count, versions, normal; } lset[4] = {{0x380000, 0, 0, 1, 0}, {0x300000, 0, 0, 1, 0}, {0x280000, 0, 0, 1, 0},
                                                                          {0x200000, 0, 0, 1, 0}};   /* [2] = nes_levels.bin, [3] = MY MAZES */
static int level_my;                                  /* MY MAZES (the player's own, mymazes.txt) is the level set */
static void use_set(int s)
{
    g2_base = lset[s].base; g2_end = lset[s].end; g2_count = lset[s].count; g2_versions = lset[s].versions;
}
static int g2_mirror;                    /* this play's mirror version: bit 0 left-right, bit 1 top-bottom */
static uint32_t rnd_rule;          /* the random rule of this play of the maze (Gauntlet II 0x436FE) */
static const char *rnd_msg;        /* its message, shown when play starts */
static void rule_apply(void);          /* (below: the rule's effects, after it is picked) */

void mods_init(void)
{
    {   extern int16_t g4_hero_class_tab[4];             /* test aid: G4CLASS=a,b,c,d -- hero class per player */
        const char *e = getenv("G4CLASS"); int k = 0;
        while (e && *e && k < 4) { g4_hero_class_tab[k++] = (int16_t)atoi(e); while (*e && *e != ',') e++; if (*e) e++; }
    }
    uint32_t arcade, record;
    if (!mods_enabled) return;
    here = DATA;
    str_label_en = put_string("Start Level");
    str_label_ja = put_string("\xbd\xc0\xb0\xc4 \xda\xcd\xde\xd9");    /* ｽﾀｰﾄ ﾚﾍﾞﾙ */
    str_1 = put_string("GAUNTLET: Level 1    ");     /* all six the same length: each covers the last */
    str_8 = put_string("GAUNTLET: Level 8    ");
    str_g3_1 = put_string("DEEPER DUNGEONS Lvl 1");   /* the Atari 8-bit mazes (user, 2026-11-27: */
    str_g3_8 = put_string("DEEPER DUNGEONS Lvl 8");   /* "Deeper Dungeons" again; GAUNTLET III = the NES quest) */
    str_mx_1 = put_string("RANDOMIZER: Level 1  ");   /* FULL RANDOMIZER (user 2026-11-29) */
    str_mx_8 = put_string("RANDOMIZER: Level 8  ");
    str_g4 = put_string("GAUNTLET II: Level 1 ");       /* with the Gauntlet II mazes loaded, Start Level */
    str_g2 = put_string("GAUNTLET II: Level 8 ");        /* also picks the level set (one item: 11 do not fit) */
    /* OPTIONS SPLIT (user 2026-12-02: "the Options menu is stuffed to capacity"): each mode's Options keeps only its
       own settings -- Arcade: Credits per Player, Difficulty, Health Per Coin, Reduce Text, Game Type, Start Level;
       Quest: Ultimate Challenge; Record: Start Level; Battle: none (its menu loses the Options line, menu_wrap). The
       shared ones go to OPTIONS on MODE SELECT (general_options): BGM, Language, Controller Test, Sound Test, Hero
       Test (the HERO VIEWER) and Screen Test (Gauntlet II's service-mode screen tests). */
    {   uint32_t quest, ch[9], dr[9], en[9], ja[9], ult_label = put_string("Ultimate Challenge"), g3m_label = put_string("GIII Music"),
                 hero_l = put_string("Hero/Monster Test"), scr_l = put_string("Screen Test"), stat_l = put_string("Statistics"),
                 rhs_l = put_string("Reset High Scores"), rdo_l = put_string("Restore Default Options");
        int k;
#define OPT_ITEM(i, a, b, e, j) (ch[i] = (a), dr[i] = (b), en[i] = (e), ja[i] = (j))
#define OPT_ORIG(i, n) OPT_ITEM(i, rd32(rd32(ARCADE_OPT + 4) + 4u * (n)), rd32(rd32(ARCADE_OPT + 8) + 4u * (n)), \
                                   rd32(rd32(ARCADE_OPT + 12) + 4u * (n)), rd32(rd32(ARCADE_OPT + 16) + 4u * (n)))
        for (k = 0; k < 5; k++) OPT_ORIG(k, k);
        OPT_ITEM(5, FN_LEVEL_CHANGE, FN_LEVEL_DRAW, str_label_en, str_label_ja);
        arcade = opt_table(6, ch, dr, en, ja);
        OPT_ITEM(0, FN_LEVEL_CHANGE, FN_LEVEL_DRAW, str_label_en, str_label_ja);
        record = opt_table(1, ch, dr, en, ja);
        OPT_ITEM(0, FN_ULT_CHANGE, FN_ULT_DRAW, ult_label, ult_label);
        OPT_ITEM(1, FN_G3MUS_CHANGE, FN_G3MUS_DRAW, g3m_label, g3m_label);
        quest = opt_table(2, ch, dr, en, ja);
        OPT_ORIG(0, 6); OPT_ORIG(1, 5); OPT_ORIG(2, 7); OPT_ORIG(3, 8);   /* BGM, Language, Controller Test, Sound Test */
        OPT_ITEM(4, FN_HERO_TEST, 0x02476A, hero_l, hero_l);           /* (0x2476A: "PRESS AorC BUTTON" under the label,
                                                                           as for the two tests) */
        OPT_ITEM(5, FN_SCREEN_TEST, 0x02476A, scr_l, scr_l);
        OPT_ITEM(6, FN_STATS, 0x02476A, stat_l, stat_l);
        OPT_ITEM(7, FN_RESET_CHANGE, FN_RESET_DRAW, rhs_l, rhs_l);
        OPT_ITEM(8, FN_RESET_CHANGE2, FN_RESET_DRAW2, rdo_l, rdo_l);
        opt_general = opt_table(9, ch, dr, en, ja);
#undef OPT_ITEM
#undef OPT_ORIG
        wr16(0x039796 + 20, 0x0B + 3 + 1);    /* BATTLE's menu box: three lines now */
        str_g3m_g4 = put_string("Gauntlet 4"); str_g3m_nes = put_string("NES       ");
        str_ult_off = put_string("Off   "); str_ult_on = put_string("On    "); str_ult_locked = put_string("Locked");
        wr32(OPT_TABLE + 1 * 4, quest); }
    g2t_str_lbl = put_string("G II"); g2t_str_no = put_string("No.");
    { int k; for (k = 0; k < 8; k++) g2t_line[k] = put_string("                         "); }
    wr32(OPT_TABLE + 0 * 4, arcade);
    wr32(OPT_TABLE + 3 * 4, record);
}

/* ------------------------------------------------------------------ new routines */
/* change: any direction or button toggles (the game's own toggles, e.g. Reduce Text 0x241A4,
   ignore D4 the same way) */
static void level_change(M68K *c)                       /* Level 1 <-> Level 8 (the game -- Gauntlet or
                                                           Gauntlet II -- is chosen on its own screen) */
{
    (void)c;
    start_level8 = !start_level8;
}

/* The game-choice screen (user, 2026-11-21): after Arcade or Record on the mode select (0x236C6:
   title record 0x39766 through 0x1CCFA, then the menu 0x23E96(count, row 11, current, list) ->
   choice or < 0 when backed out; then the mode's own screen from table 0x23796, whose Z clear
   means "back to the mode select"), a screen "SELECT GAME: GAUNTLET / GAUNTLET II" in the same
   style. Without gauntlet2_levels.bin it is skipped (Gauntlet). */
/* MY MAZES (user 2026-12-11: "build one" -- Ghost's own level editor). The player's mazes live in mymazes.txt next
   to the program, as Gauntlet II piece codes (the arcade's own pieces, so they play by Gauntlet II's rules; 0x3C =
   the dragon, its lower-left cell), one maze per block:
       maze <name>
       header <11 hex bytes: goal, rules x4, floor/wall pattern, floor/wall colour, 4 spare>
       row <64 hex digits: 32 cells>        (x32, row 0 first)
   my_build() turns them into a G4L2 level file at 0x200000 (lset[3]) through g2_custom_record (g2levels.cpp). */
extern "C" int g2_custom_record(const uint8_t *remap_rom, const uint8_t *map, const uint8_t *hdr, uint8_t *rec, size_t *reclen, uint8_t *ex, size_t *exlen);
#define MY_MAX 100
typedef struct { char name[24]; uint8_t hdr[11]; uint8_t map[1024]; } MyMaze;
static MyMaze my_mz[MY_MAX];
extern int host_vdp_reg(int r);
static int my_n, my_loaded, my_test;                    /* mazes; my_test = the maze the editor test-plays (0 none) */
static int ed_mode, ed_on, ed_cur, ed_enter, ed_resume_req, ed_quit_req;   /* MAZE EDITOR: a session / editing now /
                                                           the maze / start editing at the next play frame / asked back
                                                           (pause menu) / asked to end the game (g4host) */
static void my_path(char *out, size_t n) { snprintf(out, n, "%smymazes.txt", mods_base); }
static void my_blank(MyMaze *m, const char *name)        /* a new maze: walls round the edge, a start and an exit */
{
    int i;
    memset(m, 0, sizeof *m); snprintf(m->name, sizeof m->name, "%s", name);
    for (i = 0; i < 1024; i++) if (i < 32 || i % 32 == 0) m->map[i] = 0x02;
    m->map[2 * 32 + 2] = 0x0F; m->map[29 * 32 + 29] = 0x10;
}
static int my_hex(const char *t, uint8_t *out, int n)   /* n bytes from hex digits (spaces allowed) */
{
    int k = 0;
    while (*t && k < n) {
        unsigned v;
        while (*t == ' ' || *t == '\t') t++;
        if (!t[0] || !t[1] || sscanf(t, "%2x", &v) != 1) break;
        out[k++] = (uint8_t)v; t += 2;
    }
    return k;
}
static void my_load(void)
{
    char path[1100], line[512]; FILE *f; int row = 0;
    if (my_loaded) return;
    my_loaded = 1; my_n = 0;
    my_path(path, sizeof path);
    if (!(f = fopen(path, "r"))) return;
    while (fgets(line, sizeof line, f)) {
        char *e = line + strlen(line);
        while (e > line && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ')) *--e = 0;
        if (!strncmp(line, "maze ", 5) && my_n < MY_MAX) { memset(&my_mz[my_n], 0, sizeof my_mz[0]); snprintf(my_mz[my_n].name, sizeof my_mz[0].name, "%s", line + 5); my_n++; row = 0; }
        else if (!my_n) continue;
        else if (!strncmp(line, "header ", 7)) my_hex(line + 7, my_mz[my_n - 1].hdr, 11);
        else if (!strncmp(line, "row ", 4) && row < 32) my_hex(line + 4, my_mz[my_n - 1].map + 32 * row++, 32);
    }
    fclose(f);
    fprintf(stderr, "MY MAZES: %d maze%s from %s\n", my_n, my_n == 1 ? "" : "s", path);
}
static int my_save(void)
{
    char path[1100], tmp[1110]; FILE *f; int k, r, i;
    my_path(path, sizeof path); snprintf(tmp, sizeof tmp, "%s.part", path);
    if (!(f = fopen(tmp, "w"))) { fprintf(stderr, "MY MAZES: cannot write %s\n", tmp); return 0; }
    fprintf(f, "# Ghost MY MAZES: the mazes made in the maze editor (Gauntlet II pieces). Made by you: yours to share.\n");
    for (k = 0; k < my_n; k++) {
        const MyMaze *m = &my_mz[k];
        fprintf(f, "maze %s\nheader", m->name);
        for (i = 0; i < 11; i++) fprintf(f, " %02X", m->hdr[i]);
        fprintf(f, "\n");
        for (r = 0; r < 32; r++) { fprintf(f, "row "); for (i = 0; i < 32; i++) fprintf(f, "%02X", m->map[32 * r + i]); fprintf(f, "\n"); }
    }
    if (fclose(f) != 0) { remove(tmp); return 0; }
    remove(path);
    if (rename(tmp, path) != 0) { fprintf(stderr, "MY MAZES: cannot replace %s\n", path); return 0; }
    return 1;
}
static int my_build(void)                                /* the level file at lset[3]; -> the maze count */
{
    static uint8_t rec[14 + 2048], ex[2 + 4 * 1100];
    uint32_t b = lset[3].base, top = 0x280000, off; int k, n;
    uint8_t rom_remap[64];
    my_load();
    n = my_n;
    for (k = 0; k < 64; k++) rom_remap[k] = rd8(0x31D2E + (uint32_t)k);
    off = b + 72 + 8u * (uint32_t)n;
    memset(g4_mem + b, 0, 72 + 8u * (uint32_t)n);
    memcpy(g4_mem + b, "G4L2", 4); wr8(b + 4, (uint8_t)(n >> 8)); wr8(b + 5, (uint8_t)n); wr8(b + 6, (uint8_t)n); wr8(b + 7, 1);
    for (k = 0; k < 64; k++) wr8(b + 8 + (uint32_t)k, rom_remap[k]);
    wr8(b + 8 + 0x02, 0x0B); wr8(b + 8 + 0x29, 0x0C); wr8(b + 8 + 0x3C, 0x15); wr8(b + 8 + 0x3D, 0x16);
    for (k = 0; k < n; k++) {
        size_t rl = 0, el = 0;
        g2_custom_record(rom_remap, my_mz[k].map, my_mz[k].hdr, rec, &rl, ex, &el);
        if (off + rl + el + 4 > top) { fprintf(stderr, "MY MAZES: no room for maze %d and later\n", k + 1); my_n = k; return my_build(); }
        wr32(b + 72 + 4u * (uint32_t)k, off - b); memcpy(g4_mem + off, rec, rl); off += (uint32_t)rl; if (off & 1) off++;
        wr32(b + 72 + 4u * (uint32_t)n + 4u * (uint32_t)k, off - b); memcpy(g4_mem + off, ex, el); off += (uint32_t)el; if (off & 1) off++;
    }
    lset[3].count = n; lset[3].end = off; lset[3].versions = 1; lset[3].normal = n;
    if (level_my) use_set(3);
    return n;
}

static uint32_t menu_record(const char *title, const char *const *items, int n, uint32_t *list);
static int run_menu(M68K *c, uint32_t rec, uint32_t list, int n, int current);
static void (*orig_arcade_screen)(M68K *), (*orig_record_screen)(M68K *);
static int cpu_on;                                       /* (CPU OPPONENT, below: off in the other modes) */
static int cpu_level = 1;                                /* its difficulty: 0 EASY, 1 MEDIUM, 2 HARD (options.cfg) */
static int cpu_count = 1;                                /* how many CPUs (1-3; user 2026-12-16), saved with cpu_level */
static unsigned cpu_mask;                                /* the seats they play (bit per seat) */
static void horde_unforce(void); static void join_marks_clear(void);
static int horde_on, horde_best, horde_over, horde_wave; static long horde_clock;           /* (horde_over: the game ended -- user 2026-12-15) */                         /* HORDE MODE (Battle menu): this game is one; the best wave (options.cfg) */
static uint32_t horde_seed; static int horde_arena;
static int horde_rnd(int n) { horde_seed = horde_seed * 1103515245u + 12345u; return (int)((horde_seed >> 16) % (uint32_t)n); }   /* (game-state seeded:
                                                           the same on every machine) */
static void game_choice_then(M68K *c, void (*mode_screen)(M68K *))
{
    static uint32_t rec, lists[2];
    int choice, k, arcade = mode_screen == orig_arcade_screen, li = arcade ? 0 : 1;
    static int n_list[2], set_list[2][5];               /* menu line -> 0 Gauntlet, 1 Gauntlet II, 2 Deeper Dungeons,
                                                           3 FULL RANDOMIZER (Arcade only, with both level files), 4 MY MAZES
                                                           (Arcade, offline: the player's own mazes, user 2026-12-11) */
    int n_items, *item_set;
    level_mix = 0;
    level_my = 0;
    my_load();
    if (!lset[0].count && !lset[1].count && !(arcade && my_n && !mods_online)) { level_set_g2 = level_set_g3 = 0; mode_screen(c); return; }
    if (!rec) {                                         /* the title record: a copy of MODE SELECT's (text,
                                                           box) with our text; the names */
        uint32_t t = put_string("SELECT GAME"), g1 = put_string("GAUNTLET"), g2 = put_string("GAUNTLET II"), g3 = put_string("DEEPER DUNGEONS"),
                 mx = put_string("FULL RANDOMIZER"), my = put_string("MY MAZES");
        int l;
        for (l = 0; l < 2; l++) {
            lists[l] = put_long(g1); set_list[l][n_list[l]++] = 0;
            if (lset[0].count) { put_long(g2); set_list[l][n_list[l]++] = 1; }
            if (lset[1].count) { put_long(g3); set_list[l][n_list[l]++] = 2; }
            if (l == 0 && lset[0].count && lset[1].count) { put_long(mx); set_list[l][n_list[l]++] = 3; }
            if (l == 0 && !mods_online) { put_long(my); set_list[l][n_list[l]++] = 4; }   /* (listed always: mazes made later
                                                           in the session play too; with none, it plays GAUNTLET) */
        }
        rec = here;
        for (k = 0; k < 24; k++) wr8(here++, rd8(0x039766 + (uint32_t)k));
        wr32(rec + 8, t);
    }
    n_items = n_list[li]; item_set = set_list[li];
    for (;;) {
        static int last_choice = -1;                    /* the set last chosen (the mix changes the flags per maze) */
        JSR(c, 0x0FD020, 0x020496); JSR(c, 0x0FD020, 0x01CE30);      /* wait a frame, clear the screen */
        c->a[7] -= 4; wr32(c->a[7], rec); JSR(c, 0x0FD020, 0x01CCFA); c->a[7] += 4;
        c->a[7] -= 4; wr32(c->a[7], lists[li]);
        {   int cur = last_choice >= 0 ? last_choice : level_set_g3 ? 2 : level_set_g2 ? 1 : 0, q, line = 0;
            for (q = 0; q < n_items; q++) if (item_set[q] == cur) line = q;
            c->a[7] -= 2; wr16(c->a[7], (uint16_t)line); }
        c->a[7] -= 2; wr16(c->a[7], 0x0B);
        c->a[7] -= 2; wr16(c->a[7], (uint16_t)n_items);
        JSR(c, 0x0FD020, 0x023E96);
        choice = (int16_t)rd16(c->a[7]); c->a[7] += 10;
        if (choice < 0) { c->z = 0; return; }           /* backed out: to the mode select */
        ed_mode = 0; my_test = 0;
        if (item_set[choice < n_items ? choice : 0] == 4) {   /* MY MAZES: play them, or the MAZE EDITOR */
            static uint32_t my_rec, my_list; static const char *const my_items[2] = {"PLAY MY MAZES", "MAZE EDITOR"};
            int sub;
            if (!my_rec) my_rec = menu_record("MY MAZES", my_items, 2, &my_list);
            sub = run_menu(c, my_rec, my_list, 2, my_n ? 0 : 1);
            if (sub < 0) { last_choice = 4; continue; }   /* backed out: SELECT GAME again */
            if (sub == 1) {
                if (!my_n) { my_blank(&my_mz[0], "MAZE 1"); my_n = 1; }
                ed_mode = 1; if (ed_cur >= my_n) ed_cur = 0; my_test = ed_cur + 1;
            } else if (!my_n) { last_choice = 4; continue; }   /* (nothing to play yet) */
        }
        {   int set = item_set[choice < n_items ? choice : 0];
            last_choice = set;
            level_mix = set == 3; mix_last = 0;          /* (a new randomizer game shuffles anew) */
            if (level_mix) set = 0;                     /* (plain Gauntlet until the first maze sets them) */
            level_my = set == 4 && my_build() > 0;
            if (set == 4 && !level_my) set = 0;
            level_set_g2 = set >= 1; level_set_g3 = set == 2;
            use_set(level_my ? 3 : level_set_g3 ? 1 : 0); }
        mode_screen(c);
        if (c->z) return;                               /* played (or the game went on) */
        /* backed out of the mode's screen: this screen again */
    }
}
/* A game-style menu screen: the title record (a copy of MODE SELECT's 0x39766 with our text) and
   the menu 0x23E96(count, row 11, current, list). Returns the choice, < 0 when backed out. */
static uint32_t menu_record(const char *title, const char *const *items, int n, uint32_t *list)
{
    uint32_t t = put_string(title), names[8], rec; int k;
    for (k = 0; k < n; k++) names[k] = put_string(items[k]);
    *list = put_long(names[0]); for (k = 1; k < n; k++) put_long(names[k]);
    rec = here;
    for (k = 0; k < 24; k++) wr8(here++, rd8(0x039766 + (uint32_t)k));
    wr32(rec + 8, t);
    return rec;
}
static int run_menu(M68K *c, uint32_t rec, uint32_t list, int n, int current)
{
    int choice;
    JSR(c, 0x0FD020, 0x020496); JSR(c, 0x0FD020, 0x01CE30);          /* wait a frame, clear the screen */
    c->a[7] -= 4; wr32(c->a[7], rec); JSR(c, 0x0FD020, 0x01CCFA); c->a[7] += 4;
    c->a[7] -= 4; wr32(c->a[7], list);
    c->a[7] -= 2; wr16(c->a[7], (uint16_t)current);
    c->a[7] -= 2; wr16(c->a[7], 0x0B);
    c->a[7] -= 2; wr16(c->a[7], (uint16_t)n);
    JSR(c, 0x0FD020, 0x023E96);
    choice = (int16_t)rd16(c->a[7]); c->a[7] += 10;
    return choice;
}

/* ------------------------------------------------------------------ SHOP (user 2026-11-29; item list 2026-11-30)
   Permanent upgrades bought with points from Record mode: when a Record run ends with ABORT (rec_leave) each hero's
   profile gets the score per coin gained in that sitting (user 2026-11-30: prices are in game score, 1 point = 1).
   Profiles = player numbers 1-4 (the controller); online this computer's player is its Player 1. Kept in shop.cfg next
   to the program (host-side only; plain text -- user: a hash against editing later). Upgrades apply in Arcade (mode 0;
   not Record) and Quest (mode 1). Items (user's list):
     hero power-ups per mode (Arcade / Quest) and hero class: "Start with Extra X" (500K; shown once that hero has
     picked up that hidden potion in that mode) -> the counter (+$96.. magic, shot power, shot speed, fight, armor, speed)
     is set when the hero joins; "Permanent Extra X" (750K; shown once Start is bought) -> kept set every frame (after
     continuing, and the thief cannot take it);
     Arcade: credits 10..20, infinite credits, own credits per player, starting health 2500..50000, no health drain,
     zoom (later); Quest: XP +1..50% per hero, zoom (later), GAUNTLET III / IV Ultimate Challenge, GAUNTLET IV heal ring
     and tile immunities per hero. (Steps 3-5 of the plan wire the effects; see CLAUDE.md "SHOP v2".)
   Online every copy applies everyone's: the hello/welcome carry each seat's bytes (shop_pack, g4net.cpp net_upg). */
enum { SP_MAGIC, SP_SHOTPWR, SP_SHOTSPD, SP_FIGHT, SP_ARMOR, SP_SPEED };        /* counter k = +$96 + 2k */
static const int shop_pw_order[6] = {SP_ARMOR, SP_SPEED, SP_MAGIC, SP_FIGHT, SP_SHOTPWR, SP_SHOTSPD};   /* the user's order */
static const char *const shop_pw_name[6] = {"MAGIC PWR", "SHOT PWR", "SHOT SPD", "FIGHT PWR", "ARMOR", "SPEED"};
static const char *const shop_hero_name[4] = {"WARRIOR", "VALKYRIE", "WIZARD", "ELF"};
#define SHOP_POINTS_MAX 9999999999LL                    /* the most the SHOP's player list shows (10 digits) */
#define SHOP_CRED_N 11                                   /* credits 10..20 */
static const long shop_cred_price[SHOP_CRED_N] = {50000, 100000, 200000, 300000, 400000, 500000, 600000, 700000, 800000, 900000, 1000000};
/* COIN MULTIPLIER (user 2026-12-05, replaces START nnnnHP; arcade Gauntlet II service mode Coin Options "Multiplier",
   up to 8): each coin gives the health per coin times N (2000 -> 4000 ... 16000). */
#define SHOP_MULT_N 7
static const int shop_mult_value[SHOP_MULT_N] = {2, 3, 4, 5, 6, 7, 8};
static const long shop_mult_price[SHOP_MULT_N] = {1000000, 2500000, 5000000, 10000000, 15000000, 25000000, 50000000};
/* the old START nnnnHP ladder's prices: an old save's level is refunded as score (user 2026-12-05) */
static const long shop_oldhp_price[9] = {250000, 500000, 1000000, 1500000, 2000000, 2500000, 5000000, 10000000, 50000000};
#define SHOP_XP_N 34                                     /* (up to +100%, user 2026-12-11) */
static const int shop_xp_value[SHOP_XP_N] = {   /* (user 2026-12-11: evenly spaced, 100 * step / 34) */
    3, 6, 9, 12, 15, 18, 21, 24, 26, 29, 32, 35, 38, 41, 44, 47, 50,
    53, 56, 59, 62, 65, 68, 71, 74, 76, 79, 82, 85, 88, 91, 94, 97, 100};
static const long shop_xp_price[SHOP_XP_N] = {   /* (user 2026-12-11: 100K to 100M on a steady curve: x1.233 a step, 3 digits) */
    100000, 123000, 152000, 187000, 231000, 285000, 351000, 433000, 534000, 658000, 811000, 1000000,
    1230000, 1520000, 1870000, 2310000, 2850000, 3510000, 4330000, 5340000, 6580000, 8110000, 10000000,
    12300000, 15200000, 18700000, 23100000, 28500000, 35100000, 43300000, 53400000, 65800000, 81100000, 100000000};
#define SHOP_ZOOM_N 16                                   /* 5..75 %, then the whole map */
enum { G4U_RING = 1, G4U_STREAM = 2, G4U_NOSHOT = 4, G4U_NOMAGIC = 8, G4U_CONFUSE = 16, G4U_SLOW = 32, G4U_SLIP = 64 };
#define SHOP_G4_N 7
static const char *const shop_g4_name[SHOP_G4_N] = {"HEAL RING", "NO STREAM", "NO NO-SHOT", "NO NO-MAGIC", "NO CONFUSE", "NO SLOW", "NO SLIP"};
static const long shop_g4_price[SHOP_G4_N] = {30000000, 15000000, 30000000, 30000000, 15000000, 15000000, 15000000};   /* (user 2026-12-11) */
/* the tower tiles' immunities are sold once that hero class has finished the tower (user 2026-12-11): the tower (area
   0 Earth, 1 Water, 3 Wind) per item, -1 = no tower needed; lines shown while locked */
static const int shop_g4_tower[SHOP_G4_N] = {2, 3, -1, -1, -1, 0, 1};   /* (HEAL RING: the Fire Tower, user 2026-12-12) */
static const char *const shop_g4_lock[SHOP_G4_N] = {0, "NO STREAM: WIND TOWER", 0, 0, 0, "NO SLOW: EARTH TOWER", "NO SLIP: WATER TOWER"};
/* START WITH THE BEST GEAR (user 2026-12-11): once a hero class has held its best weapon (tier 7, the Castle merchant's
   MJOLLNIR / GRAMME SWORD / L-EXCALIBUR / ELVEN ARROW), armor or shield (tier 3; tables 0x28C42/0x28E42/0x29042, 8 tiers x
   16 bytes per class), that piece can be bought to start every GAUNTLET IV Quest with it. Bits: 1 weapon, 2 armor, 4 shield. */
static const char *const shop_eq_name[4][3] = {          /* [hero][weapon, armor, shield] (user 2026-12-12: the items' names) */
    {"MJOLLNIR", "DRAUPNIR", "BLAST KNUCKLE"}, {"GRAMME SWORD", "HEAVY METAL", "BLUE SHIELD"},
    {"L-EXCALIBUR", "EN. CLOAK", "PSY BARRIER"}, {"ELVEN ARROW", "MAGIC BOOTS", "ELVEN KNIFE"}};
static const char *const shop_eq_long[4][3] = {           /* (the description's spelling) */
    {"MJOLLNIR", "DRAUPNIR", "BLAST KNUCKLE"}, {"GRAMME SWORD", "HEAVY METAL", "BLUE SHIELD"},
    {"LIGHT OF EXCALIBUR", "EN. CLOAK", "PSY BARRIER"}, {"ELVEN ARROW", "MAGIC BOOTS", "ELVEN KNIFE"}};
static const int shop_eq_order[3] = {0, 2, 1};             /* shown weapon, shield, armor (the user's order) */
static const long shop_eq_price[3] = {50000000, 50000000, 50000000};
static const uint16_t shop_eq_best[3] = {7, 3, 3};
typedef struct {
    long long points;                                    /* (64-bit: Windows' long is 32-bit, and balances pass 2 billion) */
    uint8_t found[2][4], start[2][4], perm[2][4];        /* [Arcade, Quest][hero]: power-up masks (bit k) */
    uint8_t cred, inf, indiv, mult, nodrain, a_zoom;     /* Arcade: credit tier 0..11, ..., coin multiplier tier 0..7, zoom 0..16 */
    uint8_t xp[4], q_zoom, g4[4];                        /* Quest: XP tier per hero 0..17, zoom, GAUNTLET IV items per hero */
    uint8_t g3_ult, g4_ult, g3_done, g4_done, orb;       /* Ultimate bought; heroes that finished each quest (mask); DEFEND ORB seen */
    uint8_t g3_chests, off_g3chests;                     /* GAUNTLET III UNLOCKED CHESTS (user 2026-12-08): no key needed; switched off */
    uint8_t eq_seen[4], eq[4], off_eq[4], tower[4];     /* GAUNTLET IV per hero: best gear held / START bought / off (bits
                                                           1 weapon 2 armor 4 shield); towers finished (bit = area) */
    /* ON/OFF (user 2026-12-01: "turn on and off individual upgrades purchased"): bought items switched off, and for the
       ones with levels the level in use (255 = the highest owned, also after buying more; 0 = off) */
    uint8_t off_start[2][4], off_perm[2][4], off_g4[4], off_inf, off_indiv, off_nodrain;
    uint8_t use_cred, use_mult, use_azoom, use_qzoom, use_xp[4];
    uint16_t a_best, a_best2;                            /* ARCADE GOALS (user 2026-12-17): the highest Arcade level reached, and
                                                           the highest in a game of 2+ players (real levels, not MY MAZES) */
    uint8_t playtime;                                    /* 10 hours played (Statistics) once seen: kept even if the stats are cleared */
    /* STARTER ITEMS (user 2026-12-17): Arcade SLOWER DRAIN 0..2, START POTION 0..3, START KEY 0..2, HEARTY FOOD 0..2 (+ the
       level in use, 255 = all); GAUNTLET III CAMP RATIONS, STARTER POUCH (+ switched off) */
    uint8_t drain, spot, skey, food, use_drain, use_spot, use_skey, use_food, ration, pouch, off_ration, off_pouch;
    uint8_t colours, colour;                             /* HERO COLOURS (user 2026-12-17): bit k = colour k (1..7) bought;
                                                           the one worn, 0 = the player's own */
} ShopProf;
/* HERO COLOURS: name and colour (0..7 per channel at full brightness, as the recolour's player colours); dark ones get a
   white outline on the panel name (g4host name_paint) */
#define SHOP_COLOUR_N 8
static const char *const shop_colour_name[SHOP_COLOUR_N] = {"DEFAULT", "BLACK", "WHITE", "PURPLE", "ORANGE", "PINK", "TEAL", "NAVY"};
static const int shop_colour_rgb[SHOP_COLOUR_N][3] = {{0, 0, 0}, {2, 2, 2}, {7, 7, 7}, {5, 2, 7}, {7, 4, 0}, {7, 3, 5}, {0, 6, 5}, {1, 2, 5}};
#define SHOP_COLOUR_PRICE 50000
static ShopProf shop_p[4];
static int shop_loaded;
static void shop_path(char *out, size_t n) { snprintf(out, n, "%sshop.cfg", mods_base); }
static int shop_hex(const char *line, const char *key, int max)   /* " key=N" */
{
    char k[40]; const char *t; int v;
    snprintf(k, sizeof k, " %s=", key);
    if (!(t = strstr(line, k))) return 0;
    v = atoi(t + strlen(k));
    return v < 0 ? 0 : v > max ? max : v;
}
/* shop.cfg protection (user 2026-11-30: "hashing the save file for protecting the shop data"): every "player N v3"
   line ends with " check=" + 16 hex digits, a keyed fingerprint of the line before it (FNV-1a 64 over a fixed key and
   the text, then a splitmix64 finish). A line whose check does not fit was edited by hand: that player's shop data
   starts again, the file is kept as shop.cfg.edited and the SHOP's player list shows RESET for it. Older unprotected "v2" lines are taken once
   (only while the file has no v3 line) and come back protected at the next save. The key is in this source, so this
   stops casual editing, not someone who reads the code. */
static uint64_t shop_check(const char *text, size_t n)
{
    static const char key[] = "ghost-shop/Gauntlet4/7c1e9a";
    uint64_t h = 0xCBF29CE484222325ull; size_t i;
    for (i = 0; key[i]; i++) { h ^= (uint8_t)key[i]; h *= 0x100000001B3ull; }
    for (i = 0; i < n; i++) { h ^= (uint8_t)text[i]; h *= 0x100000001B3ull; }
    h += 0x9E3779B97F4A7C15ull; h = (h ^ (h >> 30)) * 0xBF58476D1CE4E5B9ull; h = (h ^ (h >> 27)) * 0x94D049BB133111EBull;
    return h ^ (h >> 31);
}
static int shop_use(const char *line, const char *key)  /* " key=N", a level in use: 255 (all) when not there */
{
    char k[40]; const char *t; int v;
    snprintf(k, sizeof k, " %s=", key);
    if (!(t = strstr(line, k))) return 255;
    v = atoi(t + strlen(k));
    return v < 0 ? 0 : v > 255 ? 255 : v;
}
static int shop_edited;                                 /* bit p: player p+1's line failed its check (shown on SHOP) */
static void shop_save(void);
static void shop_load(void)
{
    char path[1100], line[2048]; FILE *f; int p, m, h, any_v3 = 0, legacy = 0;
    if (shop_loaded) return;
    shop_loaded = 1; memset(shop_p, 0, sizeof shop_p);
    for (p = 0; p < 4; p++) { ShopProf *s = &shop_p[p]; s->use_cred = s->use_mult = s->use_azoom = s->use_qzoom = 255; memset(s->use_xp, 255, 4);
                              s->use_drain = s->use_spot = s->use_skey = s->use_food = 255; }
    shop_path(path, sizeof path);
    if (!(f = fopen(path, "r"))) return;
    while (fgets(line, sizeof line, f)) if (strstr(line, " v3 ")) any_v3 = 1;
    rewind(f);
    while (fgets(line, sizeof line, f)) {
        ShopProf *s; char *t, k[24];
        if (sscanf(line, "player %d", &p) != 1 || p < 1 || p > 4) continue;
        if (strstr(line, " v3 ")) {                       /* protected: the check must fit */
            char *c = strstr(line, " check="); unsigned long long want;
            if (!c || sscanf(c + 7, "%16llx", &want) != 1 || (uint64_t)want != shop_check(line, (size_t)(c - line))) {
                shop_edited |= 1 << (p - 1);
                fprintf(stderr, "shop: player %d's line in %s was edited -- that player starts again\n", p, path);
                continue;
            }
        }
        else if (!strstr(line, " v2") || any_v3) continue;   /* old unprotected line: only from an old file */
        else legacy = 1;
        s = &shop_p[p - 1];
        if ((t = strstr(line, " points="))) s->points = strtoll(t + 8, NULL, 10);
        if (s->points < 0) s->points = 0;
        if (s->points > SHOP_POINTS_MAX) s->points = SHOP_POINTS_MAX;
        for (m = 0; m < 2; m++) for (h = 0; h < 4; h++) {
            snprintf(k, sizeof k, "%c%d_found", m ? 'q' : 'a', h); s->found[m][h] = (uint8_t)shop_hex(line, k, 63);
            snprintf(k, sizeof k, "%c%d_start", m ? 'q' : 'a', h); s->start[m][h] = (uint8_t)shop_hex(line, k, 63);
            snprintf(k, sizeof k, "%c%d_perm", m ? 'q' : 'a', h); s->perm[m][h] = (uint8_t)shop_hex(line, k, 63);
        }
        s->cred = (uint8_t)shop_hex(line, "credits", SHOP_CRED_N); s->inf = (uint8_t)shop_hex(line, "infinite", 1);
        s->indiv = (uint8_t)shop_hex(line, "owncredits", 1); s->mult = (uint8_t)shop_hex(line, "coinmult", SHOP_MULT_N);
        {   int old = shop_hex(line, "health", 9), j;       /* START nnnnHP from an older save: its price back as score */
            if (old) {
                for (j = 0; j < old; j++) s->points += shop_oldhp_price[j];
                if (s->points > SHOP_POINTS_MAX) s->points = SHOP_POINTS_MAX;
                legacy = 1;                                  /* saved at once, so it is refunded only once */
                fprintf(stderr, "shop: player %d START HP level %d refunded (score now %lld)\n", p, old, s->points);
            }
        }
        s->nodrain = (uint8_t)shop_hex(line, "nodrain", 1); s->a_zoom = (uint8_t)shop_hex(line, "a_zoom", SHOP_ZOOM_N);
        for (h = 0; h < 4; h++) {
            snprintf(k, sizeof k, "q%d_xp", h); s->xp[h] = (uint8_t)shop_hex(line, k, SHOP_XP_N);
            snprintf(k, sizeof k, "g4_%d", h); s->g4[h] = (uint8_t)shop_hex(line, k, 127);
            snprintf(k, sizeof k, "g4_%deqseen", h); s->eq_seen[h] = (uint8_t)shop_hex(line, k, 7);
            snprintf(k, sizeof k, "g4_%deq", h); s->eq[h] = (uint8_t)shop_hex(line, k, 7);
            snprintf(k, sizeof k, "g4_%deqoff", h); s->off_eq[h] = (uint8_t)shop_hex(line, k, 7);
            snprintf(k, sizeof k, "g4_%dtowers", h); s->tower[h] = (uint8_t)shop_hex(line, k, 31);
        }
        s->q_zoom = (uint8_t)shop_hex(line, "q_zoom", SHOP_ZOOM_N);
        s->g3_ult = (uint8_t)shop_hex(line, "g3_ultimate", 1); s->g4_ult = (uint8_t)shop_hex(line, "g4_ultimate", 1);
        s->g3_done = (uint8_t)shop_hex(line, "g3_done", 15); s->g4_done = (uint8_t)shop_hex(line, "g4_done", 15);
        s->orb = (uint8_t)shop_hex(line, "defend_orb", 1);
        s->g3_chests = (uint8_t)shop_hex(line, "g3_chests", 1); s->off_g3chests = (uint8_t)shop_hex(line, "g3_chests_off", 1);
        for (m = 0; m < 2; m++) for (h = 0; h < 4; h++) {
            snprintf(k, sizeof k, "%c%d_startoff", m ? 'q' : 'a', h); s->off_start[m][h] = (uint8_t)shop_hex(line, k, 63);
            snprintf(k, sizeof k, "%c%d_permoff", m ? 'q' : 'a', h); s->off_perm[m][h] = (uint8_t)shop_hex(line, k, 63);
        }
        for (h = 0; h < 4; h++) {
            snprintf(k, sizeof k, "g4_%doff", h); s->off_g4[h] = (uint8_t)shop_hex(line, k, 127);
            snprintf(k, sizeof k, "q%d_xpuse", h); s->use_xp[h] = (uint8_t)shop_use(line, k);
        }
        s->off_inf = (uint8_t)shop_hex(line, "infinite_off", 1); s->off_indiv = (uint8_t)shop_hex(line, "owncredits_off", 1);
        s->off_nodrain = (uint8_t)shop_hex(line, "nodrain_off", 1);
        s->use_cred = (uint8_t)shop_use(line, "credits_use"); s->use_mult = (uint8_t)shop_use(line, "coinmult_use");
        s->use_azoom = (uint8_t)shop_use(line, "a_zoom_use"); s->use_qzoom = (uint8_t)shop_use(line, "q_zoom_use");
        s->a_best = (uint16_t)shop_hex(line, "arcade_best", 9999); s->a_best2 = (uint16_t)shop_hex(line, "arcade_best2p", 9999);
        s->playtime = (uint8_t)shop_hex(line, "playtime10h", 1);
        s->drain = (uint8_t)shop_hex(line, "slowdrain", 2); s->spot = (uint8_t)shop_hex(line, "startpotion", 3);
        s->skey = (uint8_t)shop_hex(line, "startkey", 2); s->food = (uint8_t)shop_hex(line, "heartyfood", 2);
        s->use_drain = (uint8_t)shop_use(line, "slowdrain_use"); s->use_spot = (uint8_t)shop_use(line, "startpotion_use");
        s->use_skey = (uint8_t)shop_use(line, "startkey_use"); s->use_food = (uint8_t)shop_use(line, "heartyfood_use");
        s->ration = (uint8_t)shop_hex(line, "g3_rations", 1); s->pouch = (uint8_t)shop_hex(line, "g3_pouch", 1);
        s->off_ration = (uint8_t)shop_hex(line, "g3_rations_off", 1); s->off_pouch = (uint8_t)shop_hex(line, "g3_pouch_off", 1);
        s->colours = (uint8_t)(shop_hex(line, "hero_colours", 255) & 0xFE); s->colour = (uint8_t)shop_hex(line, "hero_colour", SHOP_COLOUR_N - 1);
        if (!(s->colours >> s->colour & 1)) s->colour = 0;
    }
    fclose(f);
    for (p = 0; p < 4; p++) {                            /* ONE ZOOM (user 2026-12-17: "ZOOM should be a universal setting"):
                                                           Arcade's and Quest's ladders are one -- the higher owned counts for
                                                           both, with its ON/OFF level */
        ShopProf *s = &shop_p[p]; int a = s->a_zoom >= s->q_zoom;
        uint8_t z = a ? s->a_zoom : s->q_zoom, u = a ? s->use_azoom : s->use_qzoom;
        s->a_zoom = s->q_zoom = z; s->use_azoom = s->use_qzoom = u;
    }
    if (legacy && !shop_edited) shop_save();              /* an old file: protected from now on */
    if (shop_edited) {                                    /* keep the edited file to look at, then save clean */
        char bad[1200]; FILE *src, *dst; int ch;
        snprintf(bad, sizeof bad, "%s.edited", path);
        if ((src = fopen(path, "r")) && (dst = fopen(bad, "w"))) { while ((ch = fgetc(src)) != EOF) fputc(ch, dst); fclose(dst); }
        if (src) fclose(src);
        shop_save();
    }
}
static void shop_save(void)
{
    char path[1100], line[2048]; FILE *f; int p, m, h, n;
    shop_path(path, sizeof path);
    if (!(f = fopen(path, "w"))) { fprintf(stderr, "shop: cannot write %s\n", path); return; }
    fprintf(f, "# ghost shop: points (Record mode) and upgrades for each player number (the controller)\n");
    for (p = 0; p < 4; p++) {
        ShopProf *s = &shop_p[p];
        n = snprintf(line, sizeof line, "player %d v3 points=%lld", p + 1, s->points);
        #define ADD(...) (n += snprintf(line + n, sizeof line - (size_t)n, __VA_ARGS__))
        for (m = 0; m < 2; m++) for (h = 0; h < 4; h++)
            ADD(" %c%d_found=%d %c%d_start=%d %c%d_perm=%d", m ? 'q' : 'a', h, s->found[m][h], m ? 'q' : 'a', h, s->start[m][h],
                m ? 'q' : 'a', h, s->perm[m][h]);
        ADD(" credits=%d infinite=%d owncredits=%d coinmult=%d nodrain=%d a_zoom=%d", s->cred, s->inf, s->indiv, s->mult, s->nodrain, s->a_zoom);
        for (h = 0; h < 4; h++) ADD(" q%d_xp=%d g4_%d=%d", h, s->xp[h], h, s->g4[h]);
        ADD(" q_zoom=%d g3_ultimate=%d g4_ultimate=%d g3_done=%d g4_done=%d defend_orb=%d", s->q_zoom, s->g3_ult, s->g4_ult,
            s->g3_done, s->g4_done, s->orb);
        for (m = 0; m < 2; m++) for (h = 0; h < 4; h++)
            ADD(" %c%d_startoff=%d %c%d_permoff=%d", m ? 'q' : 'a', h, s->off_start[m][h], m ? 'q' : 'a', h, s->off_perm[m][h]);
        for (h = 0; h < 4; h++) ADD(" g4_%doff=%d q%d_xpuse=%d", h, s->off_g4[h], h, s->use_xp[h]);
        ADD(" infinite_off=%d owncredits_off=%d nodrain_off=%d credits_use=%d coinmult_use=%d a_zoom_use=%d q_zoom_use=%d",
            s->off_inf, s->off_indiv, s->off_nodrain, s->use_cred, s->use_mult, s->use_azoom, s->use_qzoom);
        ADD(" g3_chests=%d g3_chests_off=%d", s->g3_chests, s->off_g3chests);
        ADD(" arcade_best=%d arcade_best2p=%d playtime10h=%d", s->a_best, s->a_best2, s->playtime);
        ADD(" slowdrain=%d startpotion=%d startkey=%d heartyfood=%d slowdrain_use=%d startpotion_use=%d startkey_use=%d heartyfood_use=%d",
            s->drain, s->spot, s->skey, s->food, s->use_drain, s->use_spot, s->use_skey, s->use_food);
        ADD(" g3_rations=%d g3_pouch=%d g3_rations_off=%d g3_pouch_off=%d", s->ration, s->pouch, s->off_ration, s->off_pouch);
        ADD(" hero_colours=%d hero_colour=%d", s->colours, s->colour);
        for (h = 0; h < 4; h++) ADD(" g4_%deqseen=%d g4_%deq=%d g4_%deqoff=%d g4_%dtowers=%d", h, s->eq_seen[h], h, s->eq[h], h, s->off_eq[h], h, s->tower[h]);
        #undef ADD
        fprintf(f, "%s check=%016llx\n", line, (unsigned long long)shop_check(line, (size_t)n));
    }
    fclose(f);
}
/* the bytes a seat's upgrades travel as (online) and are read from: 0-3 Arcade start masks by hero, 4-7 Arcade
   permanent, 8-11 Quest start, 12-15 Quest permanent, 16 credit tier, 17 infinite, 18 own credits, 19 health tier,
   20 no drain, 21 Arcade zoom, 22-25 XP tier by hero, 26 Quest zoom, 27-30 GAUNTLET IV items by hero, 31 bit 0/1 =
   GAUNTLET III / IV Ultimate bought, bits 2-5 the screen options, bit 6 GAUNTLET III UNLOCKED CHESTS (on), 32-35
   GAUNTLET IV start-with-best-gear bits by hero */
enum { SB_START = 0, SB_PERM = 4, SB_QSTART = 8, SB_QPERM = 12, SB_CRED = 16, SB_INF, SB_INDIV, SB_HP, SB_NODRAIN, SB_AZOOM,
       SB_XP = 22, SB_QZOOM = 26, SB_G4 = 27, SB_ULT = 31, SB_EQ = 32,
       SB_START2 = 36,   /* STARTER ITEMS: bits 0-1 SLOWER DRAIN, 2-3 START POTION, 4-5 START KEY, 6-7 HEARTY FOOD (levels) */
       SB_G3START = 37,   /* bit 0 CAMP RATIONS, bit 1 STARTER POUCH (GAUNTLET III) */
       SB_COLOUR = 38 };  /* HERO COLOURS: the colour worn (0 = own) */
#define SHOP_MIN(a, b) (uint8_t)((a) < (b) ? (a) : (b))
static void shop_pack(const ShopProf *s, uint8_t *b)
{
    int h;
    memset(b, 0, NET_UPG);
    for (h = 0; h < 4; h++) {
        /* (what is switched OFF in the shop is left out: the game, and online every copy, sees only what is on) */
        b[SB_START + h] = s->start[0][h] & ~s->off_start[0][h]; b[SB_PERM + h] = s->perm[0][h] & ~s->off_perm[0][h];
        b[SB_QSTART + h] = s->start[1][h] & ~s->off_start[1][h]; b[SB_QPERM + h] = s->perm[1][h] & ~s->off_perm[1][h];
        b[SB_XP + h] = SHOP_MIN(s->xp[h], s->use_xp[h]); b[SB_G4 + h] = s->g4[h] & ~s->off_g4[h];
        b[SB_EQ + h] = s->eq[h] & ~s->off_eq[h];
    }
    b[SB_START2] = (uint8_t)(SHOP_MIN(s->drain, s->use_drain) | SHOP_MIN(s->spot, s->use_spot) << 2 | SHOP_MIN(s->skey, s->use_skey) << 4
                             | SHOP_MIN(s->food, s->use_food) << 6);
    b[SB_G3START] = (uint8_t)((s->ration && !s->off_ration) | (s->pouch && !s->off_pouch) << 1);
    b[SB_COLOUR] = (uint8_t)((s->colours >> s->colour & 1) ? s->colour : 0);
    b[SB_CRED] = SHOP_MIN(s->cred, s->use_cred); b[SB_INF] = s->inf && !s->off_inf; b[SB_INDIV] = s->indiv && !s->off_indiv;
    b[SB_HP] = SHOP_MIN(s->mult, s->use_mult);   /* (the coin multiplier level) */ b[SB_NODRAIN] = s->nodrain && !s->off_nodrain;
    b[SB_AZOOM] = SHOP_MIN(s->a_zoom, s->use_azoom); b[SB_QZOOM] = SHOP_MIN(s->q_zoom, s->use_qzoom); b[SB_ULT] = (uint8_t)(s->g3_ult | s->g4_ult << 1 | host_widescreen() << 2 | host_compact_panel() << 3 | host_screen_wrap() << 4 | host_split_screen() << 5 | ((s->g3_chests && !s->off_g3chests) || getenv("G4CHESTFREE")) << 6);   /* (G4CHESTFREE=1: test aid) */
}
void mods_shop_mine(uint8_t *out) { shop_load(); shop_pack(&shop_p[0], out); }
/* HERO COLOURS for the renderer (display only): the colour a seat's player wears, 0..7 per channel; 0 = their own */
int mods_hero_colour(int seat, int *rgb3)
{
    int k;
    if (!mods_enabled || seat < 0 || seat > 3) return 0;
    if (mods_online) k = net_upg[seat][SB_COLOUR];
    else { shop_load(); k = (shop_p[seat].colours >> shop_p[seat].colour & 1) ? shop_p[seat].colour : 0; }
    if (getenv("G4COLOURTEST") && seat < (int)strlen(getenv("G4COLOURTEST"))) k = getenv("G4COLOURTEST")[seat] - '0';   /* test aid:
                                                           G4COLOURTEST=digits -- seat n wears colour digit n (e.g. 1230) */
    if (k <= 0 || k >= SHOP_COLOUR_N) return 0;
    rgb3[0] = shop_colour_rgb[k][0]; rgb3[1] = shop_colour_rgb[k][1]; rgb3[2] = shop_colour_rgb[k][2];
    return k;
}   /* before going online: Player 1 */
static int ultimate(void);
static const uint8_t *shop_levels(int seat)            /* the upgrades of the hero in that seat */
{
    static uint8_t t[NET_UPG], none[NET_UPG];
    if (ultimate() || horde_on) return none;             /* the Ultimate Challenge, HORDE MODE (user 2026-12-14: "a little too
                                                           easy"): no shop upgrades */
    if (mods_online) return net_upg[seat & 3];
    shop_load(); shop_pack(&shop_p[seat & 3], t);
    return t;
}
static int shop_profile(int seat)                       /* this computer's profile for a seat, -1 = someone else's */
{
    return mods_online ? (seat == net_seat[net_player] ? 0 : -1) : seat & 3;
}
static int shop_mode(void) { uint16_t m = rd16(0xFFE838); return mods_enabled && (m == 0 || m == 1); }
static int shop_class(int p)                            /* the hero class a player plays */
{
    extern int16_t g4_hero_class_tab[4];
    return g4_hero_class_tab[p & 3] >= 0 ? g4_hero_class_tab[p & 3] & 3 : rd16(0xFF0040 + 0x2C4u * (uint32_t)(p & 3) + 0xB4) & 3;
}
/* power-ups the shop gives a player now: start (when joining) or permanent (every frame) */
static int shop_pw_mask(int p, int perm)
{
    const uint8_t *lv = shop_levels(p); int m = rd16(0xFFE838) == 1, h = shop_class(p);
    return lv[(perm ? (m ? SB_QPERM : SB_PERM) : (m ? SB_QSTART : SB_START)) + h];
}
static void shop_set_pw(M68K *c, int p, int mask, int mask2 = 0)   /* counters in mask set to at least 1, in mask2 to at
                                                           least 2 (+ 0x5A8A recalculates) */
{
    uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p; int k, any = 0;
    uint16_t mx[6];
    for (k = 0; k < 6; k++) mx[k] = rd16(pl + 0x2B8 + 2u * (uint32_t)k);
    for (k = 0; k < 6; k++) {
        int want = (mask2 >> k & 1) ? 2 : (mask >> k & 1) ? 1 : 0;
        if (want && rd16(pl + 0x96 + 2u * (uint32_t)k) < want) { wr16(pl + 0x96 + 2u * (uint32_t)k, (uint16_t)want); any = 1; }
    }
    if (any) { uint32_t a0 = c->a[0]; c->a[0] = pl; JSR(c, 0x0FD020, 0x005A8A); c->a[0] = a0; }
    if (any && rd16(0xFFE838) == 1) {                    /* Quest: 0x11650 raised the maximum ($2B8..) by 2 but left the
                                                            current stat ($2AC..) as it was -- the hero would start 2 low */
        uint32_t a0 = c->a[0];
        for (k = 0; k < 6; k++) {
            int d = (int16_t)rd16(pl + 0x2B8 + 2u * (uint32_t)k) - (int16_t)mx[k];
            if (d > 0) wr16(pl + 0x2AC + 2u * (uint32_t)k, (uint16_t)((int16_t)rd16(pl + 0x2AC + 2u * (uint32_t)k) + d));
        }
        c->a[0] = pl; JSR(c, 0x0FD020, 0x011770); c->a[0] = a0;   /* speeds etc. from the raised stats (+ the 0..20 cap) */
    }
}
static int shop_eq_bits(int p)                           /* a player's START gear bits (1 weapon 2 armor 4 shield), switched
                                                           on -- also in the Ultimate Challenge (user 2026-12-12: "throw the
                                                           player a bone"), which otherwise blanks every shop upgrade */
{
    static uint8_t t[NET_UPG];
    if (getenv("G4EQTEST")) return atoi(getenv("G4EQTEST"));   /* test aid: pretend these START gear bits are bought */
    if (!mods_enabled) return 0;
    if (mods_online) return net_upg[p & 3][SB_EQ + shop_class(p)];
    shop_load(); shop_pack(&shop_p[p & 3], t);
    return t[SB_EQ + shop_class(p)];
}
static void shop_set_eq(M68K *c, int p)                  /* Quest (GAUNTLET III and IV, user 2026-12-12): START WITH THE BEST
                                                           GEAR (never lowers) */
{
    uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p, a0; int k, m = shop_eq_bits(p), any = 0;
    uint16_t mx[6];
    if (rd16(0xFFE838) != 1 || !m) return;
    for (k = 0; k < 3; k++)
        if ((m >> k & 1) && rd16(pl + 0x298 + 2u * (uint32_t)k) < shop_eq_best[k]) { wr16(pl + 0x298 + 2u * (uint32_t)k, shop_eq_best[k]); any = 1; }
    if (!any) return;
    for (k = 0; k < 6; k++) mx[k] = rd16(pl + 0x2B8 + 2u * (uint32_t)k);
    a0 = c->a[0]; c->a[0] = pl;
    JSR(c, 0x0FD020, 0x011680);                         /* the stats with the new gear ($2B8.., $27E) */
    for (k = 0; k < 6; k++) {                            /* the current stats ($2AC..) move by as much as the maxima */
        int d = (int16_t)rd16(pl + 0x2B8 + 2u * (uint32_t)k) - (int16_t)mx[k];
        wr16(pl + 0x2AC + 2u * (uint32_t)k, (uint16_t)((int16_t)rd16(pl + 0x2AC + 2u * (uint32_t)k) + d));
    }
    JSR(c, 0x0FD020, 0x011770);                         /* (as the merchant does after a sale, 0xFF9C) */
    c->a[0] = a0;
    if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld shop: player %d gets the best gear %d: slots %d %d %d\n", cur_frame, p, m,
                                      rd16(pl + 0x298), rd16(pl + 0x29A), rd16(pl + 0x29C));
}
static int g3_ration[4];                                 /* CAMP RATIONS: a ration still carried, by player */
static void shop_sound(M68K *c, int s);
static int shop_g2_active(void);
static void shop_join(M68K *c, int p)                    /* a hero joined (from play_tick) */
{
    uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p;
    shop_set_eq(c, p);
    if (rd16(0xFFE838) == 0) {                           /* STARTER ITEMS (Arcade): potions and keys at the start of a game */
        int b = shop_levels(p)[SB_START2], pot = b >> 2 & 3, key = b >> 4 & 3, v;
        if (pot) { v = rd16(pl + 0xCE) + pot; wr16(pl + 0xCE, (uint16_t)(v > 99 ? 99 : v)); }
        if (key) { v = rd16(pl + 0xCC) + key; wr16(pl + 0xCC, (uint16_t)(v > 99 ? 99 : v)); }
        if ((pot || key) && getenv("G4MODDEBUG")) fprintf(stderr, "f%ld shop: player %d starts with +%d potions, +%d keys\n", cur_frame, p, pot, key);
    }
    g3_ration[p] = 0;
    if (rd16(0xFFE838) == 1 && mods_quest_nes() && rd8(0xFFE86D)) {   /* GAUNTLET III, a NEW quest: the merchant's first
                                                           meeting is still to come ($FFE86D; not after a password or save) */
        int b = shop_levels(p)[SB_G3START];
        if (b & 1) g3_ration[p] = 1;
        if (b & 2) { wr16(pl + 0xCC, (uint16_t)(rd16(pl + 0xCC) + 1)); wr16(pl + 0xCE, (uint16_t)(rd16(pl + 0xCE) + 1)); }
        if (b && getenv("G4MODDEBUG")) fprintf(stderr, "f%ld shop: player %d new quest: ration %d, pouch %d\n", cur_frame, p, b & 1, b >> 1 & 1);
    }
    if (rd16(0xFFE838) == 1) shop_set_pw(c, p, shop_pw_mask(p, 0), shop_pw_mask(p, 1));   /* Quest: the second tier is a
                                                           DOUBLE dose at the start (user 2026-12-12), not "never lost" */
    else shop_set_pw(c, p, shop_pw_mask(p, 0) | shop_pw_mask(p, 1));
    if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld shop: player %d (hero %d) joins, power-ups %02X perm %02X\n", cur_frame, p, shop_class(p),
                                      shop_pw_mask(p, 0), shop_pw_mask(p, 1));
}
/* SHOP POINTS FROM BATTLE (user 2026-12-14: no upgrades there, "let's add some incentive: award points for versus mode and how
   long you last in Horde Mode"): a seat's points go to this computer's profile for it (shop_profile); G4NOSTATS (tests): logged
   only, shop.cfg untouched. */
static long long battle_pts[4];                          /* what each seat earned this game (for the banners) */
static void shop_award(int p, long long pts, const char *why)
{
    int prof = shop_profile(p);
    if (pts <= 0) return;
    battle_pts[p & 3] += pts;
    if (getenv("G4MODDEBUG") || getenv("G4HORDELOG") || getenv("G4CPULOG"))
        fprintf(stderr, "f%ld shop: player %d (profile %d) +%lld points (%s)\n", cur_frame, p + 1, prof + 1, pts, why);
    if (prof < 0 || getenv("G4NOSTATS")) return;
    shop_load(); shop_p[prof].points += pts;
    if (shop_p[prof].points > SHOP_POINTS_MAX) shop_p[prof].points = SHOP_POINTS_MAX;
    shop_save();
}
static uint32_t rec_base[4];                          /* Record mode: score per coin when the hero joined (a password
                                                           can bring back an earlier run: only what is gained now pays) */
static uint32_t score_per_coin(uint32_t pl) { uint32_t co = rd16(pl + 0xD0); return co ? rd32(pl + 0xC6) / co : 0; }
static void shop_tick(M68K *c)
{
    static uint16_t was[4], pw_was[4]; int p;
    for (p = 0; p < 4; p++) {
        uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p; uint16_t co = rd16(pl + 0xD0); int k, now = 0;
        if (!was[p] && co && shop_mode()) shop_join(c, p);
        if (!was[p] && co && mods_enabled && rd16(0xFFE838) == 3) rec_base[p] = score_per_coin(pl);
        was[p] = co;
        if (!co || !shop_mode()) { pw_was[p] = 0; continue; }
        if (p == 0 && getenv("G4SHOPPWAT")) {           /* test aid: G4SHOPPWAT=frame,k,v -- player 1's power-up counter k = v */
            long f = 0; int kk = 0, v = 0;
            if (sscanf(getenv("G4SHOPPWAT"), "%ld,%d,%d", &f, &kk, &v) == 3 && cur_frame == f) wr16(pl + 0x96 + 2u * (uint32_t)(kk % 6), (uint16_t)v); }
        if (ultimate()) {                                /* the Ultimate Challenge: health locked */
            uint32_t cap = quest_nes ? 750 : 2000;
            if (rd32(pl + 0x134) != cap) wr32(pl + 0x134, cap);
            if ((int32_t)rd32(pl + 0xB6) > (int32_t)cap) wr32(pl + 0xB6, cap);
        }
        if (rd16(0xFFE838) != 1 && shop_pw_mask(p, 1)) shop_set_pw(c, p, shop_pw_mask(p, 1));   /* permanent: never lost (Arcade;
                                                           Quest's second tier is DOUBLE, given at the start) */
        if (rd16(0xFFE838) == 1 && !mods_quest_nes()) {  /* GAUNTLET IV Quest */
            int prof = shop_profile(p);
            if (shop_levels(p)[SB_G4 + shop_class(p)] & G4U_RING) wr8(pl + 0x16C, 0xFF);   /* the HEAL RING, always worn */
            if (rd16(pl + 0x29E) && prof >= 0) { shop_load(); if (!shop_p[prof].orb) { shop_p[prof].orb = 1; shop_save(); } }   /* DEFEND ORB held */
            if (prof >= 0) {                             /* best gear held, towers finished (crystal bits +$16D): unlock shop items */
                int h = shop_class(p), eq = 0, tw = (getenv("G4TOWERBITS") ? atoi(getenv("G4TOWERBITS")) : rd8(pl + 0x16D)) & 0x0F;   /* (test aid) */
                for (k = 0; k < 3; k++) if (rd16(pl + 0x298 + 2u * (uint32_t)k) == shop_eq_best[k]) eq |= 1 << k;
                if ((eq & ~shop_p[prof].eq_seen[h]) || (tw & ~shop_p[prof].tower[h])) {
                    shop_load(); shop_p[prof].eq_seen[h] |= (uint8_t)eq; shop_p[prof].tower[h] |= (uint8_t)tw; shop_save();
                    if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld shop: profile %d hero %d best gear %d towers %d\n", cur_frame, prof + 1, h,
                                                      shop_p[prof].eq_seen[h], shop_p[prof].tower[h]);
                }
            }
        }
        if (getenv("G4HPLOG") && cur_frame % 60 == 0)    /* test aid: each hero's health, keys, potions once a second */
            fprintf(stderr, "f%ld hp: player %d health %d keys %d potions %d\n", cur_frame, p + 1, (int)rd32(pl + 0xB6), rd16(pl + 0xCC), rd16(pl + 0xCE));
        if (g3_ration[p] && mods_quest_nes() && rd16(0xFFE838) == 1 && shop_g2_active()) {   /* CAMP RATIONS: eaten by itself below 300 */
            int32_t hp = (int32_t)rd32(pl + 0xB6), mx = (int32_t)rd32(pl + 0x134);
            if (hp > 0 && hp < 300) {
                hp += 100; if (mx > 0 && hp > mx) hp = mx;   /* (a food item: 0x7926 gives 100, capped at the maximum) */
                wr32(pl + 0xB6, (uint32_t)hp); g3_ration[p] = 0;
                shop_sound(c, 0x0D + shop_class(p));   /* (the eating sound, 0x0D + hero) */
                snprintf(banner, sizeof banner, "%s EATS A RATION", shop_hero_name[shop_class(p)]); banner_until = cur_frame + 120;
                if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld shop: player %d eats a ration, health %d\n", cur_frame, p, hp);
            }
        }
        if (rd16(0xFFE838) == 0 && !level_my) {         /* ARCADE GOALS: the highest level reached (alone / with company) */
            int prof = shop_profile(p), lv = rd16(0xFFE760), two = (int16_t)rd16(0xFF0B60) >= 1;
            if (prof >= 0 && lv > 0 && lv < 10000 && (lv > shop_p[prof].a_best || (two && lv > shop_p[prof].a_best2))) {
                shop_load();
                if (lv > shop_p[prof].a_best) shop_p[prof].a_best = (uint16_t)lv;
                if (two && lv > shop_p[prof].a_best2) shop_p[prof].a_best2 = (uint16_t)lv;
                if (!getenv("G4NOSTATS")) shop_save();   /* (tests: never written) */
                if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld shop: profile %d Arcade best level %d, with 2+ players %d\n", cur_frame,
                                                  prof + 1, shop_p[prof].a_best, shop_p[prof].a_best2);
            }
        }
        for (k = 0; k < 6; k++) if (rd16(pl + 0x96 + 2u * (uint32_t)k)) now |= 1 << k;
        if (now & ~pw_was[p]) {                          /* a power-up appeared: a hidden potion found (shown in the shop) */
            int prof = shop_profile(p), m = rd16(0xFFE838) == 1, h = shop_class(p);
            if (prof >= 0 && !level_my) {                /* (not in MY MAZES -- user 2026-12-16: "only the real levels") */
                shop_load();
                if (now & ~shop_p[prof].found[m][h]) {
                    shop_p[prof].found[m][h] |= (uint8_t)now; shop_save();
                    if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld shop: profile %d %s hero %d found %02X\n", cur_frame, prof + 1, m ? "Quest" : "Arcade", h, now);
                }
            }
        }
        pw_was[p] = (uint16_t)now;
    }
}
static void (*orig_q_stats)(M68K *);
static void q_stats(M68K *c)                           /* 0x11680: a Quest hero's stats (equipment slots $298/$29A/$29C) */
{
    uint32_t pl = c->a[0];
    if (ultimate() && pl >= 0xFF0040 && pl < 0xFF0040 + 4 * 0x2C4 && !((pl - 0xFF0040) % 0x2C4)) {
        uint16_t e0 = rd16(pl + 0x298), e1 = rd16(pl + 0x29A), e2 = rd16(pl + 0x29C);
        int m = shop_eq_bits((int)((pl - 0xFF0040) / 0x2C4));   /* bought START gear is kept (user 2026-12-12) */
        if (!(m & 1 && e0 == shop_eq_best[0])) wr16(pl + 0x298, 0);
        if (!(m & 2 && e1 == shop_eq_best[1])) wr16(pl + 0x29A, 0);
        if (!(m & 4 && e2 == shop_eq_best[2])) wr16(pl + 0x29C, 0);
        orig_q_stats(c);
        wr16(pl + 0x298, e0); wr16(pl + 0x29A, e1); wr16(pl + 0x29C, e2);
        if (getenv("G4MODDEBUG"))
            fprintf(stderr, "f%ld stats (ultimate, gear %d): hero %06X max %d %d %d %d %d %d\n", cur_frame, m, pl, (int16_t)rd16(pl + 0x2B8),
                    (int16_t)rd16(pl + 0x2BA), (int16_t)rd16(pl + 0x2BC), (int16_t)rd16(pl + 0x2BE), (int16_t)rd16(pl + 0x2C0),
                    (int16_t)rd16(pl + 0x2C2));
        return;
    }
    orig_q_stats(c);
    if (getenv("G4STATBASE") && pl == 0xFF0040) {          /* test aid: player 1's six base stats (as CAMP's raises) */
        int v[6] = {0}; sscanf(getenv("G4STATBASE"), "%d,%d,%d,%d,%d,%d", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]);
        for (int k = 0; k < 6; k++) if (v[k]) wr16(pl + 0x2A0 + 2u * (uint32_t)k, (uint16_t)v[k]);
        orig_q_stats(c);
        for (int k = 0; k < 6; k++) wr16(pl + 0x2AC + 2u * (uint32_t)k, rd16(pl + 0x2B8 + 2u * (uint32_t)k));
    }
    if (getenv("G4MODDEBUG") && pl >= 0xFF0040 && pl < 0xFF0040 + 4 * 0x2C4)
        fprintf(stderr, "f%ld stats: hero %06X max %d %d %d %d %d %d\n", cur_frame, pl, (int16_t)rd16(pl + 0x2B8),
                (int16_t)rd16(pl + 0x2BA), (int16_t)rd16(pl + 0x2BC), (int16_t)rd16(pl + 0x2BE), (int16_t)rd16(pl + 0x2C0),
                (int16_t)rd16(pl + 0x2C2));
}
/* STAT CAP (user 2026-12-12: "the Gramme Sword is travelling at a slow speed"): 0x11770 turns each Quest stat
   ($2AC.. magic, shot power, shot speed, fight, armor, speed) into values from 21-entry tables (0x1180C, 0x1188A,
   0x118DE, 0x11908, 0x119B0, 0x119DA: levels 0-20) with no bounds check. G4 fits exactly: base (shield table row 0)
   + CAMP raises (cap 7, 0x105CC) + one potion (+2; pickup cap 0x7C02) + the best gear = 20 at most. The shop's DOUBLE
   dose (+4) goes past it -> e.g. Valkyrie shot speed 5 + 7 + 4 + GRAMME SWORD 6 = 22 reads the next table's 0s =
   a shot that hardly moves. Stats (current and maximum) are held to 0..20 here, before the lookup. */
static void (*orig_q_derived)(M68K *);
static void q_derived(M68K *c)                         /* 0x11770: a Quest hero's derived values from the stats */
{
    uint32_t pl = c->a[0];
    if (mods_enabled && !getenv("G4NOSTATCAP") && pl >= 0xFF0040 && pl < 0xFF0040 + 4 * 0x2C4 && !((pl - 0xFF0040) % 0x2C4))
        for (int k = 0; k < 12; k++) {                   /* $2AC.. current, $2B8.. maximum */
            int16_t v = (int16_t)rd16(pl + 0x2AC + 2u * (uint32_t)k);
            if (v > 20) wr16(pl + 0x2AC + 2u * (uint32_t)k, 20); else if (v < 0) wr16(pl + 0x2AC + 2u * (uint32_t)k, 0);
        }
    orig_q_derived(c);
}
/* Record mode has no game over (out of health = the next coin, 99 of them): a run ends with ABORT on the results
   screen after a level (0x186D4: CONTINUE / ABORT -> $FFE792 set, then 0x829C for each hero). That pays the score per
   coin gained since the hero joined (user 2026-11-30: prices are in score, so 1 point of score = 1 shop point). */
static void (*orig_rec_leave)(M68K *);
static void rec_leave(M68K *c)                         /* 0x829C, a0 = hero */
{
    uint32_t pl = c->a[0];
    if (mods_enabled && rd16(0xFFE838) == 3 && rd8(0xFFE792) && pl >= 0xFF0040 && pl < 0xFF0040 + 4 * 0x2C4 && !((pl - 0xFF0040) % 0x2C4)
        && rd16(pl + 0xD0)) {
        int p = (int)((pl - 0xFF0040) / 0x2C4), prof = shop_profile(p);
        uint32_t spc = score_per_coin(pl);
        long long got = spc > rec_base[p] ? (long long)(spc - rec_base[p]) : 0;
        rec_base[p] = spc;
        if (prof >= 0 && got > 0) {
            shop_load(); shop_p[prof].points += got;
            if (shop_p[prof].points > SHOP_POINTS_MAX) shop_p[prof].points = SHOP_POINTS_MAX;
            shop_save();
            snprintf(banner, sizeof banner, "PLAYER %d: %lld SHOP POINTS", prof + 1, got); banner_until = cur_frame + 240;
        }
        if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld shop: Record run ends, player %d (profile %d): %u per coin -> %lld points\n", cur_frame, p, prof + 1, spc, got);
    }
    orig_rec_leave(c);
}
/* ---- the SHOP screens (SELECT PLAY -> SHOP, not online): PLAYER 1-4 -> ARCADE MODE / QUEST MODE -> a division ->
   its items (only what can be bought now, as the user's notes say: each ladder shows its next step). A/C buys, B goes
   back. Lines are at most 21 characters (the game's menu box); prices as 750K / 1.25M. */
#define SHOP_W 21
#define SHOP_LINES 16
static uint32_t shop_str(int len) { char b[40]; memset(b, ' ', (size_t)len); b[len] = 0; return put_string(b); }
static void shop_set(uint32_t a, int len, const char *t)
{
    int i; for (i = 0; i < len; i++) wr8(a + (uint32_t)i, (uint8_t)(*t ? *t++ : ' '));
}
static void shop_sound(M68K *c, int s) { M68K save = *c; c->d[1] = (uint32_t)s; JSR(c, 0x01EF06, 0x01F616); save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save; }
static void shop_money(char *o, long v)                 /* 750K, 1.25M, 10M, 1B */
{
    if (v >= 1000000000 && v % 100000000 == 0) { if (v % 1000000000 == 0) sprintf(o, "%ldB", v / 1000000000); else sprintf(o, "%ld.%ldB", v / 1000000000, v / 100000000 % 10); }
    else if (v >= 1000000) { if (v % 1000000 == 0) sprintf(o, "%ldM", v / 1000000); else if (v % 100000 == 0) sprintf(o, "%ld.%ldM", v / 1000000, v / 100000 % 10);
                        else sprintf(o, "%ld.%02ldM", v / 1000000, v / 10000 % 100); }
    else if (v >= 1000) sprintf(o, "%ldK", v / 1000); else sprintf(o, "%ld", v);
}
static void shop_line(char *o, const char *name, long price)   /* name left, price right */
{
    char pr[32]; int n;
    if (price > 0) shop_money(pr, price); else if (price == 0) strcpy(pr, ""); else strcpy(pr, price == -1 ? "OWNED" : "MAX");
    n = SHOP_W - (int)strlen(pr) - (*pr ? 1 : 0);        /* (a space before the price, always) */
    snprintf(o, SHOP_W + 1, "%-*.*s%s%s", n, n, name, *pr ? " " : "", pr);
}
typedef struct { char text[SHOP_W + 1]; int kind, arg; long price; char desc[112]; } ShopItem;   /* kind 0 = information only;
                                                           desc: shown under the box for the item under the cursor ('|' = new line) */
enum { SI_NONE, SI_START, SI_PERM, SI_CRED, SI_INF, SI_INDIV, SI_HP, SI_NODRAIN, SI_XP, SI_G3ULT, SI_G4ULT, SI_G4, SI_OPEN, SI_ZOOM,
       SI_G3CHEST, SI_T_START, SI_T_PERM, SI_T_XP, SI_T_CRED, SI_T_INF, SI_T_INDIV, SI_T_HP, SI_T_NODRAIN, SI_T_ZOOM, SI_T_G4,
       SI_T_G3CHEST, SI_EQ, SI_T_EQ,
       SI_DRAIN, SI_SPOT, SI_SKEY, SI_FOOD, SI_RATION, SI_POUCH, SI_T_DRAIN, SI_T_SPOT, SI_T_SKEY, SI_T_FOOD, SI_T_RATION, SI_T_POUCH,
       SI_COLOUR, SI_T_COLOUR };   /* SI_T_: ON/OFF */
/* STARTER ITEMS (user 2026-12-17): the ladders' prices */
static const long shop_drain_price[2] = {250000, 1000000}, shop_spot_price[3] = {100000, 250000, 500000},
                  shop_skey_price[2] = {100000, 250000}, shop_food_price[2] = {150000, 400000};
static void shop_zoom_item(char *b, size_t n, int tier, long *price)   /* the next zoom step (tier = owned) */
{
    if (tier >= SHOP_ZOOM_N) { snprintf(b, n, "SEE ENTIRE MAP"); *price = -1; return; }
    if (tier == SHOP_ZOOM_N - 1) { snprintf(b, n, "SEE ENTIRE MAP"); *price = 25000000; return; }
    snprintf(b, n, "ZOOM OUT %d%%", 5 * (tier + 1)); *price = 6250000 + 250000L * tier;   /* (x5 2026-12-04, user: SEE ENTIRE MAP made potion users too strong) */
}
/* the shop's descriptions (user 2026-12-12, their list; '|' = a new line) */
static const char *const shop_pw_long[6] = {"MAGIC POWER", "SHOT POWER", "SHOT SPEED", "FIGHT POWER", "ARMOR", "SPEED"};
#define SHOP_PERM_DESC "THE THIEF CANNOT STEAL IT. POISON WILL NOT DEPRIVE YOU OF IT."
#define SHOP_INF_DESC "PLAY TO YOUR HEART'S CONTENT|OR UNTIL YOU GET BORED."
static const char *const shop_g4_desc[SHOP_G4_N] = {
    "DISABLES DAMAGE TILES IN FIRE TOWER.|HP NO LONGER DECREASES.", "DISABLES WIND TOWER STREAM TILES.",
    "DISABLES NO-SHOT TILES IN QUEST MODE.", "DISABLES NO-MAGIC TILES IN QUEST MODE.", "DISABLES CONFUSE TILES IN THE CASTLE.",
    "DISABLES EARTH TOWER STREAM TILES.", "DISABLES WATER TOWER SLIP TILES."};
static const char *shop_zoom_desc(int tier)
{
    return tier >= SHOP_ZOOM_N - 1 ? "SHOWS THE ENTIRE LEVEL. USE WITH CAUTION WHEN USING HD PACKS." : "SHOWS MORE OF THE MAP.";
}
/* ARCADE GOALS (user 2026-12-17): ARCADE UPGRADES items stay hidden until their goal is met (or one is owned already):
   CREDITS (then INFINITE) -- level 50 reached in Arcade; OWN CREDITS -- level 50 in a game of 2+ players; NO HEALTH DRAIN
   -- level 75; ZOOM -- 10 hours of play in any mode (Statistics' play time; remembered once reached). */
#define SHOP_GOAL_CRED 50
#define SHOP_GOAL_OWN 50
#define SHOP_GOAL_NODRAIN 75
#define SHOP_GOAL_FRAMES (10L * 60 * 60 * 60)
static int stats_play_frames_reached(void);
static int shop_items(const ShopProf *s, int mode, int div, int hero, ShopItem *it)   /* -> count */
{
    int n = 0, j;
#define ADD(name, kd, ag, pr) do { shop_line(it[n].text, name, pr); it[n].kind = (kd); it[n].arg = (ag); it[n].price = (pr); it[n].desc[0] = 0; n++; } while (0)
#define DESC(...) snprintf(it[n - 1].desc, sizeof it[n - 1].desc, __VA_ARGS__)
    if (div == (mode ? 7 : 5)) {                         /* HERO COLOURS (the same on both menus) */
        for (j = 1; j < SHOP_COLOUR_N; j++) {
            int own = s->colours >> j & 1;
            ADD(shop_colour_name[j], own ? SI_NONE : SI_COLOUR, j, own ? -1 : SHOP_COLOUR_PRICE);
            DESC("YOUR HERO AND YOUR NAME ON THE PANEL IN %s. CHOOSE IT ON THE ON/OFF PAGE.", shop_colour_name[j]);
        }
        return n;
    }
    if (div < 4) {                                       /* a hero's power-ups (+ Quest XP) */
        int h = div;
        for (j = 0; j < 6; j++) {
            int k = shop_pw_order[j]; char b[32];
            if (!(s->found[mode][h] >> k & 1)) continue;
            if (!(s->start[mode][h] >> k & 1)) { snprintf(b, sizeof b, "START %s", shop_pw_name[k]); ADD(b, SI_START, k, 10000000);   /* (Arcade and Quest: user 2026-12-11) */
                DESC("START WITH EXTRA %s", shop_pw_long[k]); }
            else if (!(s->perm[mode][h] >> k & 1)) { snprintf(b, sizeof b, "%s %s", mode ? "DOUBLE" : "PERM", shop_pw_name[k]); ADD(b, SI_PERM, k, mode ? 50000000 : 20000000);   /* (Quest: DOUBLE 50M, user 2026-12-12) */
                if (mode) DESC("START WITH DOUBLE EXTRA %s", shop_pw_long[k]); else DESC(SHOP_PERM_DESC); }
            else { snprintf(b, sizeof b, "%s", shop_pw_name[k]); ADD(b, SI_NONE, k, -1);
                if (mode) DESC("START WITH DOUBLE EXTRA %s", shop_pw_long[k]); else DESC(SHOP_PERM_DESC); }
        }
        if (mode == 1) {
            char b[32];
            if (s->xp[h] < SHOP_XP_N) { snprintf(b, sizeof b, "XP +%d%%", shop_xp_value[s->xp[h]]); ADD(b, SI_XP, h, shop_xp_price[s->xp[h]]); }
            else ADD("XP +100%", SI_NONE, 0, -2);
            DESC("PERMANENTLY INCREASES XP GAINED PER MAP.");
        }
        if (!n || (mode == 1 && n == 1)) { ADD("FIND HIDDEN POTIONS", SI_NONE, 0, 0); DESC("BONUSES CAN BE PURCHASED ONCE HIDDEN POTIONS ARE FOUND."); }
        return n;
    }
    if (mode == 0 && div == 4) {                         /* ARCADE UPGRADES */
        char b[32];
        if (!s->cred && s->a_best < SHOP_GOAL_CRED) ;    /* (hidden until level 50) */
        else if (s->cred < SHOP_CRED_N) { snprintf(b, sizeof b, "CREDITS %d", 10 + s->cred); ADD(b, SI_CRED, 0, shop_cred_price[s->cred]); DESC("ADD ADDITIONAL CREDITS FOR ARCADE MODE."); }
        else if (!s->inf) { ADD("INFINITE CREDITS", SI_INF, 0, 1000000000); DESC(SHOP_INF_DESC); }   /* (1B: user 2026-12-17, it
                                                           would break the game) */
        else { ADD("INFINITE CREDITS", SI_NONE, 0, -1); DESC(SHOP_INF_DESC); }
        if (s->indiv || s->a_best2 >= SHOP_GOAL_OWN) {
            ADD("OWN CREDITS", s->indiv ? SI_NONE : SI_INDIV, 0, s->indiv ? -1 : 500000);
            DESC("CREDITS ARE NO LONGER SHARED BETWEEN ALL PLAYERS.|ALL PLAYERS EACH GET THEIR OWN ASSIGNED AMOUNTS."); }
        if (s->mult < SHOP_MULT_N) { snprintf(b, sizeof b, "COIN MULTIPLIER x%d", shop_mult_value[s->mult]); ADD(b, SI_HP, 0, shop_mult_price[s->mult]);
            DESC("1 COIN X %d = %d HP", shop_mult_value[s->mult], 2000 * shop_mult_value[s->mult]); }
        else { ADD("COIN MULTIPLIER x8", SI_NONE, 0, -2); DESC("1 COIN X 8 = 16000 HP"); }
        if (!s->nodrain || s->drain) {                  /* (no use once NO HEALTH DRAIN is owned) */
            if (s->drain < 2) { snprintf(b, sizeof b, "SLOWER DRAIN %d%%", 25 * (s->drain + 1)); ADD(b, SI_DRAIN, 0, shop_drain_price[s->drain]); }
            else ADD("SLOWER DRAIN 50%", SI_NONE, 0, -2);
            DESC("HEALTH COUNTS DOWN %s SLOWER.", s->drain ? "50%" : "25%"); }
        if (s->nodrain || s->a_best >= SHOP_GOAL_NODRAIN) {
            ADD("NO HEALTH DRAIN", s->nodrain ? SI_NONE : SI_NODRAIN, 0, s->nodrain ? -1 : 100000000);
            DESC("HEALTH NO LONGER GOES DOWN ON ITS OWN."); }
        if (s->spot < 3) { snprintf(b, sizeof b, "START POTION x%d", s->spot + 1); ADD(b, SI_SPOT, 0, shop_spot_price[s->spot]); }
        else ADD("START POTION x3", SI_NONE, 0, -2);
        DESC("START EACH ARCADE GAME WITH %d MAGIC POTION%s.", s->spot < 3 ? s->spot + 1 : 3, s->spot ? "S" : "");
        if (s->skey < 2) { snprintf(b, sizeof b, "START KEY x%d", s->skey + 1); ADD(b, SI_SKEY, 0, shop_skey_price[s->skey]); }
        else ADD("START KEY x2", SI_NONE, 0, -2);
        DESC("START EACH ARCADE GAME WITH %d KEY%s.", s->skey < 2 ? s->skey + 1 : 2, s->skey ? "S" : "");
        if (s->food < 2) { snprintf(b, sizeof b, "HEARTY FOOD +%d%%", 10 * (s->food + 1)); ADD(b, SI_FOOD, 0, shop_food_price[s->food]); }
        else ADD("HEARTY FOOD +20%", SI_NONE, 0, -2);
        DESC("FOOD GIVES %d%% MORE HEALTH IN ARCADE MODE.", s->food < 2 ? 10 * (s->food + 1) : 20);
        if (s->a_zoom || s->playtime || stats_play_frames_reached()) {
            long pr; shop_zoom_item(b, sizeof b, s->a_zoom, &pr); ADD(b, pr < 0 ? SI_NONE : SI_ZOOM, 0, pr); DESC("%s", shop_zoom_desc(s->a_zoom)); }
        return n;
    }
    if (mode == 1 && div == 4) {                         /* QUEST MODE UPGRADES (zoom) */
        char b[32]; long pr;
        if (s->q_zoom || s->playtime || stats_play_frames_reached()) {   /* (the same goal as Arcade's: one ZOOM) */
            shop_zoom_item(b, sizeof b, s->q_zoom, &pr); ADD(b, pr < 0 ? SI_NONE : SI_ZOOM, 1, pr); DESC("%s", shop_zoom_desc(s->q_zoom)); }
        else ADD("NOTHING HERE YET", SI_NONE, 0, 0);
        return n; }
    if (mode == 1 && div == 5) {                         /* GAUNTLET III */
        ADD("UNLOCKED CHESTS", s->g3_chests ? SI_NONE : SI_G3CHEST, 0, s->g3_chests ? -1 : 10000000);   /* (user 2026-12-08) */
        DESC("LOCKED CHESTS NO LONGER REQUIRE KEYS TO OPEN.");
        ADD("CAMP RATIONS", s->ration ? SI_NONE : SI_RATION, 0, s->ration ? -1 : 200000);
        DESC("EACH NEW QUEST STARTS WITH A RATION, EATEN BY ITSELF WHEN HEALTH FIRST DROPS BELOW 300.");
        ADD("STARTER POUCH", s->pouch ? SI_NONE : SI_POUCH, 0, s->pouch ? -1 : 150000);
        DESC("EACH NEW QUEST STARTS WITH 1 KEY AND 1 MAGIC POTION.");
        if (s->g3_ult || s->g3_done == 15) {             /* hidden until GAUNTLET III is finished with all four heroes (user 2026-12-15) */
            if (s->g3_ult) ADD("ULT. CHALLENGE", SI_NONE, 0, -1);
            else ADD("ULT. CHALLENGE", SI_G3ULT, 0, 500000000);   /* (the full name does not fit beside 500M) */
            DESC("START WITH 750HP. DISABLES UPGRADES (BUT NOT START GEAR), SHOPS AND XP. FINISH FOR A SURPRISE.");
        }
        return n;
    }
    if (mode == 1 && div == 6 && hero < 0) {             /* GAUNTLET IV: the heroes, then the Ultimate Challenge */
        for (j = 0; j < 4; j++) ADD(shop_hero_name[j], SI_OPEN, j, 0);
        if (s->g4_ult || s->g4_done == 15) {             /* hidden until GAUNTLET IV is finished with all four heroes (user 2026-12-15) */
            if (s->g4_ult) ADD("ULT. CHALLENGE", SI_NONE, 0, -1);
            else ADD("ULT. CHALLENGE", SI_G4ULT, 0, 500000000);
            DESC("DISABLES UPGRADES (BUT NOT START GEAR), SHOPS AND XP. FINISH FOR A SURPRISE.");
        }
        return n;
    }
    if (mode == 1 && div == 6) {                         /* GAUNTLET IV, one hero */
        for (j = 0; j < SHOP_G4_N; j++) {
            int own = s->g4[hero] >> j & 1;
            if (j == 4 && !s->orb) continue;             /* CONFUSE: after the DEFEND ORB */
            if (!own && shop_g4_tower[j] >= 0 && !((s->tower[0] | s->tower[1] | s->tower[2] | s->tower[3]) >> shop_g4_tower[j] & 1)) continue;   /* (user
                                                           2026-12-12: hidden until ANY hero has finished that tower) */
            ADD(shop_g4_name[j], own ? SI_NONE : SI_G4, j, own ? -1 : shop_g4_price[j]); DESC("%s", shop_g4_desc[j]);
        }
        for (int o = 0; o < 3; o++) {                    /* START WITH THE BEST GEAR: after holding it once */
            j = shop_eq_order[o];
            if (!(s->eq_seen[hero] >> j & 1)) continue;
            if (s->eq[hero] >> j & 1) ADD(shop_eq_name[hero & 3][j], SI_NONE, j, -1);
            else ADD(shop_eq_name[hero & 3][j], SI_EQ, j, shop_eq_price[j]);   /* (no "START": BLAST KNUCKLE + price fills the line) */
            DESC("START WITH %s IN GAUNTLET III AND IV, ULT. CHALLENGE TOO.", shop_eq_long[hero & 3][j]);
        }
        return n;
    }
#undef ADD
    return n;
}
/* ON/OFF pages (user 2026-12-01): the same divisions as buying, listing only what the player owns. Plain items switch
   ON / OFF; items with levels step OFF -> level 1 -> ... -> the highest owned (= ON, also after buying more) -> OFF. */
static void shop_level_name(char *b, size_t n, int kind, int t)   /* an owned level's name (t >= 1) */
{
    switch (kind) {
    case SI_T_CRED: snprintf(b, n, "CREDITS %d", 9 + t); break;
    case SI_T_HP: snprintf(b, n, "COIN MULTIPLIER x%d", shop_mult_value[t - 1]); break;
    case SI_T_XP: snprintf(b, n, "XP +%d%%", shop_xp_value[t - 1]); break;
    case SI_T_DRAIN: snprintf(b, n, "SLOWER DRAIN %d%%", 25 * t); break;
    case SI_T_SPOT: snprintf(b, n, "START POTION x%d", t); break;
    case SI_T_SKEY: snprintf(b, n, "START KEY x%d", t); break;
    case SI_T_FOOD: snprintf(b, n, "HEARTY FOOD +%d%%", 10 * t); break;
    default: if (t >= SHOP_ZOOM_N) snprintf(b, n, "SEE ENTIRE MAP"); else snprintf(b, n, "ZOOM OUT %d%%", 5 * t); break;
    }
}
static void shop_onoff(char *o, const char *name, int on)
{
    int n = SHOP_W - (on ? 2 : 3);
    snprintf(o, SHOP_W + 1, "%-*.*s%s", n, n, name, on ? "ON" : "OFF");
}
static int shop_toggles(const ShopProf *s, int mode, int div, int hero, ShopItem *it)   /* -> count */
{
    int n = 0, j; char b[32];
#define TOG(name, kd, ag, on) do { shop_onoff(it[n].text, name, on); it[n].kind = (kd); it[n].arg = (ag); it[n].price = 0; it[n].desc[0] = 0; n++; } while (0)
#define INFO(name, kd, ag) do { shop_line(it[n].text, name, 0); it[n].kind = (kd); it[n].arg = (ag); it[n].price = 0; it[n].desc[0] = 0; n++; } while (0)
#define LEVEL(kd, ag, owned, use) do { int e_ = (use) < (owned) ? (use) : (owned); \
        shop_level_name(b, sizeof b, kd, e_ ? e_ : (owned)); TOG(b, kd, ag, e_ > 0); } while (0)
    if (div == (mode ? 7 : 5)) {                         /* HERO COLOURS: the one worn (one at a time) */
        if (s->colours) for (j = 0; j < SHOP_COLOUR_N; j++) if (!j || (s->colours >> j & 1)) TOG(shop_colour_name[j], SI_T_COLOUR, j, s->colour == j);
    } else if (div < 4) {
        int h = div;
        for (j = 0; j < 6; j++) {
            int k = shop_pw_order[j];
            if (s->start[mode][h] >> k & 1) { snprintf(b, sizeof b, "START %s", shop_pw_name[k]); TOG(b, SI_T_START, k, !(s->off_start[mode][h] >> k & 1)); }
            if (s->perm[mode][h] >> k & 1) { snprintf(b, sizeof b, "%s %s", mode ? "DOUBLE" : "PERM", shop_pw_name[k]); TOG(b, SI_T_PERM, k, !(s->off_perm[mode][h] >> k & 1)); }
        }
        if (mode == 1 && s->xp[h]) LEVEL(SI_T_XP, h, s->xp[h], s->use_xp[h]);
    } else if (mode == 0 && div == 4) {
        if (s->cred) LEVEL(SI_T_CRED, 0, s->cred, s->use_cred);
        if (s->inf) TOG("INFINITE CREDITS", SI_T_INF, 0, !s->off_inf);
        if (s->indiv) TOG("OWN CREDITS", SI_T_INDIV, 0, !s->off_indiv);
        if (s->mult) LEVEL(SI_T_HP, 0, s->mult, s->use_mult);
        if (s->drain) LEVEL(SI_T_DRAIN, 0, s->drain, s->use_drain);
        if (s->nodrain) TOG("NO HEALTH DRAIN", SI_T_NODRAIN, 0, !s->off_nodrain);
        if (s->spot) LEVEL(SI_T_SPOT, 0, s->spot, s->use_spot);
        if (s->skey) LEVEL(SI_T_SKEY, 0, s->skey, s->use_skey);
        if (s->food) LEVEL(SI_T_FOOD, 0, s->food, s->use_food);
        if (s->a_zoom) LEVEL(SI_T_ZOOM, 0, s->a_zoom, s->use_azoom);
    } else if (mode == 1 && div == 4) {
        if (s->q_zoom) LEVEL(SI_T_ZOOM, 1, s->q_zoom, s->use_qzoom);
    } else if (mode == 1 && div == 5) {
        if (s->g3_chests) TOG("UNLOCKED CHESTS", SI_T_G3CHEST, 0, !s->off_g3chests);
        if (s->ration) TOG("CAMP RATIONS", SI_T_RATION, 0, !s->off_ration);
        if (s->pouch) TOG("STARTER POUCH", SI_T_POUCH, 0, !s->off_pouch);
    } else if (mode == 1 && div == 6 && hero < 0) {
        for (j = 0; j < 4; j++) INFO(shop_hero_name[j], SI_OPEN, j);
    } else if (mode == 1 && div == 6) {
        for (j = 0; j < SHOP_G4_N; j++) if (s->g4[hero] >> j & 1) TOG(shop_g4_name[j], SI_T_G4, j, !(s->off_g4[hero] >> j & 1));
        for (int o = 0; o < 3; o++) { j = shop_eq_order[o]; if (s->eq[hero] >> j & 1) TOG(shop_eq_name[hero & 3][j], SI_T_EQ, j, !(s->off_eq[hero] >> j & 1)); }
    }
    if (!n) INFO("NOTHING BOUGHT YET", SI_NONE, 0);
#undef TOG
#undef INFO
#undef LEVEL
    return n;
}
static void shop_toggle(ShopProf *s, int mode, int div, int hero, const ShopItem *it)
{
    int h = div < 4 ? div : hero, k = it->arg;
    uint8_t *use = NULL, owned = 0;
    switch (it->kind) {
    case SI_T_START: s->off_start[mode][h] ^= (uint8_t)(1 << k); return;
    case SI_T_PERM: s->off_perm[mode][h] ^= (uint8_t)(1 << k); return;
    case SI_T_G4: s->off_g4[h] ^= (uint8_t)(1 << k); return;
    case SI_T_EQ: s->off_eq[h] ^= (uint8_t)(1 << k); return;
    case SI_T_INF: s->off_inf ^= 1; return;
    case SI_T_INDIV: s->off_indiv ^= 1; return;
    case SI_T_NODRAIN: s->off_nodrain ^= 1; return;
    case SI_T_G3CHEST: s->off_g3chests ^= 1; return;
    case SI_T_RATION: s->off_ration ^= 1; return;
    case SI_T_COLOUR: s->colour = (uint8_t)k; return;
    case SI_T_POUCH: s->off_pouch ^= 1; return;
    case SI_T_DRAIN: use = &s->use_drain; owned = s->drain; break;
    case SI_T_SPOT: use = &s->use_spot; owned = s->spot; break;
    case SI_T_SKEY: use = &s->use_skey; owned = s->skey; break;
    case SI_T_FOOD: use = &s->use_food; owned = s->food; break;
    case SI_T_CRED: use = &s->use_cred; owned = s->cred; break;
    case SI_T_HP: use = &s->use_mult; owned = s->mult; break;
    case SI_T_XP: use = &s->use_xp[k]; owned = s->xp[k]; break;
    case SI_T_ZOOM: if (k) { use = &s->use_qzoom; owned = s->q_zoom; } else { use = &s->use_azoom; owned = s->a_zoom; } break;
    default: return;
    }
    {   int e = *use < owned ? *use : owned;
        e = !e ? 1 : e >= owned ? 0 : e + 1;
        *use = (uint8_t)(e >= owned ? 255 : e);
    }
    if (it->kind == SI_T_ZOOM) s->use_azoom = s->use_qzoom = *use;   /* (one ZOOM) */
}
static void shop_buy(ShopProf *s, int mode, int div, int hero, const ShopItem *it)
{
    int h = div < 4 ? div : hero;
    switch (it->kind) {
    case SI_START: s->start[mode][h] |= (uint8_t)(1 << it->arg); break;
    case SI_PERM: s->perm[mode][h] |= (uint8_t)(1 << it->arg); break;
    case SI_CRED: s->cred++; break;
    case SI_INF: s->inf = 1; break;
    case SI_INDIV: s->indiv = 1; break;
    case SI_HP: s->mult++; break;
    case SI_NODRAIN: s->nodrain = 1; break;
    case SI_XP: s->xp[h]++; break;
    case SI_G3ULT: s->g3_ult = 1; break;
    case SI_G3CHEST: s->g3_chests = 1; break;
    case SI_DRAIN: s->drain++; break;
    case SI_SPOT: s->spot++; break;
    case SI_SKEY: s->skey++; break;
    case SI_FOOD: s->food++; break;
    case SI_RATION: s->ration = 1; break;
    case SI_COLOUR: s->colours |= (uint8_t)(1 << it->arg); if (!s->colour) s->colour = (uint8_t)it->arg; break;   /* (worn at once) */
    case SI_POUCH: s->pouch = 1; break;
    case SI_G4ULT: s->g4_ult = 1; break;
    case SI_G4: s->g4[h] |= (uint8_t)(1 << it->arg); break;
    case SI_EQ: s->eq[h] |= (uint8_t)(1 << it->arg); break;
    case SI_ZOOM: s->a_zoom = s->q_zoom = (uint8_t)((s->a_zoom > s->q_zoom ? s->a_zoom : s->q_zoom) + 1); break;   /* (one ZOOM) */
    }
}
/* SHOP DESCRIPTIONS (user 2026-12-12): under the item box, the item under the cursor, word-wrapped to 25 columns (up to 4
   lines), drawn by menu_pad_wrap (the game's menu waits for the pad there every frame) while shopd_on */
enum { SHOPD_W = 25, SHOPD_ROWS = 6 };
static int shopd_on, shopd_last = -2, shopd_n, shopd_row, shopd_rows;
static char shopd_txt[SHOP_LINES][112];
static uint32_t shopd_buf[SHOPD_ROWS];
static void shopd_draw(M68K *c, int item)
{
    char ln[SHOPD_ROWS][SHOPD_W + 1]; int r, nl = 0;
    M68K save = *c;
    memset(ln, 0, sizeof ln);
    if (!shopd_buf[0]) for (r = 0; r < SHOPD_ROWS; r++) shopd_buf[r] = shop_str(SHOPD_W);
    if (item >= 0 && item < shopd_n) {                   /* word wrap; '|' starts a new line */
        const char *t = shopd_txt[item];
        while (*t && nl < shopd_rows) {
            int len = 0, cut = -1;
            while (*t == ' ') t++;
            while (t[len] && t[len] != '|' && len < SHOPD_W) { if (t[len] == ' ') cut = len; len++; }
            if (t[len] && t[len] != '|' && t[len] != ' ' && cut > 0) len = cut;
            memcpy(ln[nl++], t, (size_t)len); t += len;
            if (*t == '|') t++;
        }
    }
    for (r = 0; r < shopd_rows; r++) {                   /* (centred in the 27 columns; blank lines clear the old text) */
        char b[SHOPD_W + 1]; int l = (int)strlen(ln[r]), pad = (SHOPD_W - l) / 2;
        memset(b, ' ', SHOPD_W); b[SHOPD_W] = 0; memcpy(b + pad, ln[r], (size_t)l);
        shop_set(shopd_buf[r], SHOPD_W, b);
        c->d[1] = 2; c->d[2] = 1; c->d[3] = (uint32_t)(shopd_row + r); c->a[1] = shopd_buf[r]; JSR(c, 0x0FD020, 0x01D0F2);
    }
    save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save;
}
static void shop_run(M68K *c)
{
    enum { PL = 18 };
    static uint32_t rec_p, list_p, ps[4], rec_m, list_m, rec_d[2], list_d[2], rec_i, list_i, is[SHOP_LINES], ti;
    static int cur_p, cur_m, cur_d[2], cur_i;
    char t[48]; int p, k;
    if (!rec_p) {
        static const char *const modes[4] = {"ARCADE MODE", "QUEST MODE", "ARCADE ON/OFF", "QUEST ON/OFF"};
        static const char *const div_a[6] = {"WARRIOR", "VALKYRIE", "WIZARD", "ELF", "ARCADE UPGRADES", "HERO COLOURS"};
        static const char *const div_q[8] = {"WARRIOR", "VALKYRIE", "WIZARD", "ELF", "QUEST UPGRADES", "GAUNTLET III", "GAUNTLET IV", "HERO COLOURS"};
        uint32_t tt = put_string("SHOP");
        for (k = 0; k < 4; k++) ps[k] = shop_str(PL);
        list_p = put_long(ps[0]); for (k = 1; k < 4; k++) put_long(ps[k]);
        rec_p = here; for (k = 0; k < 24; k++) wr8(here++, rd8(0x039766 + (uint32_t)k)); wr32(rec_p + 8, tt);
        rec_m = menu_record("SHOP", modes, 4, &list_m);
        rec_d[0] = menu_record("ARCADE MODE", div_a, 6, &list_d[0]); wr16(rec_d[0] + 20, 0x0B + 6 + 1);
        rec_d[1] = menu_record("QUEST MODE", div_q, 8, &list_d[1]); wr16(rec_d[1] + 20, 0x0B + 8 + 1);   /* (taller box) */
        ti = shop_str(SHOP_W);
        for (k = 0; k < SHOP_LINES; k++) is[k] = shop_str(SHOP_W);
        list_i = put_long(is[0]); for (k = 1; k < SHOP_LINES; k++) put_long(is[k]);
        rec_i = here; for (k = 0; k < 24; k++) wr8(here++, rd8(0x039766 + (uint32_t)k)); wr32(rec_i + 8, ti);
    }
    shop_loaded = 0;                                      /* (read the file again: it may have been changed) */
    for (;;) {
        shop_load();
        for (p = 0; p < 4; p++) {                        /* a save edited by hand: "RESET" instead of the points */
            if ((shop_edited >> p) & 1) snprintf(t, sizeof t, "PLAYER%d      RESET", p + 1);
            else snprintf(t, sizeof t, "PLAYER%d %10lld", p + 1, shop_p[p].points);   /* (18 wide: 10 digits fit) */
            shop_set(ps[p], PL, t);
        }
        p = run_menu(c, rec_p, list_p, 4, cur_p);
        if (p < 0) return;
        cur_p = p;
        for (;;) {
            int m = run_menu(c, rec_m, list_m, 4, cur_m), tog;
            if (m < 0) break;
            cur_m = m; tog = m >= 2; m &= 1;             /* lines 3-4: switch owned upgrades ON / OFF */
            for (;;) {
                int d = run_menu(c, rec_d[m], list_d[m], m ? 8 : 6, cur_d[m]), hero = -1;
                if (d < 0) break;
                cur_d[m] = d; cur_i = 0;
                for (;;) {
                    ShopItem it[SHOP_LINES]; int n;
                    ShopProf *s = &shop_p[p];
                    n = tog ? shop_toggles(s, m, d, hero, it) : shop_items(s, m, d, hero, it);
                    if (tog) snprintf(t, sizeof t, "P%d ON/OFF", p + 1); else snprintf(t, sizeof t, "P%d %lld", p + 1, s->points);
                    shop_set(ti, SHOP_W, t);
                    for (k = 0; k < n; k++) shop_set(is[k], SHOP_W, it[k].text);
                    wr16(rec_i + 20, (uint16_t)(0x0B + n + 1));   /* the box (command 0x20: left, top, right, bottom) fits the list */
                    if (cur_i >= n) cur_i = n - 1;
                    for (k = 0; k < n; k++) memcpy(shopd_txt[k], it[k].desc, sizeof shopd_txt[k]);
                    shopd_n = n; shopd_row = 0x0B + n + 2;
                    shopd_rows = 28 - shopd_row; if (shopd_rows > SHOPD_ROWS) shopd_rows = SHOPD_ROWS; if (shopd_rows < 0) shopd_rows = 0;
                    shopd_on = 1; shopd_last = -2;
                    k = run_menu(c, rec_i, list_i, n, cur_i);
                    shopd_on = 0; shopd_draw(c, -1);     /* (the lines cleared) */
                    if (k < 0) { if (hero >= 0) { cur_i = hero; hero = -1; continue; } break; }
                    cur_i = k;
                    if (it[k].kind == SI_OPEN) { hero = it[k].arg; cur_i = 0; continue; }
                    if (tog) {
                        if (it[k].kind == SI_NONE) { shop_sound(c, 0x3C); continue; }
                        shop_toggle(s, m, d, hero, &it[k]); shop_save(); shop_sound(c, 0x3B);
                        if (getenv("G4MODDEBUG")) fprintf(stderr, "shop: player %d switches \"%s\"\n", p + 1, it[k].text);
                        continue;
                    }
                    if (it[k].kind == SI_NONE || s->points < it[k].price) { shop_sound(c, 0x3C); continue; }   /* nothing to buy / too dear */
                    s->points -= it[k].price; shop_buy(s, m, d, hero, &it[k]); shop_save(); shop_sound(c, 0x3B);
                    if (getenv("G4MODDEBUG")) fprintf(stderr, "shop: player %d buys \"%s\" (%lld left)\n", p + 1, it[k].text, s->points);
                }
            }
        }
    }
}
/* HERO VIEWER (user 2026-12-02: "observe each character's walk/animation cycles in each color, in-game"; MODE SELECT,
   offline, under SHOP). The four heroes of one class in the four player colours, from the game's own frames: 0x20774's
   tables + base $42F6 -> 9 tiles (24x24) copied into the players' VRAM slots (tiles 0/9/18/27, palette 0) with a
   sprite each -- so the renderer recolours them by slot (hero_recolour / hero_pack_recolour, the class from
   g4_hero_class_tab, saved and restored) and a graphics pack replaces them like in play. Animations (0x20774):
     WALK  0x35508: class*128 + facing*16 + step*4, 4 steps
     SHOOT 0x35308: class*128 + facing*16 + k*4, 4 frames   ($5E: set at 0x4C8E, which fires the shot)
     FIGHT 0x34F08: class*256 + facing*32 + k*4, 8 frames   ($5C: set at 0x4720 when a monster is in reach, $16B)
   (until 2026-12-06 the viewer had SHOOT and FIGHT the wrong way round -- user: "Elf's Shoot and Fight animations
   are reversed")
     SPIN  0x34E08: class*64 + k*4, 16 frames, no facing    ($5A)
   Facing = the value 0x26C7E gives (0-7). Display only: offline, nothing of the game changes. */
/* MONSTERS AND ITEMS in the viewer (user 2026-12-06: "a similar monster and item viewer to test HD packs"): after the
   four heroes, up/down goes on to the monsters, the generators and the items, drawn from the game's own data as in a
   level. Level start loads the sprite tiles with the plain copier 0x1FF12: VRAM 0x100.. <- 1233 tiles from *(0x42BE)
   (0x511F6), 0xA8.. <- 88 from *(0x42BA) + 40 tiles, 0x9F.. <- the random food (9 from *(0x42EE) + (0xB8 + 9k)
   tiles, 0x1A20E), 0x674.. <- a power-up (4 from *(0x42BA) + (16 + 4k) tiles, 0x1A244). Each monster's picture
   routine (0x20A60..) picks a look word from a table [direction nibble * 8 + step * 2] (direction = active-low
   U1 D2 L4 R8: 14 up, 6 up-right, 7 right, 5 down-right, 13 down, 9 down-left, 11 left, 10 up-left) ORed with the
   palette line of its level (table [level * 2]: 0x2000/0x4000/0x6000); size word $8 (0xA00 3x3, 0x900 3x2, 0x500
   2x2). Death: palette line 0. The thief is streamed like a hero (longs [dir * 16 + step * 4] + *(0x42F2), 9 tiles).
   Generators 0x21BCC: 0x502 ghosts' / 0x51D the others' + table 0x21BFA[level]. Items 0x1A056/0x1A0DE/0x1A166:
   look = ror(0x31F36[code], 3) | 0x31EDE[code]. Lines 1-3 entries 1-15 of the palette are the level's: the game's
   base palette *(0x42C6) (0x63000, loaded by 0x1E99A) gives them while the viewer is open. */
typedef struct { const char *name; uint32_t tab, pal; uint16_t size; uint8_t kind; } MvAct;   /* kind 0 look table, 1 thief */
typedef struct { const char *name; int nact; MvAct act[3]; } MvSub;
static const MvSub mv_subs[] = {
    {"GHOST",    1, {{"WALK", 0x20B68, 0x20B02, 0xA00, 0}}},
    {"GRUNT",    2, {{"WALK", 0x20CAA, 0x20C44, 0xA00, 0}, {"FIGHT", 0x20DD2, 0x20D6C, 0xA00, 0}}},
    {"DEMON",    3, {{"WALK", 0x20F0A, 0x20EA4, 0xA00, 0}, {"FIGHT", 0x21028, 0x20FC2, 0xA00, 0}, {"FIRE", 0x21146, 0x210E0, 0xA00, 0}}},
    {"SORCERER", 2, {{"WALK", 0x212AC, 0x21246, 0xA00, 0}, {"FIGHT", 0x213CA, 0x21364, 0xA00, 0}}},
    {"LOBBER",   2, {{"WALK", 0x21508, 0x214A2, 0x900, 0}, {"THROW", 0x2162C, 0x215C6, 0x900, 0}}},
    {"DEATH",    2, {{"WALK", 0x216EC, 0, 0xA00, 0}, {"FIGHT", 0x21792, 0, 0xA00, 0}}},
    {"THIEF",    3, {{"WALK", 0x21844, 0, 0xA00, 1}, {"ACTION 2", 0x2196C, 0, 0xA00, 1}, {"ACTION 3", 0x21A94, 0, 0xA00, 1}}},
    {"GENERATORS", 2, {{"GHOSTS", 0x502, 0x21BFA, 0xA00, 2}, {"OTHERS", 0x51D, 0x21BFA, 0xA00, 2}}},
    {"ITEMS",    1, {{"", 0, 0, 0, 3}}},
};
enum { MV_N = (int)(sizeof mv_subs / sizeof mv_subs[0]), MV_DYN = 0x5D1 };   /* (free VRAM tiles 0x5D1-0x5FD: streamed pictures) */
static const uint8_t mv_dir[8] = {14, 6, 7, 5, 13, 9, 11, 10};
typedef struct { const char *name; int code, food, power; } MvItem;
static const MvItem mv_items[] = {
    {"KEY", 0x1B, -1, -1}, {"TREAS.1", 0x1E, -1, -1}, {"TREAS.2", 0x1C, -1, -1}, {"INVIS.", 0x1D, -1, -1},
    {"POTION", 0x23, -1, -1}, {"POTION2", 0x24, -1, -1}, {"FOOD 1", 0x22, 0, -1}, {"FOOD 2", 0x22, 1, -1},
    {"FOOD 3", 0x22, 2, -1}, {"CIDER", 0x25, -1, -1}, {"LOOT", 0x1F, -1, -1}, {"MAGIC", 0x26, -1, 0},
    {"SHOT PW", 0x27, -1, 1}, {"SHOT SP", 0x28, -1, 2}, {"FIGHT", 0x29, -1, 3}, {"ARMOR", 0x2A, -1, 4}, {"SPEED", 0x2B, -1, 5},
};
enum { MV_NITEMS = (int)(sizeof mv_items / sizeof mv_items[0]) };
static void mv_copy(uint8_t *vram, int tile, uint32_t src, int n) { memcpy(vram + 32 * (tile & 0x7FF), g4_mem + (src & 0xFFFFFF), 32u * (uint32_t)n); host_plain_src(tile, src & 0xFFFFFF, n); }
static void mv_level_tiles(uint8_t *vram)                /* the sprite tiles a level loads (see above) */
{
    mv_copy(vram, 0x0A8, rd32(0x0042BA) + 40 * 32, 88);
    mv_copy(vram, 0x100, rd32(0x0042BE), 1233);
}
static void mv_palette(void)                             /* the level's colours of lines 1-3, entries 1-15 (base palette;
                                                            monsters use 8-15 too: grunts 9-14, per level) */
{
    uint32_t p = rd32(0x0042C6); int l, i;
    for (l = 1; l < 4; l++) for (i = 1; i < 16; i++) host_cram_set(l * 16 + i, rd16(p + 2u * (uint32_t)(l * 16 + i)));
}
/* the picture of slot k (0-2): look word and size; streamed tiles copied to MV_DYN + 9k */
static void mv_frame(uint8_t *vram, int sub, int act, int face, int step, int k, uint16_t *look, uint16_t *size)
{
    const MvAct *a = &mv_subs[sub].act[act];
    *size = a->size;
    switch (a->kind) {
    case 0:
        *look = (uint16_t)(rd16(a->tab + (uint32_t)(mv_dir[face] * 8 + step * 2)) | (a->pal ? rd16(a->pal + 2u * (uint32_t)k) : 0));
        break;
    case 1:
        mv_copy(vram, MV_DYN + 9 * k, rd32(a->tab + (uint32_t)(mv_dir[face] * 16 + step * 4)) + rd32(0x0042F2), 9);
        *look = (uint16_t)(MV_DYN + 9 * k);
        break;
    case 2:
        *look = (uint16_t)(a->tab + rd16(a->pal + 2u * (uint32_t)k));
        break;
    default: {
        const MvItem *it;
        if (face * 3 + k >= MV_NITEMS) { *size = 0; break; }
        it = &mv_items[face * 3 + k];
        uint16_t w = rd16(0x031F36 + 2u * (uint32_t)it->code);
        *look = (uint16_t)(((w >> 3) | (w << 13)) | rd16(0x031EDE + 2u * (uint32_t)it->code));
        *size = (it->code == 0x1B || it->code == 0x23 || it->code == 0x24 || it->power >= 0) ? 0x500 : 0xA00;
        if (it->food >= 0) {                              /* the random food's tiles (0x1A20E) */
            mv_copy(vram, MV_DYN + 9 * k, rd32(0x0042EE) + 32u * (uint32_t)(0xB8 + 9 * it->food), 9);
            *look = (uint16_t)((*look & 0xF800) | (MV_DYN + 9 * k));
        } else if (it->power >= 0) {                      /* a power-up's tiles (0x1A244) */
            mv_copy(vram, MV_DYN + 9 * k, rd32(0x0042BA) + 32u * (uint32_t)(16 + 4 * it->power), 4);
            *look = (uint16_t)((*look & 0xF800) | (MV_DYN + 9 * k));
        }
    } }
}
static void hero_viewer(M68K *c)
{
    extern int16_t g4_hero_class_tab[4];
    static const char *const cls_name[4] = {"WARRIOR", "VALKYRIE", "WIZARD", "ELF"};
    static const char *const act_name[4] = {"WALK", "SHOOT", "FIGHT", "SPIN"};
    static const char *const col_name[4] = {"RED", "BLUE", "YELLOW", "GREEN"};
    static const char *const lvl_name[3] = {"LEVEL 1", "LEVEL 2", "LEVEL 3"};
    static const int col_x[4] = {1, 7, 13, 20};             /* the colour names' columns (heroes above them) */
    static const int mv_x[3] = {2, 10, 18};                 /* monsters / items: three columns */
    static uint32_t rec, ln[5], lc[4], ll[3];
    static int cls, act, face;                               /* cls 0-3 heroes, 4.. mv_subs */
    int16_t keep_tab[4]; int k, redraw = 1, t = 0, quit = 0, hv_step = -1;
    uint16_t keep_cram[64];
    static uint8_t keep_vram[0x10000];
    uint8_t *vram = host_vram();
    if (!rec) {
        uint32_t tt = put_string("HERO & MONSTER VIEWER");
        rec = here; for (k = 0; k < 24; k++) wr8(here++, rd8(0x039766 + (uint32_t)k)); wr32(rec + 8, tt);
        wr16(rec + 12, 0xFFFF);                           /* no box: its border tiles are in VRAM tiles 0-35, the
                                                             players' slots the heroes are drawn from */
        for (k = 0; k < 5; k++) ln[k] = shop_str(24);
        for (k = 0; k < 4; k++) lc[k] = put_string(col_name[k]);
        for (k = 0; k < 3; k++) ll[k] = shop_str(8);
    }
    for (k = 0; k < 4; k++) keep_tab[k] = g4_hero_class_tab[k];
    for (k = 0; k < 64; k++) keep_cram[k] = host_cram(k);
    memcpy(keep_vram, vram, sizeof keep_vram);
    mv_level_tiles(vram);                                 /* (VRAM 0x9F-0x5FD: not used by these menus' text) */
    while (!quit) {
        int d0, mon = cls >= 4, sub = cls - 4, nact = mon ? mv_subs[sub].nact : 4;
        {   /* test aid G4HEROVIEW="subject,act,face,step;..." (0-based; subject 0-3 heroes, 4.. monsters/items): each
               held 4 frames (logged), then back */
            static int hv_n = -1, hv_c[64][4];
            if (hv_n < 0) { const char *e = getenv("G4HEROVIEW"); hv_n = 0;
                while (e && *e && hv_n < 64 && sscanf(e, "%d,%d,%d,%d", &hv_c[hv_n][0], &hv_c[hv_n][1], &hv_c[hv_n][2], &hv_c[hv_n][3]) == 4) {
                    hv_n++; e = strchr(e, ';'); if (e) e++; } }
            if (hv_n > 0) {
                int i = t / 4;
                if (i >= hv_n) { quit = 1; hv_step = 0; }
                else { if (cls != hv_c[i][0] || act != hv_c[i][1] || face != hv_c[i][2]) redraw = 1;
                    cls = hv_c[i][0] % (4 + MV_N); act = hv_c[i][1]; face = hv_c[i][2]; hv_step = hv_c[i][3];
                    mon = cls >= 4; sub = cls - 4; nact = mon ? mv_subs[sub].nact : 4; if (act >= nact) act = 0;
                    if (t % 4 == 0) fprintf(stderr, "heroview f%ld #%d cls %d act %d face %d step %d\n", cur_frame, i, cls, act, face, hv_step); }
            }
        }
        if (redraw) {
            char b[40];
            JSR(c, 0x0FD020, 0x020496); JSR(c, 0x0FD020, 0x01CE30);   /* wait a frame, clear the screen */
            c->a[7] -= 4; wr32(c->a[7], rec); JSR(c, 0x0FD020, 0x01CCFA); c->a[7] += 4;
#define HV_LINE(i, ...) do { char t_[40]; int n_; snprintf(t_, sizeof t_, __VA_ARGS__); n_ = (int)strlen(t_);                 snprintf(b, sizeof b, "%*s%s", (24 - n_) / 2, "", t_); shop_set(ln[i], 24, b); } while (0)   /* centred in 24 */
            HV_LINE(0, "< %s >", mon ? mv_subs[sub].name : cls_name[cls]);
            if (mon && mv_subs[sub].act[0].kind == 3) { HV_LINE(1, "PAGE %d OF %d", face + 1, (MV_NITEMS + 2) / 3); HV_LINE(2, " "); }
            else {
                HV_LINE(1, "%s", mon ? mv_subs[sub].act[act].name : act_name[act]);
                if ((!mon && act == 3) || (mon && mv_subs[sub].act[act].kind == 2)) HV_LINE(2, " "); else HV_LINE(2, "FACING %d", face + 1);
            }
            HV_LINE(3, "%s", mon && mv_subs[sub].act[0].kind == 3 ? "UP/DOWN PICK  L/R MORE" : "UP/DOWN PICK  L/R TURN");
            HV_LINE(4, "A/C ACTION  B BACK");
#undef HV_LINE
            for (k = 0; k < 5; k++) {
                M68K s2 = *c;
                SETW(c->d[1], k == 0 && !mon ? 1 : 2); SETW(c->d[2], 1);   /* (monsters: line 1 holds their colours) */ SETW(c->d[3], (uint16_t)(k < 3 ? 0x0B + k : 0x0C + k)); c->a[1] = ln[k];
                JSR(c, 0x0FD020, 0x01D0F2);
                s2.a[7] = c->a[7]; s2.a[6] = c->a[6]; *c = s2;
            }
            for (k = 0; k < (mon ? 3 : 4); k++) {
                M68K s2 = *c;
                if (mon) {
                    const char *nm = mv_subs[sub].act[0].kind == 3 ? (face * 3 + k < MV_NITEMS ? mv_items[face * 3 + k].name : "") : lvl_name[k];
                    char nb[12]; int n = (int)strlen(nm);
                    snprintf(nb, sizeof nb, "%*s%s", (8 - n) / 2, "", nm); shop_set(ll[k], 8, nb);
                    c->a[1] = ll[k]; SETW(c->d[2], (uint16_t)mv_x[k]);
                } else { c->a[1] = lc[k]; SETW(c->d[2], (uint16_t)col_x[k]); }
                SETW(c->d[1], 2); SETW(c->d[3], 24);
                JSR(c, 0x0FD020, 0x01D0F2);
                s2.a[7] = c->a[7]; s2.a[6] = c->a[6]; *c = s2;
            }
            redraw = 0;
        }
        {   uint32_t off, src, sat = (uint32_t)(host_vdp_reg(5) & 0x7E) << 9;
            if (!mon) {
                for (k = 0; k < 4; k++) g4_hero_class_tab[k] = (int16_t)cls;   /* each slot shows the class in its colour */
                for (k = 0; k < 4; k++) {
                    switch (act) {
                    case 0: off = 0x35508 + (uint32_t)(cls * 128 + face * 16 + (hv_step >= 0 ? hv_step : (t >> 3) & 3) * 4); break;
                    case 1: off = 0x35308 + (uint32_t)(cls * 128 + face * 16 + (hv_step >= 0 ? hv_step : (t >> 3) & 3) * 4); break;
                    case 2: off = 0x34F08 + (uint32_t)(cls * 256 + face * 32 + (hv_step >= 0 ? hv_step : (t >> 2) & 7) * 4); break;
                    default: off = 0x34E08 + (uint32_t)(cls * 64 + (hv_step >= 0 ? hv_step : (t >> 2) & 15) * 4); break;
                    }
                    src = rd32(off) + rd32(0x0042F6);
                    memcpy(vram + 9 * 32 * k, g4_mem + (src & 0xFFFFFF), 288);
                    host_hero_src(9 * k, src & 0xFFFFFF, 0);          /* (the pack's per-frame hero pictures) */
                    {   uint8_t *e = vram + sat + 8u * (uint32_t)k;
                        int x = 8 * col_x[k] + 4 * (int)strlen(col_name[k]) - 12 + 128, y = 24 * 8 - 28 + 128, a = 9 * k;
                        e[0] = (uint8_t)(y >> 8); e[1] = (uint8_t)y; e[2] = 0x0A; e[3] = (uint8_t)(k < 3 ? k + 1 : 0);
                        e[4] = (uint8_t)(0x80 | a >> 8); e[5] = (uint8_t)a; e[6] = (uint8_t)(x >> 8); e[7] = (uint8_t)x;
                    }
                }
            } else {
                int step = hv_step >= 0 ? hv_step : (t >> 3) & 3;
                for (k = 0; k < 4; k++) g4_hero_class_tab[k] = keep_tab[k];
                for (k = 0; k < 4; k++) host_hero_src(9 * k, 0, 0);
                mv_palette();
                for (k = 0; k < 4; k++) {
                    uint8_t *e = vram + sat + 8u * (uint32_t)k;
                    uint16_t look = 0, size = 0;
                    if (k < 3) mv_frame(vram, sub, act, face, step, k, &look, &size);
                    if (k == 3 || !size) { memset(e, 0, 8); if (k < 3) e[3] = (uint8_t)(k + 1); continue; }
                    {   int w = ((size >> 10) & 3) + 1, h = ((size >> 8) & 3) + 1;
                        int x = 8 * mv_x[k] + 32 - 4 * w + 128, y = 24 * 8 - 4 - 8 * h + 128;
                        e[0] = (uint8_t)(y >> 8); e[1] = (uint8_t)y; e[2] = (uint8_t)(size >> 8); e[3] = (uint8_t)(k < 2 ? k + 1 : 0);
                        e[4] = (uint8_t)(0x80 | look >> 8); e[5] = (uint8_t)look; e[6] = (uint8_t)(x >> 8); e[7] = (uint8_t)x;
                    }
                }
            }
        }
        JSR(c, 0x0FD020, 0x024792); d0 = (int)(c->d[0] & 0xFF);
        if (getenv("G4HEROVIEW")) d0 = 0xFF;                     /* (scripted: the list drives it) */
        if (!(d0 & 0x01) || !(d0 & 0x02)) {
            int was_mon = mon;
            cls = (cls + (!(d0 & 0x01) ? 4 + MV_N - 1 : 1)) % (4 + MV_N);
            if ((cls >= 4) != was_mon) { act = 0; face = 0; }
            if (cls >= 4 && act >= mv_subs[cls - 4].nact) act = 0;
            if (cls >= 4 && mv_subs[cls - 4].act[0].kind == 3) face = 0;
            if (cls < 4 && was_mon) for (k = 0; k < 64; k++) host_cram_set(k, keep_cram[k]);
            redraw = 1; shop_sound(c, 0x3A);
        }
        else if (!(d0 & 0x04) || !(d0 & 0x08)) {
            int n = mon && mv_subs[sub].act[0].kind == 3 ? (MV_NITEMS + 2) / 3 : 8;
            face = (face + (!(d0 & 0x04) ? n - 1 : 1)) % n; redraw = 1;
        }
        else if (!(d0 & 0x80) || !(d0 & 0x20)) quit = 1;            /* Start or B: back */
        else if (~d0 & 0x50) { act = (act + 1) % nact; t = 0; redraw = 1; shop_sound(c, 0x3A); }
        if (!quit) { JSR(c, 0x0FD020, 0x020496); t++; }
        if (getenv("G4VIEWLOG") && t % 60 == 1) fprintf(stderr, "viewer: class %d action %d facing %d\n", cls, act, face);
    }
    {   uint32_t sat = (uint32_t)(host_vdp_reg(5) & 0x7E) << 9;   /* the sprites off again */
        memset(vram + sat, 0, 32);
        memcpy(keep_vram + sat, vram + sat, 32);
    }
    memcpy(vram, keep_vram, sizeof keep_vram);
    for (k = 0; k < 64; k++) host_cram_set(k, keep_cram[k]);
    for (k = 0; k < 4; k++) host_hero_src(9 * k, 0, 0);
    for (k = 0; k < 4; k++) g4_hero_class_tab[k] = keep_tab[k];
    shop_sound(c, 0x3B);
}
/* SCREEN TEST (user 2026-12-02: OPTIONS > Screen Test = Gauntlet II's service-mode screen tests, without their
   "Press WARRIOR <MAGIC> button for next test" line): ALPHA TEST (the text font: ASCII and kana, in both text
   colours, on Gauntlet II's teal), COLOR TEST (16-step grey, red, green and blue ramps -- shown in 24-bit colour
   through mods_test_colours, beyond the Mega Drive's 8 steps), CONVERGENCE TEST (a one-pixel grid with a dot in
   each cell; Left/Right: white, red, green, blue). A or C: the next test; B or Start: back. Drawn in the game's
   own terms (plane B cells from tiles 1-20, the game's text drawer on plane A), so a graphics pack's font shows
   in the Alpha Test; VRAM is restored afterwards. */
/* STATISTICS (user 2026-12-04: Gauntlet II's service-mode Statistics page, with its per-player histograms; the coin
   multiplier and speech switch were left out -- Voice volume 0 already silences speech). Counted on this computer
   (statistics.cfg next to the game; online every copy counts for itself; display only, the game never reads it):
   coins each player put in (their coin counter $D0 going up), minutes with 0-4 heroes in play (0 = menus and attract),
   games (someone joining when nobody had: $68), and each player's coins by level, in bands of 10 levels. */
static struct { long coins[4], frames[5], games, hist[4][10]; } stv;
static int stv_loaded, stv_dirty; static uint16_t stv_prev[4]; static int stv_joined;
static void stats_path(char *o, size_t n) { snprintf(o, n, "%sstatistics.cfg", mods_base); }
static void stats_load(void)
{
    char path[1100], line[256]; FILE *f; int p, k;
    stv_loaded = 1;
    stats_path(path, sizeof path);
    if (!(f = fopen(path, "r"))) return;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "coins=%ld,%ld,%ld,%ld", &stv.coins[0], &stv.coins[1], &stv.coins[2], &stv.coins[3]) == 4) continue;
        if (sscanf(line, "frames=%ld,%ld,%ld,%ld,%ld", &stv.frames[0], &stv.frames[1], &stv.frames[2], &stv.frames[3], &stv.frames[4]) == 5) continue;
        if (sscanf(line, "games=%ld", &stv.games) == 1) continue;
        if (sscanf(line, "hist%d=", &p) == 1 && p >= 0 && p < 4) {
            const char *q = strchr(line, '=') + 1;
            for (k = 0; k < 10 && *q; k++) { stv.hist[p][k] = atol(q); while (*q && *q != ',') q++; if (*q) q++; }
        }
    }
    fclose(f);
}
static void stats_save(void)
{
    char path[1100]; FILE *f; int p, k;
    if (getenv("G4NOSTATS")) return;                     /* (scripted tests: G4NOSTATS=1 keeps the file as it is) */
    stats_path(path, sizeof path);
    if (!(f = fopen(path, "w"))) return;
    fprintf(f, "coins=%ld,%ld,%ld,%ld\nframes=%ld,%ld,%ld,%ld,%ld\ngames=%ld\n", stv.coins[0], stv.coins[1], stv.coins[2], stv.coins[3],
            stv.frames[0], stv.frames[1], stv.frames[2], stv.frames[3], stv.frames[4], stv.games);
    for (p = 0; p < 4; p++) { fprintf(f, "hist%d=", p); for (k = 0; k < 10; k++) fprintf(f, "%ld%s", stv.hist[p][k], k < 9 ? "," : "\n"); }
    fclose(f);
    stv_dirty = 0;
}
static int stats_play_frames_reached(void)               /* ARCADE GOALS: 10 hours of play (1-4 heroes in play, any mode) */
{
    if (getenv("G4PLAYHOURS")) return atoi(getenv("G4PLAYHOURS")) >= 10;   /* (test aid: pretend this many hours) */
    if (!stv_loaded) stats_load();
    return stv.frames[1] + stv.frames[2] + stv.frames[3] + stv.frames[4] >= SHOP_GOAL_FRAMES;
}
static void stats_tick(int playing)                      /* every frame (mods_after_vblank) */
{
    static long n; int p, joined = 0, heroes = 0;
    if (!stv_loaded) stats_load();
    for (p = 0; p < 4; p++) {
        uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p; uint16_t cn = rd16(pl + 0xD0);
        if (rd8(pl + 0x68)) joined = 1;
        if (cn > stv_prev[p] && cn - stv_prev[p] < 100 && rd16(0xFFE838) == 0) {   /* coins: Arcade's counter */
            int lv = rd16(0xFFE760), band = lv < 1 ? 0 : (lv - 1) / 10;
            stv.coins[p] += cn - stv_prev[p]; stv.hist[p][band > 9 ? 9 : band] += cn - stv_prev[p]; stv_dirty = 1;
        }
        stv_prev[p] = cn;
    }
    if (joined && !stv_joined) { stv.games++; stv_dirty = 1; }
    stv_joined = joined;
    if (playing) { heroes = (int16_t)rd16(0xFF0B60) + 1; if (heroes < 0) heroes = 0; if (heroes > 4) heroes = 4; }
    stv.frames[heroes]++;
    if (playing) stv_dirty = 1;
    if (playing && n % 600 == 0 && !getenv("G4NOSTATS") && stats_play_frames_reached()) {   /* ARCADE GOALS: 10 hours -- remembered
                                                           in every profile, so clearing the Statistics does not hide ZOOM again */
        int k, need = 0;
        for (k = 0; k < 4; k++) if (!shop_p[k].playtime) need = 1;
        if (need) { shop_load(); for (k = 0; k < 4; k++) shop_p[k].playtime = 1; shop_save(); }
    }
    if (++n % 1800 == 0 && (stv_dirty || n % 18000 == 0)) stats_save();   /* (every 30 s when changed; menu time every 5 min) */
}
static uint32_t stv_line[28];                            /* the screen's lines (strings rewritten in place) */
static void stv_put(M68K *c, int pal, int col, int row, const char *t)
{
    int i, n = (int)strlen(t);
    if (!stv_line[0]) for (i = 0; i < 28; i++) stv_line[i] = put_string("                                        ");
    if (n > 40 - col) n = 40 - col;
    for (i = 0; i < n; i++) wr8(stv_line[row] + (uint32_t)i, (uint8_t)t[i]);
    wr8(stv_line[row] + (uint32_t)n, 0);
    {   M68K s2 = *c;
        SETW(c->d[1], (uint16_t)pal); SETW(c->d[2], (uint16_t)col); SETW(c->d[3], (uint16_t)row); c->a[1] = stv_line[row];
        JSR(c, 0x0FD020, 0x01D0F2);
        s2.a[7] = c->a[7]; s2.a[6] = c->a[6]; *c = s2; }
}
static void stats_draw(M68K *c, int cols, int page, int ask)
{
    char b[64]; int p, k, l = cols >= 40 ? 6 : 2;
    long coins = stv.coins[0] + stv.coins[1] + stv.coins[2] + stv.coins[3], play = stv.frames[1] + stv.frames[2] + stv.frames[3] + stv.frames[4];
    if (page == 0) {
        stv_put(c, 1, cols / 2 - 5, 1, "Statistics");
        for (p = 0; p < 4; p++) { snprintf(b, sizeof b, "Plyr %d Coins  : %ld", p + 1, stv.coins[p]); stv_put(c, 1, l, 4 + p, b); }
        for (k = 0; k < 5; k++) { snprintf(b, sizeof b, "%d Plyr Mins   : %ld", k, stv.frames[k] / 3600); stv_put(c, 1, l, 8 + k, b); }
        snprintf(b, sizeof b, "Total Games   : %ld", stv.games); stv_put(c, 1, l, 13, b);
        snprintf(b, sizeof b, "Total Coins   : %ld", coins); stv_put(c, 1, l, 15, b);
        if (coins) snprintf(b, sizeof b, "Avg Time/Coin : %ld:%02ld", play / coins / 3600, play / coins / 60 % 60);
        else snprintf(b, sizeof b, "Avg Time/Coin : -");
        stv_put(c, 1, l, 16, b);
        if (ask) { stv_put(c, 3, l - 2, 21, "Clear all statistics?"); stv_put(c, 3, l - 2, 23, "A or C: yes   B: no"); }
        else { stv_put(c, 2, l - 2, 21, "A or C: histograms"); stv_put(c, 2, l - 2, 23, "Up: clear statistics"); stv_put(c, 2, l - 2, 25, "B or Start: back"); }
        return;
    }
    p = page - 1;
    {   long mx = 1; int w = cols - l - 14;
        snprintf(b, sizeof b, "Histogram for Player %d", p + 1); stv_put(c, 1, cols / 2 - 11, 1, b);
        stv_put(c, 1, l, 4, "Levels    Coins");
        for (k = 0; k < 10; k++) if (stv.hist[p][k] > mx) mx = stv.hist[p][k];
        for (k = 0; k < 10; k++) {
            int n2 = (int)(stv.hist[p][k] * w / mx), i, at;
            if (k < 9) at = snprintf(b, sizeof b, "%3d-%-3d %6ld ", 10 * k + 1, 10 * k + 10, stv.hist[p][k]);
            else at = snprintf(b, sizeof b, "91+     %6ld ", stv.hist[p][k]);
            for (i = 0; i < n2 && at < 60; i++) b[at++] = '#';
            b[at] = 0;
            stv_put(c, 2, l, 6 + 2 * k, b);
        }
        stv_put(c, 2, l - 2, 26, page < 4 ? "A or C: next player   B: back" : "A or C: totals   B: back");
    }
}
static int stats_input(int d0, int *page, int *ask)      /* -> -1 leave, 1 redraw, 0 nothing */
{
    int ac = (~d0 & 0x50) != 0, back = !(d0 & 0x80) || !(d0 & 0x20);
    if (*ask) {
        if (ac) { memset(&stv, 0, sizeof stv); stats_save(); }
        if (ac || back || (~d0 & 0x0F)) { *ask = 0; return 1; }
        return 0;
    }
    if (back) return -1;
    if (ac) { *page = (*page + 1) % 5; return 1; }
    if (*page == 0 && !(d0 & 0x01)) { *ask = 1; return 1; }
    if (!(d0 & 0x04)) { *page = (*page + 4) % 5; return 1; }
    if (!(d0 & 0x08)) { *page = (*page + 1) % 5; return 1; }
    return 0;
}
/* REMEMBERED OPTIONS AND HIGH SCORES (user 2026-12-04: "Definitely remember the in-game options and High Scores"; reset
   items in OPTIONS -- the shop's progress is never touched). options.cfg next to the game: the Options' values (Arcade:
   credits $FFE788/$FFE774, difficulty $FFE786/$FFE77C, health per coin $FFE784/$FFE776/$FFE778, Reduce Text
   $FFE78A/$FFE78F, Game Type $FFE78B/$FFE790; shared: Language $FFE791, BGM $FFE829/$FFE82A/$FFF011; Start Level,
   Ultimate Challenge) and the four high-score tables ($FFE9BC, 4 x 10 x {3 initials, 0, score.l}). Read after the
   power-on defaults (0x6CA, then hiscore_init 0xEA2 -- wrapped), written when they change. Online: the factory
   settings on every copy (they must agree) and nothing written. */
static int reset_arm[2]; static long reset_at[2];
static uint32_t str_reset_ask, str_reset_again, str_reset_done;
static uint8_t opt_saved[400], opt_factory[400]; static int opt_known;   /* (+ the power-on values, for Restore) */     /* the values as last read or written */
static int troom_next = 0x68, troom_step;              /* Gauntlet II's treasure-room rotation ($904018/$904016): the
                                                           arcade keeps it in its saved settings (0x43030 reads it at
                                                           power-on, 0x43230 writes it back), so it goes on from game to
                                                           game -- here in options.cfg (last 2 bytes; online: 105, step 0) */
static void opt_path(char *o, size_t n) { snprintf(o, n, "%soptions.cfg", mods_base); }
static const uint32_t opt_w16[] = {0xFFE788, 0xFFE774, 0xFFE786, 0xFFE77C, 0xFFE784, 0xFFE776};
static const uint32_t opt_b8[] = {0xFFE78A, 0xFFE78F, 0xFFE78B, 0xFFE790, 0xFFE791, 0xFFE829};
static int opt_snap(uint8_t *b)                          /* -> length */
{
    int n = 0, k;
    for (k = 0; k < 6; k++) { b[n++] = (uint8_t)(rd16(opt_w16[k]) >> 8); b[n++] = (uint8_t)rd16(opt_w16[k]); }
    for (k = 0; k < 4; k++) b[n++] = rd8(0xFFE778 + (uint32_t)k);
    for (k = 0; k < 6; k++) b[n++] = rd8(opt_b8[k]);
    b[n++] = (uint8_t)start_level8; b[n++] = (uint8_t)ult_on[0]; b[n++] = (uint8_t)ult_on[1];
    for (k = 0; k < 320; k++) b[n++] = rd8(0xFFE9BC + (uint32_t)k);
    b[n++] = (uint8_t)troom_next; b[n++] = (uint8_t)troom_step;
    b[n++] = (uint8_t)g3_alt_music;                      /* (added 2026-12-09: last, so older files still read) */
    b[n++] = (uint8_t)(cpu_level | (cpu_count - 1) << 4); /* (added 2026-12-14: the Battle CPU's difficulty; 2026-12-16 + the
                                                           CPU count - 1 in bits 4-5) */
    b[n++] = (uint8_t)horde_best;                        /* (added 2026-12-14: HORDE MODE's best wave) */
    return n;
}
static void opt_apply(const uint8_t *b, int with_scores)
{
    int n = 0, k;
    for (k = 0; k < 6; k++, n += 2) wr16(opt_w16[k], (uint16_t)(b[n] << 8 | b[n + 1]));
    for (k = 0; k < 4; k++) wr8(0xFFE778 + (uint32_t)k, b[n++]);
    for (k = 0; k < 6; k++) wr8(opt_b8[k], b[n++]);
    wr8(0xFFE82A, rd8(0xFFE829)); wr8(0xFFF011, (uint8_t)~rd8(0xFFE829));   /* (BGM, as its toggle 0x241F6 leaves them) */
    start_level8 = b[n++] != 0; ult_on[0] = b[n++] != 0; ult_on[1] = b[n++] != 0;
    if (with_scores) for (k = 0; k < 320; k++) wr8(0xFFE9BC + (uint32_t)k, b[n + k]);
    n += 320;
    if (with_scores == 1 && b[n] >= 0x68 && b[n] <= 0x72) { troom_next = b[n]; troom_step = b[n + 1] & 3; }
    g3_alt_music = b[n + 2] != 0;
    cpu_level = (b[n + 3] & 15) <= 2 ? b[n + 3] & 15 : 1;
    cpu_count = (b[n + 3] >> 4 & 3) + 1; if (cpu_count > 3) cpu_count = 3;
    horde_best = b[n + 4];   /* (2: a file from
                                                           before the rotation was saved) */
}
static void opt_write(void)
{
    char path[1100]; FILE *f; int n = opt_snap(opt_saved), k;
    opt_known = 1;
    if (getenv("G4NOSTATS") || mods_online) return;      /* (tests; online: nothing written) */
    opt_path(path, sizeof path);
    if (!(f = fopen(path, "w"))) return;
    fprintf(f, "# Ghost: the in-game options and high scores (delete this file for the factory settings)\nv1 ");
    for (k = 0; k < n; k++) fprintf(f, "%02X", opt_saved[k]);
    fprintf(f, "\n"); fclose(f);
}
static void (*orig_hiscore_init)(M68K *);
static void hiscore_init(M68K *c)                        /* 0xEA2 (power-on, after the options' defaults 0x6CA) */
{
    char path[1100], line[1200]; FILE *f; uint8_t b[400]; int n, k, len;
    orig_hiscore_init(c);
    len = opt_snap(b); memcpy(opt_saved, b, sizeof b); memcpy(opt_factory, b, sizeof b); opt_known = 1;
    if (!mods_enabled || mods_online || net_active || getenv("G4NOSTATS")) return;   /* (net_active: set before the first frame) */
    opt_path(path, sizeof path);
    if (!(f = fopen(path, "r"))) return;
    while (fgets(line, sizeof line, f))
        if (!strncmp(line, "v1 ", 3)) {                    /* (older files are shorter: no treasure-room rotation (the
                                                           last 3 bytes), no GIII Music (the last); those keep the
                                                           power-on values already in b) */
            for (k = 0, n = 0; k < len && 3 + 2 * k + 1 < (int)strlen(line); k++) { unsigned v; if (sscanf(line + 3 + 2 * k, "%2X", &v) != 1) break; b[n++] = (uint8_t)v; }
            if (n >= len - 5) { opt_apply(b, n >= len - 3 ? 1 : 2); opt_snap(opt_saved); }   /* (older files: no CPU level -- the
                                                           power-on value stays in b) */
        }
    fclose(f);
}
static void opt_tick(void)                               /* every frame: written when something changed */
{
    uint8_t b[400];
    if (!opt_known || mods_online || net_active || (cur_frame & 31)) return;
    opt_snap(b);
    if (memcmp(b, opt_saved, sizeof b)) opt_write();
}
static void reset_change(M68K *c, int which)             /* A or C twice (within 3 s): done */
{
    if (W(c->d[4])) { reset_arm[which] = 0; return; }    /* (left / right: nothing; disarms) */
    if (!reset_arm[which] || cur_frame - reset_at[which] > 180) { reset_arm[which] = 1; reset_at[which] = cur_frame; shop_sound(c, 0x3A); return; }
    reset_arm[which] = 2; reset_at[which] = cur_frame;
    if (which == 0) { M68K s2 = *c; orig_hiscore_init(c); s2.a[7] = c->a[7]; s2.a[6] = c->a[6]; *c = s2; }   /* the factory
                                                           tables (the game's own, not our wrapper: it reads the file) */
    else {
        int lang = rd8(0xFFE791);
        opt_apply(opt_factory, 0);                       /* the power-on values (0x6CA), Language too */
        if (lang != rd8(0xFFE791)) {                     /* the screen's title in the new language, as 0x241C8 */
            M68K s2 = *c;
            c->a[7] -= 4; wr32(c->a[7], rd8(0xFFE791) ? 0x039852u : 0x03963Eu); JSR(c, FN_RESET_CHANGE2 + 4, 0x01CCFA); c->a[7] += 4;
            s2.a[7] = c->a[7]; s2.a[6] = c->a[6]; *c = s2;
        }
    }
    opt_write();
    shop_sound(c, 0x3B);
}
static void reset_hs_change(M68K *c) { reset_change(c, 0); }
static void reset_opt_change(M68K *c) { reset_change(c, 1); }
static void reset_draw(M68K *c, int which)               /* under the label: what A or C does now */
{
    uint32_t d2 = c->d[2], d3 = c->d[3], a1 = c->a[1];
    if (!str_reset_ask) { str_reset_ask = put_string("PRESS AorC TWICE  "); str_reset_again = put_string("PRESS AorC AGAIN  "); str_reset_done = put_string("DONE              "); }
    if (reset_arm[which] && cur_frame - reset_at[which] > 180) reset_arm[which] = 0;
    SETW(c->d[2], W(c->d[2]) + 4); SETW(c->d[3], W(c->d[3]) + 1);
    c->a[1] = reset_arm[which] == 1 ? str_reset_again : reset_arm[which] == 2 ? str_reset_done : str_reset_ask;
    JSR(c, (which ? FN_RESET_DRAW2 : FN_RESET_DRAW) + 2, 0x01D0F2);
    c->d[2] = d2; c->d[3] = d3; c->a[1] = a1;
}
static void reset_hs_draw(M68K *c) { reset_draw(c, 0); }
static void reset_opt_draw(M68K *c) { reset_draw(c, 1); }
/* SAVES (user 2026-12-04: "add a load screen to show the active saves, and give the option to delete saves"; at least
   ten slots for Quest and ten for Record; each computer keeps only its own players' saves, and online each player may
   load theirs into the session). saves.cfg next to the game, one line a save:
       <kind> <class> <yyyy-mm-dd hh:mm> <name hex> <password>
   kind: Q4 / Q3 (Quest: GAUNTLET IV / GAUNTLET III), R1 / R2 / RD / RX (Record: Gauntlet, Gauntlet II, Deeper Dungeons,
   FULL RANDOMIZER). Written each time the game makes a password (Quest 0x12986: name +$16F, password +$17F, 30 letters;
   Record 0x183E6: name +$1C3, password +$1D3, 32 -- as the old SRAM patch, sram_patch.py) for a player of THIS computer
   who has joined ($D0) and has a name. One save per kind + name + hero, the newest first; SAVE_MAX a kind (when full
   the oldest goes). Loading: the save list (save_list), below. */
#define SAVE_MAX 10
typedef struct { char kind[3]; int cls; char when[17]; char name[11]; char pw[33]; uint16_t pal[16]; int has_pal; uint8_t tow[52]; int has_tow; } SaveEnt;   /* (+ the heroes'
                                                           colours, CRAM line 0 when it was saved -- in play: the picture) */
static SaveEnt save_ent[64]; static int n_save = -1;
static void save_path(char *o, size_t n) { snprintf(o, n, "%ssaves.cfg", mods_base); }
static void saves_load(void)
{
    char path[1100], line[256]; FILE *f;
    n_save = 0;
    save_path(path, sizeof path);
    if (!(f = fopen(path, "r"))) return;
    while (fgets(line, sizeof line, f) && n_save < 64) {
        SaveEnt e; char nh[32], d1[16], d2[16]; int k;
        memset(&e, 0, sizeof e);
        char ph[80] = "";
        if (line[0] == '#' || sscanf(line, "%2s %d %10s %5s %22s %32s %70s", e.kind, &e.cls, d1, d2, nh, e.pw, ph) < 6) continue;
        if (strlen(ph) == 64) { for (k = 0; k < 16; k++) { unsigned v; sscanf(ph + 4 * k, "%4X", &v); e.pal[k] = (uint16_t)v; } e.has_pal = 1; }
        {   const char *t = strstr(line, " T:");        /* (the GIV towers' memory, see tow_*) */
            if (t && strspn(t + 3, "0123456789ABCDEFabcdef") >= 104) {
                for (k = 0; k < 52; k++) { unsigned v; sscanf(t + 3 + 2 * k, "%2X", &v); e.tow[k] = (uint8_t)v; }
                e.has_tow = 1; } }
        snprintf(e.when, sizeof e.when, "%s %s", d1, d2);
        for (k = 0; k < 10 && nh[2 * k] && nh[2 * k + 1]; k++) { unsigned v; sscanf(nh + 2 * k, "%2X", &v); e.name[k] = (char)v; }
        save_ent[n_save++] = e;
    }
    fclose(f);
}
static void saves_write(void)
{
    char path[1100]; FILE *f; int i, k;
    if (getenv("G4NOSTATS")) return;
    save_path(path, sizeof path);
    if (!(f = fopen(path, "w"))) { fprintf(stderr, "saves: cannot write %s\n", path); return; }
    fprintf(f, "# Ghost saves: kind hero date time name(hex) password -- newest first\n");
    for (i = 0; i < n_save; i++) {
        fprintf(f, "%s %d %s ", save_ent[i].kind, save_ent[i].cls, save_ent[i].when);
        for (k = 0; save_ent[i].name[k]; k++) fprintf(f, "%02X", (uint8_t)save_ent[i].name[k]);
        fprintf(f, " %s", save_ent[i].pw);
        if (save_ent[i].has_pal) { fprintf(f, " "); for (k = 0; k < 16; k++) fprintf(f, "%04X", save_ent[i].pal[k]); }
        if (save_ent[i].has_tow) { fprintf(f, " T:"); for (k = 0; k < 52; k++) fprintf(f, "%02X", save_ent[i].tow[k]); }
        fprintf(f, "\n");
    }
    fclose(f);
}
static const char *save_kind_now(int record)             /* the kind for the game being played */
{
    if (!record) return quest_nes ? "Q3" : "Q4";
    return level_mix ? "RX" : level_set_g3 ? "RD" : level_set_g2 ? "R2" : "R1";
}
static int save_local(int p)                             /* the player is at this computer */
{
    return !mods_online || (net_seat[net_player] & 3) == p;
}
/* GIV TOWER MEMORY IN SAVES (user 2026-12-10: "the GIV towers still have password entry screens, and do not remember my
   progress"). Gauntlet 4 keeps per tower what is cleared on each floor ($FFE879 + area * 10, 10 floors; areas 0-4) and
   "entered" bits $FFE86E / $FFE868; the Quest password holds none of it -- the game gives a TOWER password for that and
   asks for it on a tower's first entry (0x11E96). Now each GIV save also keeps those 52 bytes (" T:" + hex in saves.cfg);
   a load makes them pending (tow_pend), and a tower's first entry takes its part from there instead of asking; saving
   merges RAM (towers entered since) with the pending part (towers not entered yet). */
static uint8_t tow_pend[52]; static int tow_have;
static void tow_snapshot(uint8_t t[52])
{
    int a, k; uint8_t in = rd8(0xFFE86E);
    for (k = 0; k < 50; k++) t[k] = rd8(0xFFE879 + (uint32_t)k);
    t[50] = in; t[51] = rd8(0xFFE868);
    if (tow_have) for (a = 0; a < 5; a++) if (!(in >> a & 1) && (tow_pend[50] >> a & 1)) {   /* (not entered yet: the load's) */
        for (k = 0; k < 10; k++) t[a * 10 + k] = tow_pend[a * 10 + k];
        t[50] |= (uint8_t)(1 << a); t[51] |= (uint8_t)(tow_pend[51] & 1 << a);
    }
}
static void save_store(uint32_t pl, int record)         /* after a password was made for this record */
{
    extern int16_t g4_hero_class_tab[4];
    int p, i, k, same = -1, n_kind = 0, oldest = -1, len = record ? 32 : 30;
    SaveEnt e; time_t now = time(NULL); struct tm *tm = localtime(&now);
    uint32_t nm = pl + (record ? 0x1C3 : 0x16F), pw = pl + (record ? 0x1D3 : 0x17F);
    if (pl < 0xFF0040 || pl >= 0xFF0040 + 4 * 0x2C4 || (pl - 0xFF0040) % 0x2C4) return;
    p = (int)((pl - 0xFF0040) / 0x2C4);
    if (!rd16(pl + 0xD0) || !rd8(nm) || !save_local(p)) return;
    memset(&e, 0, sizeof e);
    snprintf(e.kind, sizeof e.kind, "%s", save_kind_now(record));
    e.cls = g4_hero_class_tab[p] >= 0 ? g4_hero_class_tab[p] & 3 : rd16(pl + 0xB4) & 3;
    for (k = 0; k < 10 && rd8(nm + (uint32_t)k); k++) e.name[k] = (char)rd8(nm + (uint32_t)k);
    for (k = 0; k < len; k++) { char ch = (char)rd8(pw + (uint32_t)k); if (!ch) break; e.pw[k] = ch == ' ' ? '_' : ch; }
    if (k < len) return;                                 /* (not a whole password) */
    if (tm) strftime(e.when, sizeof e.when, "%Y-%m-%d %H:%M", tm);
    for (k = 0; k < 16; k++) e.pal[k] = host_cram(k);
    e.has_pal = 1;
    if (!record && !quest_nes) { tow_snapshot(e.tow); e.has_tow = 1; }
    if (n_save < 0) saves_load();
    for (i = 0; i < n_save; i++) if (!strcmp(save_ent[i].kind, e.kind)) {
        n_kind++;
        if (save_ent[i].cls == e.cls && !strcmp(save_ent[i].name, e.name)) same = i;
        oldest = i;
    }
    if (same >= 0 && !strcmp(save_ent[same].pw, e.pw) && (!e.has_tow || (save_ent[same].has_tow && !memcmp(save_ent[same].tow, e.tow, 52))))
        return;                                          /* (the same password again: nothing new) */
    if (same < 0 && n_kind >= SAVE_MAX) same = oldest;   /* full: the oldest of this kind goes */
    if (same < 0 && n_save >= 64) return;
    if (same >= 0) { for (i = same; i > 0; i--) save_ent[i] = save_ent[i - 1]; }
    else { for (i = n_save; i > 0; i--) save_ent[i] = save_ent[i - 1]; n_save++; }
    save_ent[0] = e;
    saves_write();
    if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld save: player %d %s hero %d \"%s\" %s\n", cur_frame, p, e.kind, e.cls, e.name, e.pw);
}
static void (*orig_pw_make_q)(M68K *), (*orig_pw_make_r)(M68K *);
static void pw_make_q(M68K *c) { uint32_t pl = c->a[0]; orig_pw_make_q(c); if (mods_enabled) save_store(pl, 0); }   /* 0x12986 */
static void pw_make_r(M68K *c) { uint32_t pl = c->a[0]; orig_pw_make_r(c); if (mods_enabled) save_store(pl, 1); }   /* 0x183E6 */
/* LOAD SAVEGAME (user 2026-12-04: the Quest / Record menus "LOAD SAVEGAME / ENTER PASSWORD / NEW GAME", the saves shown
   with a small picture of the hero and the name; delete too; online each player loads their own). Chosen on the menu
   (menu_wrap: both lines run the game's Continue), each player who joins gets their box as a save list instead of the
   name (pad_read, 0x133DA: while the list is open the game sees no buttons for that player -- the same on every copy,
   since the buttons are). Up/down: the saves of this kind (this computer's: the others show "choosing"); A, C or Start:
   load -- the save's letters go to every copy through the data byte (mods_data_out / _in, one a frame: 1, length,
   "hero|name|password"); when they are all in, every copy writes the name and password and presses the password's
   Start (the game's own decoder checks it; a damaged save is refused like a mistyped password). Left twice: delete
   (this computer only). B: back to typing a name. The list is drawn by g4host.cpp (mods_save_view). */
typedef struct { uint32_t name, nlen, pw, pcur, sync, ndraw, pdraw, start; int plen; } NameSys;
static const NameSys name_sys[2] = {
    {0x16F, 0x158, 0x17F, 0x15E, 0x0123E6, 0x0125D6, 0x012612, 0x012394, 30},    /* Quest */
    {0x1C3, 0x1B4, 0x1D3, 0x1BA, 0x0180E4, 0x01811E, 0x018158, 0x01808C, 32} };  /* Record */
static int quest_return, modesel_direct, sv_autojoin;               /* user 2026-12-10: after the Magical Room's exit, straight back
                                                           to the QUEST menu (MODE SELECT and SELECT GAME passed for the
                                                           player); after CAMP > Exit, straight to MODE SELECT */
static int sv_mode, sv_last[2];                          /* Load Savegame chosen (menu: synced); the menu line */
static uint8_t sv_open[4], sv_wait[4], sv_done[4];       /* game side (from the synced buttons / data) */
static int sv_cur[4], sv_del[4];                         /* this computer's view */
static uint8_t sv_q[4][200]; static int sv_qn[4], sv_qi[4];   /* this computer's data still to send */
static uint8_t sv_rx[4][200]; static int sv_rxn[4], sv_rxlen[4], sv_ready[4];
static int sv_list(int record, int *idx)                 /* this computer's saves of the kind being played */
{
    int i, n = 0; const char *k = save_kind_now(record);
    if (n_save < 0) saves_load();
    for (i = 0; i < n_save && n < 64; i++) if (!strcmp(save_ent[i].kind, k)) idx[n++] = i;
    return n;
}
uint8_t mods_data_out(int p)
{
    if (p < 0 || p > 3 || sv_qi[p] >= sv_qn[p]) return 0;
    return sv_q[p][sv_qi[p]++];
}
void mods_data_in(const uint8_t d[4])
{
    int p;
    for (p = 0; p < 4; p++) {
        uint8_t b = d[p];
        if (sv_rxlen[p] == 0) { if (b == 1) sv_rxlen[p] = -1; }
        else if (sv_rxlen[p] == -1) { sv_rxlen[p] = b ? b : 0; sv_rxn[p] = 0; }
        else {
            sv_rx[p][sv_rxn[p]++] = b;
            if (sv_rxn[p] >= sv_rxlen[p] || sv_rxn[p] >= 199) { sv_rx[p][sv_rxn[p]] = 0; sv_ready[p] = 1; sv_rxlen[p] = 0; }
        }
    }
}
static void sv_apply(M68K *c, uint32_t pl, int record)   /* the received save into this record (every copy) */
{
    const NameSys *ns = &name_sys[record]; char *t = (char *)sv_rx[(pl - 0xFF0040) / 0x2C4], *a, *b; int k, n;
    M68K s2 = *c;
    a = strchr(t, '|'); if (!a) return;
    b = strchr(a + 1, '|'); if (!b) return;
    *b = 0; n = (int)strlen(a + 1); if (n < 1 || n > 10) return;
    {   char *tw = strchr(b + 1, '|');                  /* the GIV towers' memory (tow_*): the first load of the game wins */
        if (tw) { *tw = 0;
            if (!record && !tow_have && strlen(tw + 1) >= 104) { for (k = 0; k < 52; k++) { unsigned v; sscanf(tw + 1 + 2 * k, "%2X", &v); tow_pend[k] = (uint8_t)v; } tow_have = 1; } } }
    if ((int)strlen(b + 1) != ns->plen) return;
    for (k = 0; k < 16; k++) wr8(pl + ns->name + (uint32_t)k, k < n ? (uint8_t)a[1 + k] : 0);
    wr16(pl + ns->nlen, (uint16_t)n);
    for (k = 0; k < ns->plen; k++) wr8(pl + ns->pw + (uint32_t)k, (uint8_t)(b[1 + k] == '_' ? ' ' : b[1 + k]));
    wr8(pl + ns->pw + (uint32_t)ns->plen, 0);
    wr16(pl + ns->pcur, (uint16_t)(ns->plen - 1));
    wr8(pl + 0x65, 0xFF); wr8(pl + 0x1A0, 0); wr8(pl + 0x19F, 0xFF); wr8(pl + 0x60, 0);   /* the password part, as YES */
    if (record) wr8(0xFFE970, 0);
    c->a[0] = pl; JSR(c, 0x0FD020, ns->sync);
    c->a[0] = pl; JSR(c, 0x0FD020, ns->ndraw);
    c->a[0] = pl; JSR(c, 0x0FD020, ns->pdraw);
    c->a[0] = pl; JSR(c, 0x0FD020, ns->start);           /* Start on the password: the game reads it */
    s2.a[7] = c->a[7]; s2.a[6] = c->a[6]; *c = s2;
    if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld load: player %d \"%s\" -> done %d error %d\n", cur_frame, (int)((pl - 0xFF0040) / 0x2C4), a + 1, rd8(pl + 0x60), rd8(pl + 0x164));
}
static void (*orig_pad_read)(M68K *);
static void pad_read(M68K *c)                            /* 0x133DA, a0 = record: its new presses (0 = pressed) */
{
    uint32_t pl = c->a[0], from = rd32(c->a[7]); int p, m = rd16(0xFFE838), record = m == 3, pr, idx[64], n;
    orig_pad_read(c);
    if (from != 0x011CD0 && from != 0x011D10 && from != 0x011E52       /* only the name screens (Quest 0x11BEC/0x11E00,
                                                           Record 0x17B2C/0x17CB2): the shop 0xFD1C and the CAMP 0x102B2
                                                           read the pad here too, and a hero there is on no name part
                                                           either -- user 2026-12-09: the merchant opened the save list */
        && from != 0x017C02 && from != 0x017C42 && from != 0x017D04) return;
    if (!mods_enabled || !sv_mode || (m != 1 && m != 3) || pl < 0xFF0040 || pl >= 0xFF0040 + 4 * 0x2C4 || (pl - 0xFF0040) % 0x2C4) return;
    p = (int)((pl - 0xFF0040) / 0x2C4);
    if (!rd16(pl + 0xD0) || rd8(pl + 0x65) || rd8(pl + 0x60) || sv_done[p]) return;   /* (only on the name, until done) */
    if (!sv_open[p]) { sv_open[p] = 1; sv_wait[p] = 0; sv_cur[p] = 0; sv_del[p] = 0; sv_ready[p] = 0; }
    pr = ~(int)c->d[0] & 0xFF;
    SETB(c->d[0], 0xFF);                                 /* the game sees nothing */
    if (sv_ready[p]) {                                   /* a save came in (every copy, the same frame) */
        sv_ready[p] = 0;
        if (sv_wait[p]) { sv_open[p] = 0; sv_wait[p] = 0; sv_done[p] = 1; sv_apply(c, pl, record); return; }
    }
    n = save_local(p) ? sv_list(record, idx) : 0;
    if ((pr & 0x20) && !record) {                        /* Quest, B: leave (user 2026-12-10) -- the game's B on an empty
                                                           name (0x1217A) drops the player; with nobody left, name_back
                                                           goes back to the QUEST menu */
        M68K s2 = *c;
        sv_open[p] = 0; sv_wait[p] = 0; sv_done[p] = 0; shop_sound(c, 0x3C);
        wr16(pl + 0x158, 0); wr8(pl + 0x16F, 0);
        c->a[0] = pl; JSR(c, 0x0FD020, 0x01217A);
        s2.a[7] = c->a[7]; s2.a[6] = c->a[6]; *c = s2;
        return;
    }
    if (pr & 0x20) {                                     /* B: type a name instead (Record) */
        sv_open[p] = 0; sv_wait[p] = 0; sv_done[p] = 1; shop_sound(c, 0x3C);
        c->a[0] = pl; { M68K s2 = *c; JSR(c, 0x0FD020, name_sys[record].ndraw); s2.a[7] = c->a[7]; s2.a[6] = c->a[6]; *c = s2; }
        return;
    }
    if (sv_wait[p]) return;
    if (pr & 0xD0) {                                     /* A, C, Start: load */
        sv_wait[p] = 1; shop_sound(c, 0x3B);
        if (n > 0 && save_local(p)) {
            SaveEnt *e = &save_ent[idx[sv_cur[p] % n]]; char t[200]; int len, k;
            len = snprintf(t, sizeof t, "%d|%s|%s", e->cls, e->name, e->pw);
            if (e->has_tow && !record) { t[len++] = '|'; for (k = 0; k < 52; k++) len += snprintf(t + len, sizeof t - (size_t)len, "%02X", e->tow[k]); }   /* (+ the towers) */
            sv_q[p][0] = 1; sv_q[p][1] = (uint8_t)len;
            for (k = 0; k < len; k++) sv_q[p][2 + k] = (uint8_t)t[k];
            sv_qn[p] = len + 2; sv_qi[p] = 0;
        }
        return;
    }
    if (!save_local(p) || n <= 0) return;
    if (pr & 0x01) { sv_cur[p] = (sv_cur[p] + n - 1) % n; sv_del[p] = 0; shop_sound(c, 0x3A); }
    else if (pr & 0x02) { sv_cur[p] = (sv_cur[p] + 1) % n; sv_del[p] = 0; shop_sound(c, 0x3A); }
    else if (pr & 0x08) sv_del[p] = 0;
    else if (pr & 0x04) {                                /* Left twice: delete */
        if (!sv_del[p]) { sv_del[p] = 1; shop_sound(c, 0x3A); }
        else {
            int i, at = idx[sv_cur[p] % n];
            for (i = at; i < n_save - 1; i++) save_ent[i] = save_ent[i + 1];
            n_save--; saves_write(); sv_del[p] = 0;
            if (sv_cur[p] >= n - 1 && sv_cur[p] > 0) sv_cur[p]--;
            shop_sound(c, 0x3C);
        }
    }
}
int mods_save_view(int p, char line[3][32], int *cls, uint16_t *pal)   /* g4host.cpp: player p's save list, if open
                                                           (display only); pal: the hero's colours (else unchanged) */
{
    int record = rd16(0xFFE838) == 3, idx[64], n;
    if (p < 0 || p > 3 || !sv_open[p] || !mods_enabled) return 0;
    *cls = -1;
    if (!save_local(p)) { snprintf(line[0], 32, "PLAYER %d", p + 1); snprintf(line[1], 32, "IS CHOOSING A SAVE"); line[2][0] = 0; return 1; }
    n = sv_list(record, idx);
    if (!n) { snprintf(line[0], 32, "NO SAVES YET"); snprintf(line[1], 32, record ? "B: TYPE A NAME" : "B: BACK"); line[2][0] = 0; return 1; }
    {   SaveEnt *e = &save_ent[idx[sv_cur[p] % n]];
        *cls = e->cls;
        if (e->has_pal) memcpy(pal, e->pal, sizeof e->pal);
        snprintf(line[0], 32, "%-10s %2d/%d", e->name, sv_cur[p] % n + 1, n);
        snprintf(line[1], 32, "%s", e->when);
        if (sv_wait[p]) snprintf(line[2], 32, "LOADING...");
        else if (sv_del[p]) snprintf(line[2], 32, "LEFT AGAIN: DELETE");
        else snprintf(line[2], 32, record ? "A:LOAD B:NAME <<:DEL" : "A:LOAD B:BACK <<:DEL"); }
    return 1;
}
static int st_mode = -1, st_grid;                         /* the test on screen (-1: none), the grid colour */
static const uint32_t st_grid_rgb[4] = {0xFFFFFF, 0xFF0000, 0x00FF00, 0x0000FF};
static const char *const st_grid_name[4] = {"White", "Red", "Green", "Blue"};
static int st_entry(int step) { return step == 0 ? 1 : step == 14 ? 2 : step + 2; }   /* COLOR TEST: ramp step -> entry */
int mods_test_colours(uint32_t rgb[64], uint64_t *mask)
{
    int i, bd = host_vdp_reg(7) & 63;
    if (st_mode < 0) return 0;
    if (!rgb) return 1;                                    /* (only asked whether the test is on) */
    *mask = 0;
#define ST_SET(i, v) (rgb[i] = (v), *mask |= 1ull << (i))
    if (st_mode == 1)                                      /* palette 1 grey, 0 red, 2 green, 3 blue: step s (0 brightest,
                                                              15 black = the backdrop) in entry st_entry(s), so that the
                                                              title (palette 1: the font's cells are colour 1, its
                                                              letters 2) is dark on white, as Gauntlet II's */
        for (i = 0; i < 15; i++) {
            uint32_t v = (uint32_t)(255 * (15 - i) / 15); int e = st_entry(i);
            ST_SET(16 + e, v << 16 | v << 8 | v); ST_SET(e, v << 16); ST_SET(32 + e, v << 8); ST_SET(48 + e, v);
        }
    else if (st_mode == 3)                                 /* STATISTICS: Gauntlet II's cyan text, green values, black */
        for (i = 1; i <= 3; i++) { ST_SET(16 * i + 1, 0); ST_SET(16 * i + 2, i == 1 ? 0x00E8E8 : i == 2 ? 0x30E030 : 0xFFFFFF); }
    else {                                                 /* palette 3: the titles' (black cells, white letters) */
        ST_SET(48 + 1, 0); ST_SET(48 + 2, 0xFFFFFF);
        ST_SET(48 + 15, st_mode == 2 ? st_grid_rgb[st_grid] : 0);   /* the grid; Alpha: the title's box */
        if (st_mode == 0) { ST_SET(16 + 1, 0x4C7C7C); ST_SET(32 + 1, 0x4C7C7C); }   /* Alpha: the font's cells teal */
    }
    ST_SET(bd, st_mode == 0 ? 0x4C7C7C : 0);              /* the backdrop: teal (Gauntlet II's) or black */
#undef ST_SET
    return 1;
}
static void st_text(M68K *c, int colour, int col, int row, uint32_t str)
{
    M68K s2 = *c;
    SETW(c->d[1], (uint16_t)colour); SETW(c->d[2], (uint16_t)col); SETW(c->d[3], (uint16_t)row); c->a[1] = str;
    JSR(c, 0x0FD020, 0x01D0F2);
    s2.a[7] = c->a[7]; s2.a[6] = c->a[6]; *c = s2;
}
static void st_wait_release(M68K *c)                    /* the button that left a screen must not also act behind it */
{
    int k, q, held;
    for (k = 0; k < 120; k++) {
        for (q = 0, held = 0; q < 4; q++) if ((uint8_t)~rd8(0xFF0040 + 0x2C4u * (uint32_t)q + 0x22) & 0xF0) held = 1;
        if (!held) break;
        JSR(c, 0x0FD020, 0x020496);
    }
}
static void stats_draw(M68K *c, int cols, int page, int ask);
static int stats_input(int d0, int *page, int *ask);
static void screen_test(M68K *c, int stats)
{
    static uint8_t keep[0x10000];
    int page = 0, ask = 0;
    static uint32_t s_title[3], s_row[5], s_grid[4];
    static const char *const title[3] = {"Alpha Test", "Color Test", "Convergence Test"};
    uint8_t *vram = host_vram();
    int k, x, y, redraw = 1, quit = 0, keep_r17, keep_r18;
    if (!s_title[0]) {
        char b[40];
        for (k = 0; k < 3; k++) s_title[k] = put_string(title[k]);
        for (k = 0; k < 3; k++) { for (x = 0; x < 32; x++) b[x] = (char)(32 + 32 * k + x); b[32] = 0; s_row[k] = put_string(b); }
        for (k = 0; k < 2; k++) { for (x = 0; x < 32; x++) b[x] = (char)(0xA0 + 32 * k + x); b[32] = 0; s_row[3 + k] = put_string(b); }
        for (k = 0; k < 4; k++) s_grid[k] = put_string(st_grid_name[k]);
    }
    memcpy(keep, vram, sizeof keep); keep_r17 = host_vdp_reg(17); keep_r18 = host_vdp_reg(18);
    for (k = 1; k <= 15; k++) memset(vram + 32 * k, k * 0x11, 32);           /* tiles 1-15: solid colour k */
    for (k = 0; k < 4; k++)                                                   /* tiles 16-19: grid cells (+ right, bottom edge) */
        for (y = 0; y < 8; y++) for (x = 0; x < 8; x++) {
            int on = x == 0 || y == 0 || (x == 4 && y == 4) || ((k & 1) && x == 7) || ((k & 2) && y == 7);
            uint8_t *b = vram + 32 * (16 + k) + 4 * y + x / 2;
            if (on) *b |= (uint8_t)(x & 1 ? 0x0F : 0xF0); else *b &= (uint8_t)(x & 1 ? 0xF0 : 0x0F);
        }
    memset(vram + 32 * 20, 0, 32);                                            /* tile 20: blank */
    st_mode = stats ? 3 : 0;
    while (!quit) {
        {   /* (drawn every frame: the game's VBlank keeps rewriting the side panel) */
            int W40 = (host_vdp_reg(12) & 0x81) != 0, cols = W40 ? 40 : 32, r16 = host_vdp_reg(16);
            int pw = (r16 & 3) == 3 ? 128 : (r16 & 3) == 1 ? 64 : 32, ph = (r16 & 0x30) == 0x30 ? 128 : (r16 & 0x30) == 0x10 ? 64 : 32;
            int px, py, hsB, vsB;
            uint32_t pb = (uint32_t)(host_vdp_reg(4) & 7) << 13, sat = (uint32_t)(host_vdp_reg(5) & 0x7E) << 9;
            int tcol = st_mode == 2 ? (cols - 16) / 2 : W40 ? 7 : 3, tlen = st_mode == 3 ? 0 : (int)strlen(title[st_mode]);
            if (redraw) { JSR(c, 0x0FD020, 0x020496); JSR(c, 0x0FD020, 0x01CE30); }   /* wait a frame, clear the screen */
            memset(vram + sat, 0, 8);                                         /* no sprites */
            host_vdp_set(17, 0); host_vdp_set(18, 0x80);                      /* the window (where the menus' text goes) over
                                                                                 the whole screen: the side panel gone */
            {   uint32_t wb = (uint32_t)(host_vdp_reg(3) & (W40 ? 0x3C : 0x3E)) << 10; int ww = W40 ? 64 : 32;   /* (every frame:
                                                                                 the game's VBlank rewrites the side panel there) */
                for (y = 0; y < 32; y++) for (x = 0; x < ww; x++) {               /* the clear's opaque cells -> blank */
                    uint8_t *p = vram + ((wb + (uint32_t)(y * ww + x) * 2) & 0xFFFF); p[0] = 0; p[1] = 20; } }
            {   uint32_t hb = (uint32_t)(host_vdp_reg(13) & 0x3F) << 10;     /* plane B's scroll (the menus move it 24 px
                                                                                 for the side panel): drawn where it shows */
                hsB = (vram[hb + 2] << 8 | vram[hb + 3]) & 0x3FF; vsB = host_vsram(1) & 0x3FF; }
            for (py = 0; py < ph; py++)
                for (px = 0; px < pw; px++) {
                    int t = 20, pal = 3;
                    x = ((px * 8 + hsB) & (pw * 8 - 1)) / 8; y = ((py * 8 - vsB) & (ph * 8 - 1)) / 8;
                    if (x >= cols || y >= 28 || st_mode == 3) t = 20;
                    else if (st_mode == 0) t = (y == 1 && x >= tcol - 1 && x <= tcol + tlen) ? 15 : 20;
                    else if (st_mode == 2) t = 16 + (x == cols - 1) + 2 * (y == 27);
                    else {
                        int l = W40 ? 4 : 0, gx = x - l;                     /* 32 bars: grey 16, then the colours */
                        if (W40 && (x == 3 || x == 36) ) { t = st_entry(9); pal = 1; }   /* the grey frame */
                        else if (W40 && (x < 3 || x > 36)) t = 20;
                        else if (W40 && (y == 0 || y == 27)) { t = st_entry(9); pal = 1; }
                        else if (gx < 16) { t = gx < 15 ? st_entry(gx) : 20; pal = 1; }
                        else { int top = W40 ? 1 : 0, h = W40 ? 26 : 28, band = (y - top) * 3 / h;
                               t = gx - 16 < 15 ? st_entry(gx - 16) : 20; pal = band == 0 ? 0 : band == 1 ? 2 : 3; }
                    }
                    if (st_mode == 2 && ((y == 1 && x >= tcol - 1 && x <= tcol + tlen)
                                         || (y == 26 && x >= cols / 2 - 4 && x < cols / 2 + 4))) t = 20;
                    {   uint16_t e = (uint16_t)(t | pal << 13); uint8_t *p = vram + ((pb + (uint32_t)(py * pw + px) * 2) & 0xFFFF);
                        p[0] = (uint8_t)(e >> 8); p[1] = (uint8_t)e; }
                }
            if (st_mode == 3) stats_draw(c, cols, page, ask);
            else st_text(c, st_mode == 1 ? 1 : 3, tcol, 1, s_title[st_mode]);
            if (st_mode == 0)
                for (k = 0; k < 10; k++) {                    /* ASCII in colour 1 and 2, kana in colour 1 and 2 */
                    static const int row[10] = {4, 5, 6, 8, 9, 10, 13, 14, 16, 17}, str[10] = {0, 1, 2, 0, 1, 2, 3, 4, 3, 4},
                                     colr[10] = {1, 1, 1, 2, 2, 2, 1, 1, 2, 2};
                    st_text(c, colr[k], W40 ? 4 : 0, row[k], s_row[str[k]]);
                }
            if (st_mode == 2) st_text(c, 3, cols / 2 - (int)strlen(st_grid_name[st_grid]) / 2, 26, s_grid[st_grid]);
            redraw = 0;
        }
        {   int d0;
            JSR(c, 0x0FD020, 0x024792); d0 = (int)(c->d[0] & 0xFF);
            if (st_mode == 3) { int r = stats_input(d0, &page, &ask); if (r < 0) quit = 1; else if (r) { redraw = 1; shop_sound(c, 0x3A); } }
            else if (!(d0 & 0x80) || !(d0 & 0x20)) quit = 1;                  /* Start or B: back */
            else if (~d0 & 0x50) { st_mode = (st_mode + 1) % 3; redraw = 1; shop_sound(c, 0x3A); }   /* A or C: next */
            else if (st_mode == 2 && !(d0 & 0x04)) { st_grid = (st_grid + 3) & 3; redraw = 1; }
            else if (st_mode == 2 && !(d0 & 0x08)) { st_grid = (st_grid + 1) & 3; redraw = 1; }
        }
        if (!quit) JSR(c, 0x0FD020, 0x020496);
    }
    st_mode = -1;
    memcpy(vram, keep, sizeof keep); host_vdp_set(17, keep_r17); host_vdp_set(18, keep_r18);   /* the Options screen as it was */
}
/* OPTIONS' Hero Test and Screen Test items: A or C (D4 = 0; Left/Right do nothing, as Controller Test) */
static void opt_test(M68K *c, int screen)
{
    M68K s2 = *c;
    if (W(c->d[4])) return;
    if (screen) screen_test(c, screen == 2);
    else {
        hero_viewer(c);
        JSR(c, 0x0FD020, 0x01CE30);                                           /* the OPTIONS screen again */
        c->a[7] -= 4; wr32(c->a[7], rd8(0xFFE791) ? 0x039852u : 0x03963Eu); JSR(c, 0x0FD020, 0x01CCFA); c->a[7] += 4;
    }
    st_wait_release(c);
    s2.a[7] = c->a[7]; s2.a[6] = c->a[6]; *c = s2;
}
static void hero_test(M68K *c) { opt_test(c, 0); }
static void screen_test_item(M68K *c) { opt_test(c, 1); }
static void stats_item(M68K *c) { opt_test(c, 2); }
/* OPTIONS on MODE SELECT: the game's Options screen (0x23F52, which takes its table by mode, $FFE838) with the
   general table in mode 0's place for the while */
static void general_options(M68K *c)
{
    uint32_t keep_tab = rd32(OPT_TABLE); uint16_t keep_mode = rd16(0xFFE838);
    M68K s2 = *c;
    wr32(OPT_TABLE, opt_general); wr16(0xFFE838, 0);
    JSR(c, 0x0FD020, 0x023F52);
    wr32(OPT_TABLE, keep_tab); wr16(0xFFE838, keep_mode);
    s2.a[7] = c->a[7]; s2.a[6] = c->a[6]; *c = s2;
}
/* LOCAL GAME / ONLINE (user, 2026-11-22): in front of MODE SELECT (0x236A4, called by the main loop
   at 0x520 after the title; Z set = a game was played, clear = back to the title). LOCAL GAME is
   MODE SELECT as before (backing out of it comes back here); ONLINE is HOST GAME / JOIN GAME (the
   lobby, mods_lobby*). In an online session (the restarted copies) MODE SELECT comes straight away,
   and only the host's controller moves its cursor. */
/* online: while a game menu runs (0x23E96: MODE SELECT, SELECT GAME, ...), only the host's controller
   counts (g4host.cpp clears the other seats' buttons while this is set) */
int mods_menu_host_only;
/* MODE SELECT's descriptions (user 2026-12-10, their text): under the box, the line for the item under the cursor.
   The game's menu 0x23E96 keeps its cursor in d4 and waits for the pad with 0x24792 every frame, so that wrapper
   draws them while msel_on (set by menu_wrap around MODE SELECT only) */
static int msel_on, msel_last, msel_shop;
static void (*orig_menu_pad)(M68K *);
static void msel_desc(M68K *c, int item)
{
    static const char *const desc[6][3] = {
        {"THE ARCADE CLASSIC.", "BRING FRIENDS AND", "GO DEEEEEEEP."},
        {"TAKE YOUR HEROES ON A", "GRAND ADVENTURE.", ""},
        {"LAST ONE STANDING WINS.", "", ""},
        {"RACE AGAINST THE CLOCK", "(AND YOURSELF). EARN", "MONEY FOR THE SHOP."},
        {"SPEND YOUR GOLD ON", "UPGRADES FOR ARCADE", "MODE AND QUEST MODE."},
        {"", "", ""}};                                   /* OPTIONS: none yet */
    static uint32_t s[6][3], blank;
    int r, k;
    M68K save = *c;
    if (!blank) {
        blank = put_string("                         ");
        for (k = 0; k < 6; k++) for (r = 0; r < 3; r++) s[k][r] = desc[k][r][0] ? put_string(desc[k][r]) : 0;
    }
    if (!msel_shop && item >= 4) item++;                 /* (online: no SHOP line) */
    for (r = 0; r < 3; r++) {
        c->d[1] = 2; c->d[2] = 1; c->d[3] = (uint32_t)(20 + r); c->a[1] = blank; JSR(c, 0x0FD020, 0x01D0F2);
        if (item >= 0 && item < 6 && s[item][r]) {
            c->d[1] = 2; c->d[2] = (uint32_t)((27 - (int)strlen(desc[item][r])) / 2); c->d[3] = (uint32_t)(20 + r);
            c->a[1] = s[item][r]; JSR(c, 0x0FD020, 0x01D0F2);
        }
    }
    save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save;
}
static void menu_pad_wrap(M68K *c)                        /* 0x24792 */
{
    if (msel_on && mods_enabled && (int16_t)W(c->d[4]) != msel_last) { msel_last = (int16_t)W(c->d[4]); msel_desc(c, msel_last); }
    if (shopd_on && (int16_t)W(c->d[4]) != shopd_last) { shopd_last = (int16_t)W(c->d[4]); shopd_draw(c, shopd_last); }
    orig_menu_pad(c);
}
static void (*orig_menu)(M68K *);
static void shop_run(M68K *c);
static int cpu_seats_n(void);
static void menu_wrap(M68K *c)
{
    uint32_t sp = c->a[7], lst = rd32(sp + 10);
    /* BATTLE's menu (0x238CA: list 0x39842 / 0x39A4C, 4 lines): no Options line since the OPTIONS SPLIT */
    if (mods_enabled && rd16(sp + 4) == 4 && (lst == 0x039842u || lst == 0x039A4Cu)) {
        {                                                /* line 4 = HORDE MODE (user 2026-12-14; online too, 2026-12-15); with a CPU opponent (offline), line 5 =
                                                           its difficulty. Choosing either calls the Options 0x23F52 (lines 3+)
                                                           -> battle_opts */
            static uint32_t cl[2], cs[3], cn[3], hs; int jp = lst == 0x039A4Cu, nl = cpu_on ? 6 : 4;   /* (line 6: how many CPUs,
                                                           user 2026-12-16) */
            if (!cs[0]) { cs[0] = put_string("CPU: Easy"); cs[1] = put_string("CPU: Medium"); cs[2] = put_string("CPU: Hard"); hs = put_string("Horde Mode");
                          cn[0] = put_string("CPUs: 1"); cn[1] = put_string("CPUs: 2"); cn[2] = put_string("CPUs: 3"); }
            if (!cl[jp]) { cl[jp] = put_long(rd32(lst)); put_long(rd32(lst + 4)); put_long(rd32(lst + 8)); put_long(hs); put_long(cs[1]); put_long(cn[0]); }
            wr32(cl[jp] + 16, cs[cpu_level]); wr32(cl[jp] + 20, cn[cpu_seats_n() - 1]); wr32(sp + 10, cl[jp]);
            wr16(sp + 4, (uint16_t)nl); if (rd16(sp + 8) >= nl) wr16(sp + 8, 0);
        }
    }
    /* MODE SELECT (0x23716: list 0x3982A, 4 lines) gets SHOP offline (user 2026-11-30, moved from SELECT PLAY) and
       OPTIONS (user 2026-12-02, the shared settings and the tests: general_options); choosing one runs it, then MODE
       SELECT is drawn again */
    if (mods_enabled && rd16(sp + 4) == 4 && (lst == 0x3982Au || lst == 0x39A34u)) {   /* (0x39A34: the Japanese list,
                                                           title record 0x39960 -- user 2026-12-04: with the options
                                                           remembered, Japanese had no way back to OPTIONS) */
        static uint32_t lists[2][2], recs[2][2]; int k, on = mods_online ? 1 : 0, n = on ? 5 : 6, jp = lst == 0x39A34u;
        uint32_t *list = lists[jp], *rec = recs[jp], trec = jp ? 0x039960u : 0x039766u;
        if (!list[0]) {
            uint32_t shop = put_string("SHOP"), opts = put_string("OPTIONS");
            int v;
            for (v = 0; v < 2; v++) {
                list[v] = put_long(rd32(lst)); for (k = 1; k < 4; k++) put_long(rd32(lst + 4u * (uint32_t)k));
                if (!v) put_long(shop);
                put_long(opts);
                rec[v] = here; for (k = 0; k < 24; k++) wr8(here++, rd8(trec + (uint32_t)k));
                wr16(rec[v] + 20, (uint16_t)(0x0B + (v ? 5 : 6) + 1));   /* the box taller by the extra lines */
            }
        }
        if (quest_return) { wr16(sp + 4, 1); return; }   /* back to the QUEST menu: Quest, without the menu */
        for (;;) {
            M68K s2;
            JSR(c, 0x0FD020, 0x01CE30);                  /* clear, then the taller box */
            c->a[7] -= 4; wr32(c->a[7], rec[on]); JSR(c, 0x0FD020, 0x01CCFA); c->a[7] += 4;
            wr16(sp + 4, (uint16_t)n); wr32(sp + 10, list[on]);
            msel_on = 1; msel_last = -99; msel_shop = !on;
            mods_menu_host_only++; orig_menu(c); mods_menu_host_only--;
            msel_on = 0; msel_desc(c, -1);               /* (the lines cleared) */
            wr32(sp + 10, lst);
            {   int ch = (int16_t)rd16(sp + 4);
                if (ch < 4) return;                      /* a mode, or backed out */
                wr16(sp + 8, (uint16_t)ch);              /* (the cursor stays on SHOP / OPTIONS) */
                s2 = *c; if (ch == n - 1) general_options(c); else shop_run(c); s2.a[7] = c->a[7]; s2.a[6] = c->a[6]; *c = s2; }
            st_wait_release(c);                          /* the B that left must not also leave MODE SELECT */
            wr16(sp + 4, 4);
        }
    }
    /* QUEST / RECORD menus (0x11A90: list 0x29BFA / 0x29C06, box 0x29A0E; 0x17A28: list 0x31904 / 0x31910, box 0x315B4):
       LOAD SAVEGAME / ENTER PASSWORD / NEW GAME / OPTIONS (user 2026-12-04) -- the first two are the game's Continue */
    if (mods_enabled && rd16(sp + 4) == 3 && (lst == 0x29BFAu || lst == 0x29C06u || lst == 0x31904u || lst == 0x31910u)) {
        static uint32_t lists[2][2], recs[2], s_load, s_enter;
        /* QUEST (user 2026-12-10): LOAD GAME / NEW GAME / OPTIONS -- no Enter Password (the save list replaces it);
           three lines, the game's own box. RECORD keeps its four. */
        static const int to_game_r[4] = {1, 1, 0, 2}, to_game_q[3] = {1, 0, 2};
        static uint32_t s_loadq;
        int rm = lst >= 0x31904u, jp = lst == 0x29C06u || lst == 0x31910u, k, g = rd16(sp + 8), cur, ch, nl = rm ? 4 : 3;
        const int *to_game = rm ? to_game_r : to_game_q;
        uint32_t box = rm ? 0x0315B4u : 0x029A0Eu;
        if (!s_load) { s_load = put_string("Load Savegame"); s_enter = put_string("Enter Password"); s_loadq = put_string("Load Game"); }
        if (!lists[rm][jp]) {
            if (rm) { lists[rm][jp] = put_long(s_load); put_long(jp ? rd32(lst + 4) : s_enter); put_long(rd32(lst)); put_long(rd32(lst + 8)); }
            else { lists[rm][jp] = put_long(s_loadq); put_long(rd32(lst)); put_long(rd32(lst + 8)); }
        }
        if (!recs[rm]) { recs[rm] = here; for (k = 0; k < 24; k++) wr8(here++, rd8(box + (uint32_t)k)); if (rm) wr16(recs[rm] + 20, (uint16_t)(rd16(box + 20) + 1)); }
        if (rm) cur = to_game[sv_last[rm] & 3] == g ? sv_last[rm] & 3 : g == 0 ? 2 : g == 1 ? 1 : 3;
        else cur = (sv_last[rm] & 3) < 3 && to_game[sv_last[rm] & 3] == g ? sv_last[rm] & 3 : g == 0 ? 1 : g == 1 ? 0 : 2;
        JSR(c, 0x0FD020, 0x01CE30);                      /* clear, then the (taller) box */
        c->a[7] -= 4; wr32(c->a[7], recs[rm]); JSR(c, 0x0FD020, 0x01CCFA); c->a[7] += 4;
        wr16(sp + 4, (uint16_t)nl); wr16(sp + 8, (uint16_t)cur); wr32(sp + 10, lists[rm][jp]);
        mods_menu_host_only++; orig_menu(c); mods_menu_host_only--;
        wr32(sp + 10, lst);
        ch = (int16_t)rd16(sp + 4);
        if (ch < 0 || ch >= nl) return;
        sv_last[rm] = ch; sv_mode = ch == 0; sv_autojoin = sv_mode && !rm; if (!rm) tow_have = 0;   /* (a new game or load: no tower memory yet) */
        for (k = 0; k < 4; k++) { sv_open[k] = sv_wait[k] = sv_done[k] = 0; sv_ready[k] = 0; sv_rxlen[k] = 0; }
        if (sv_mode) for (k = 0; k < 4; k++) {            /* (CAMP > Exit to Menu leaves each record its last name and
                                                           password; on joining the game puts a hero with a name straight on
                                                           the password part ($65 = name length > 0: Quest 0x11C9C, Record
                                                           0x17BC8), so the list never opened and the old save came back --
                                                           user 2026-12-09: "I have to back up through the entire password just
                                                           to select a different character". Load Savegame forgets them, as the
                                                           game's own new-game clears do (0x11C7A / 0x17BAE). Game state, the
                                                           same on every copy: online unaffected) */
            uint32_t r = 0xFF0040 + 0x2C4u * (uint32_t)k;
            if (rm == 0) { wr16(r + 0x152, 0); wr32(r + 0x154, 0); wr16(r + 0x158, 0); wr32(r + 0x15A, 0); wr8(r + 0x16F, 0);
                           wr16(r + 0x15E, 0); wr32(r + 0x160, 0); wr8(r + 0x17F, 0); }
            else { wr16(r + 0x1B4, 0); wr32(r + 0x1B6, 0); wr8(r + 0x1C3, 0); wr16(r + 0x1BA, 0); wr32(r + 0x1BC, 0); wr8(r + 0x1D3, 0); }
        }
        wr16(sp + 4, (uint16_t)to_game[ch]);
        return;
    }
    mods_menu_host_only++; orig_menu(c); mods_menu_host_only--;
}
static void (*orig_mode_select)(M68K *);
static int play_choice_last, online_choice_last;
static int lobby_run(M68K *c, int hosting);            /* below: 1 = everyone is restarting */
void host_quit(void);                                   /* g4host.cpp: close the program as the window's X does */
static void mode_select(M68K *c)
{
    static uint32_t rec_play, list_play, rec_online, list_online, rec_quit, list_quit;
    cpu_on = 0; horde_on = 0;                            /* (a new game: no CPU until Battle asks) */
    horde_unforce();
    if (mods_enabled) join_marks_clear();
    if (!mods_enabled || mods_online || rd8(0xFFE82C) || rd8(0xFFE871)) { orig_mode_select(c); return; }
    if (!rec_play) {
        static const char *const play[3] = {"LOCAL GAME", "ONLINE", "EXIT GAME"}, *const online[2] = {"HOST GAME", "JOIN GAME"},
                          *const quit[2] = {"NO", "YES"};   /* (EXIT GAME: user 2026-12-15, "no EXIT GAME option in the main menu") */
        rec_play = menu_record("SELECT PLAY", play, 3, &list_play);
        rec_online = menu_record("ONLINE", online, 2, &list_online);
        rec_quit = menu_record("EXIT GAME?", quit, 2, &list_quit);
    }
    wr8(0xFFE79B, 0xFF);                                /* as MODE SELECT starts (0x236A8..0x236D2) */
    JSR(c, 0x0FD020, 0x01E406); JSR(c, 0x0FD020, 0x01E43C); JSR(c, 0x0FD020, 0x01E576); JSR(c, 0x0FD020, 0x01E5AC);
    JSR(c, 0x0FD020, 0x01E99A); JSR(c, 0x0FD020, 0x01EA08);
    if (quest_return || modesel_direct) {               /* (Magical Room / CAMP > Exit: SELECT PLAY passed) */
        modesel_direct = 0;
        orig_mode_select(c);
        quest_return = 0;
        if (c->z) return;                               /* (backed out of MODE SELECT: SELECT PLAY, as usual) */
    }
    for (;;) {
        int choice = run_menu(c, rec_play, list_play, 3, play_choice_last);
        if (choice < 0) {                               /* backed out: to the title, as MODE SELECT does */
            wr8(0xFFE79B, 0); wr16(0xFFE838, 0); c->z = 0;
            host_vdp_set(1, host_vdp_reg(1) & ~0x40);   /* the display off until the title switches it on (user 2026-12-02:
                                                           the title loads its picture over two frames with the screen on --
                                                           the game's own tear, half the old menu in the title's colours) */
            return;
        }
        if (choice == 2) {                              /* EXIT GAME: NO is lit first; YES closes the program */
            if (run_menu(c, rec_quit, list_quit, 2, 0) == 1) { if (getenv("G4MODDEBUG")) fprintf(stderr, "EXIT GAME\n"); host_quit(); }
            continue;
        }
        play_choice_last = choice;
        if (choice == 0) {
            orig_mode_select(c);
            if (c->z) return;                           /* a game was played */
            continue;                                   /* backed out of MODE SELECT: this screen again */
        }
        for (;;) {                                      /* ONLINE */
            int oc = run_menu(c, rec_online, list_online, 2, online_choice_last);
            if (oc < 0) break;
            online_choice_last = oc;
            if (lobby_run(c, oc == 0)) { c->z = 0; return; }   /* (the program restarts online) */
        }
    }
}
/* The lobby (user, 2026-11-22): HOST GAME listens (port 47100) and lists who has joined and in
   which colour; JOIN GAME asks for the host's address (typed; the last one is remembered), connects,
   and lets the player pick a free colour with left/right. The host is 1P red. The host's Start
   begins: every copy restarts the program online (host_relaunch), skips the title and lands in
   MODE SELECT. B leaves. The screen is a box drawn over the menu screen (mods_lobby_lines). */
uint8_t host_local_pressed(void); void host_text_begin(void); int host_text_state(void); const char *host_text(void);
void host_text_end(void); void host_text_begin_with(const char *s); void host_text_set(const char *s); uint32_t host_rom_hash(void); void host_relaunch(int hosting, int players, int seat, const char *addr);
extern "C" void launch_save_join(const char *base, const char *addr);
static char lobby_line[10][40]; static int lobby_nlines, lobby_on;
int mods_lobby_lines(const char **out, int max)
{
    int k;
    if (!lobby_on) return 0;
    for (k = 0; k < lobby_nlines && k < max; k++) out[k] = lobby_line[k];
    return k;
}
static void lobby_clear(void) { lobby_nlines = 0; memset(lobby_line, 0, sizeof lobby_line); }
static void lobby_text(int k, const char *t) { snprintf(lobby_line[k], sizeof lobby_line[k], "%s", t); if (k + 1 > lobby_nlines) lobby_nlines = k + 1; }
static const char *seat_name[4] = {"1P RED", "2P BLUE", "3P YELLOW", "4P GREEN"};
static void lobby_seat_lines(int hosting, int mine)
{
    int s2, mask = lobby_seats();
    for (s2 = 0; s2 < 4; s2++) {
        char t[40]; const char *who = s2 == 0 ? (hosting ? "HOST (YOU)" : "HOST") : !(mask & (1 << s2)) ? "OPEN" : (!hosting && s2 == mine) ? "YOU" : "PLAYER";
        snprintf(t, sizeof t, "%-10s %s", seat_name[s2], who);
        lobby_text(2 + s2, t);
    }
}
static int lobby_wait_b(M68K *c)                       /* a message until B / Start */
{
    for (;;) { JSR(c, 0x0FD020, 0x020496); if (host_local_pressed() & 0xB0) return 0; }   /* B, Start (0x20|0x80), A 0x10 */
}
extern char mods_base[1024];
static char host_addr_line[2][40];
static int lobby_run(M68K *c, int hosting)
{
    char addr[256] = "";
    lobby_on = 1; lobby_clear(); memset(lobby_line, 0, sizeof lobby_line);
    host_local_pressed();                              /* (forget the press that chose this) */
    if (hosting) {
        if (!lobby_host_open(47100, host_rom_hash())) {
            lobby_text(0, "HOST GAME"); lobby_text(2, "PORT 47100 IS IN USE"); lobby_text(4, "B: BACK");
            lobby_wait_b(c); lobby_on = 0; return 0;
        }
        {   /* the addresses others type to join (only shown here: not part of the online game) */
            char me[2][16]; int na = lobby_local_addrs(me, 2);
            snprintf(host_addr_line[0], sizeof host_addr_line[0], "ADDRESS: %s", na ? me[0] : "?");
            if (na > 1) snprintf(host_addr_line[1], sizeof host_addr_line[1], "     OR: %s", me[1]);
            else snprintf(host_addr_line[1], sizeof host_addr_line[1], "INTERNET: SEE README 4A");
        }
        for (;;) {
            uint8_t p; int n = 0, s2;
            JSR(c, 0x0FD020, 0x020496);
            lobby_poll();
            for (s2 = 1; s2 < 4; s2++) if (lobby_seats() & (1 << s2)) n++;
            lobby_clear();
            lobby_text(0, "HOST GAME  (PORT 47100)");
            lobby_seat_lines(1, 0);
            lobby_text(7, host_addr_line[0]);
            lobby_text(8, host_addr_line[1]);
            lobby_text(9, n ? "START: BEGIN   B: CANCEL" : "WAITING...   B: CANCEL");
            p = host_local_pressed();
            if (p & 0x20) { lobby_close(); lobby_on = 0; return 0; }          /* B */
            if ((p & 0x80) && n) {                                           /* Start */
                int players = lobby_go();
                lobby_close();
                host_relaunch(1, players, 0, NULL);                         /* (does not return) */
            }
        }
    }
    /* JOIN GAME: the address */
    host_text_begin();
    for (;;) {
        int st;
        JSR(c, 0x0FD020, 0x020496);
        lobby_clear();
        lobby_text(0, "JOIN GAME");
        lobby_text(2, "HOST ADDRESS:");
        {   char t[40]; const char *h = host_text(); size_t l = strlen(h);
            static int blink; blink++;
            snprintf(t, sizeof t, "%s%s", l > 26 ? h + l - 26 : h, (blink / 20) % 2 ? "_" : " "); lobby_text(3, t); }
        lobby_text(5, "TYPE IT, THEN ENTER");
        lobby_text(6, "ESC: BACK");
        st = host_text_state();
        if (st < 0) { host_text_end(); lobby_on = 0; return 0; }
        if (st > 0) { snprintf(addr, sizeof addr, "%s", host_text()); host_text_end(); break; }
    }
    lobby_clear(); lobby_text(0, "JOIN GAME"); lobby_text(2, "CONNECTING...");
    JSR(c, 0x0FD020, 0x020496);
    if (!addr[0] || !lobby_join_open(addr, 47100, host_rom_hash())) {
        lobby_clear(); lobby_text(0, "JOIN GAME"); lobby_text(2, "NO HOST AT THAT ADDRESS"); lobby_text(4, "B: BACK");
        lobby_wait_b(c); lobby_on = 0; return 0;
    }
    launch_save_join(mods_base, addr);
    for (;;) {
        uint8_t p; int r;
        JSR(c, 0x0FD020, 0x020496);
        r = lobby_poll();
        if (r == 1) host_relaunch(0, lobby_players(), lobby_my(), addr);    /* GO (does not return) */
        if (r < 0) {
            lobby_clear(); lobby_text(0, "JOIN GAME");
            lobby_text(2, r == -1 ? "THE HOST HAS ANOTHER ROM" : r == -3 ? "THE GAME IS FULL" : "THE HOST HAS LEFT");
            lobby_text(4, "B: BACK");
            lobby_close(); lobby_wait_b(c); lobby_on = 0; return 0;
        }
        lobby_clear();
        lobby_text(0, "JOIN GAME");
        lobby_seat_lines(0, lobby_my());
        lobby_text(7, "LEFT/RIGHT: COLOUR  B: LEAVE");
        lobby_text(8, "WAITING FOR THE HOST...");
        p = host_local_pressed();
        if (p & 0x20) { lobby_close(); lobby_on = 0; return 0; }
        if ((p & 0x0C) && lobby_my()) {                                    /* left 4 / right 8: the next free colour */
            int d = (p & 0x08) ? 1 : -1, s2 = lobby_my(), k;
            for (k = 0; k < 3; k++) { s2 += d; if (s2 > 3) s2 = 1; if (s2 < 1) s2 = 3; if (!(lobby_seats() & (1 << s2))) { lobby_want(s2); break; } }
        }
    }
}
static void arcade_screen(M68K *c) { cpu_on = 0; horde_on = 0; game_choice_then(c, orig_arcade_screen); }
static void record_screen(M68K *c) { cpu_on = 0; horde_on = 0; game_choice_then(c, orig_record_screen); }

/* Quest Mode (user, 2026-11-27): SELECT GAME first -- GAUNTLET III (the NES Gauntlet's quest, built on
   Gauntlet 4's Quest; so far its Quest Hub with the Labyrinths' names, g4host.cpp hub_labels) or
   GAUNTLET IV (the game's own Quest). Backing out of the Quest screen comes back here. */
int quest_nes;
static int nq_lab = -1, nq_stage;                      /* the Labyrinth being played (nesquest.h) and its stage */
static uint8_t nq_progress[3];                           /* $FFE869/$FFE86A/$FFE878 before the boss stage */
static void (*orig_quest_screen)(M68K *);
static void quest_menu(M68K *c);
static void quest_screen(M68K *c)
{
    cpu_on = 0; horde_on = 0;
    static uint32_t rec, list; static const char *const items[2] = {"GAUNTLET III", "GAUNTLET IV"};
    if (!rec) rec = menu_record("SELECT GAME", items, 2, &list);
    for (;;) {
        int choice = quest_return ? (quest_nes ? 0 : 1) : run_menu(c, rec, list, 2, quest_nes ? 0 : 1);
        quest_return = 0;                                /* (Magical Room: the same game's QUEST menu) */
        if (choice < 0) { c->z = 0; return; }           /* backed out: to the mode select */
        quest_nes = choice == 0;
        nq_lab = -1; orb_state = ORB_NONE; g3_ending = 0;
        level_mix = 0;
        level_my = 0;
        if (quest_nes && lset[2].count) { level_set_g2 = level_set_g3 = 1; use_set(2); }   /* Gauntlet II rules
                                                           (the extras), but no narration, thief or G2 music (as
                                                           Deeper Dungeons); the NES rooms are the "level set" */
        else { level_set_g2 = level_set_g3 = 0; }
        quest_menu(c);                                   /* (the game's screen; back to it from the names) */
        if (c->z) return;
    }
}
int mods_quest_nes(void) { return mods_enabled && quest_nes && (rd16(0xFFE838) == 1 || (rd16(0xFFE838) == 2 && orb_state == ORB_FIGHT)); }

/* GAUNTLET III's Labyrinths (nesquest.h). Gauntlet 4's Quest does the rest: the hub (its doorway table 0x1B0A
   gives the area $FFE844), the stage tally, the stage intro. Here: the hub's doorway -> the Labyrinth with that
   box; each stage's record is the NES room from nes_levels.bin (level_ptr); an exit (Gauntlet 4: $FFE85C = 1 and
   straight to the tower's top, 0x6BFE) leads to the next stage of the list instead; the last stage is the boss
   chamber of the tower the user chose (the game's own top floor: $FFE844 = that tower, $FFE846 = its top), and
   finishing it returns to the hub beside the Labyrinth's box. */
static int nq_record(int L, int s)                     /* the stage's index in nes_levels.bin (bosses are not in it) */
{
    int k = 0, l, i;
    for (l = 0; l < 5; l++) for (i = 0; i < nq_labs[l].count; i++) {
        if (l == L && i == s) return nq_labs[l].stage[i].room == NQ_BOSS ? -1 : k;
        if (nq_labs[l].stage[i].room != NQ_BOSS) k++;
    }
    return -1;
}
/* The stage texts while GAUNTLET III is played: the tower lists 0x2501A.. (one per area: the panel's name at
   row 4, the intro's big name and "TOWER" -- op 0x14 -- above "FLOOR: n") get the Labyrinth's name, "FLOOR:"
   becomes "ROOM: " and the panel's "F" after the number a space; the number ($FFE846) is the NES map number.
   Patched in the loaded ROM image only while GAUNTLET III's Quest runs, put back otherwise. */
#define NQ_SHOWN 0x2F5FF0u                             /* GAUNTLET III: the map number the panel shows (a word) */
static void nes_texts(void)
{
    static const uint32_t list[5] = {0x2501A, 0x2504C, 0x2507E, 0x250B0, 0x250E2};
    static uint32_t big[5], panel[5], blank, laby; static int applied = -2;
    static uint8_t orig_floor[7], orig_f[2], saved[5][0x30];
    int want = mods_quest_nes() ? nq_lab : -2, L, k;
    {   /* the area names by G4 area (0 Earth 1 Water 2 Fire 3 Wind 4 Castle): 0x29C26 = the CAMP password page's 7-column
           slot before the password (0x10C72), 0x29C12 = the password screen's "Earth tower." (0x11F02) -> the Labyrinths
           (user 2026-12-02: GAUNTLET III passwords read as Gauntlet IV's) */
        static const char *const pw_name[5] = {"Forest ", " Water ", " Court ", "Dungeon", " Vault "},
                          *const pw_long[5] = {"Forest Labyrinth.", "Water Labyrinth.", "Court Labyrinth.", "Dungeon Labyrinth.", "The Vault."};
        static uint32_t orig[10], mine[10]; static int names = -1; int on = mods_quest_nes() != 0;
        if (on != names) {
            if (!mine[0]) for (k = 0; k < 5; k++) {
                orig[k] = rd32(0x29C12 + 4u * (uint32_t)k); orig[5 + k] = rd32(0x29C26 + 4u * (uint32_t)k);
                mine[k] = put_string(pw_long[k]); mine[5 + k] = put_string(pw_name[k]);
            }
            for (k = 0; k < 5; k++) {
                wr32(0x29C12 + 4u * (uint32_t)k, on ? mine[k] : orig[k]); wr32(0x29C26 + 4u * (uint32_t)k, on ? mine[5 + k] : orig[5 + k]);
            }
            names = on;
        }
    }
    if (want == -1) want = applied >= 0 ? applied : -2;   /* between Labyrinths (the hub): keep the last ones */
    if (want == applied) return;
    if (!blank) {
        blank = put_string(""); laby = put_string("LABYRINTH");
        for (L = 0; L < 5; L++) {
            big[L] = panel[L] = put_string(nq_labs[L].name);
        }
        memcpy(orig_floor, g4_mem + 0x259BB, 7); memcpy(orig_f, g4_mem + 0x259C2, 2);
        for (k = 0; k < 5; k++) memcpy(saved[k], g4_mem + list[k], 0x30);
    }
    if (want < 0) {                                      /* Gauntlet 4's own texts */
        memcpy(g4_mem + 0x259BB, orig_floor, 7); memcpy(g4_mem + 0x259C2, orig_f, 2);
        wr32(0x25114, 0xFFE846); wr32(0x2513C, 0xFFE846);  /* the panel / intro number: the floor again */
        wr16(0x25110, 2); wr16(0x25138, 2); wr16(0x2510C, 0x23); wr16(0x2510C, 0x23);
        for (k = 0; k < 5; k++) memcpy(g4_mem + list[k], saved[k], 0x30);
    } else {
        memcpy(g4_mem + 0x259BB, "ROOM: ", 7); memcpy(g4_mem + 0x259C2, " ", 2);
        wr32(0x25114, NQ_SHOWN); wr32(0x2513C, NQ_SHOWN);  /* the panel's and the intro's number (print records
                                                           pointing at $FFE846) show the NES map number instead, also on
                                                           the boss floor, where $FFE846 must stay the tower's top floor */
        for (k = 0; k < 5; k++) {
            uint32_t b = list[k];
            wr16(b + 0x10, 27); wr32(b + 0x14, panel[want]);                 /* panel: the name from column 27 */
            /* intro (big letters, 2 columns each, 27 columns wide): the name centred on row 6, LABYRINTH on
               row 8 in TOWER's place (the castle's list has no TOWER: the Vault shows the Earth list, below) */
            wr16(b + 0x1C, (uint16_t)((27 - 2 * (int)strlen(nq_labs[want].name)) / 2)); wr16(b + 0x1E, 6); wr32(b + 0x20, big[want]);
            if (k < 4) { wr16(b + 0x28, 4); wr16(b + 0x2A, 8); wr32(b + 0x2C, laby); }
        }
    }
    applied = want;
}
static void nq_digits(void)                              /* the panel / intro number's digit count (print records 0x25108 /
                                                           0x25130: op, colour, x, y, DIGITS, flags, pointer): 3 from map 100
                                                           (user 2026-12-08: the VAULT's boss floor showed "VAULT 01") */
{
    int d = rd16(NQ_SHOWN) >= 100 ? 3 : 2;
    wr16(0x25110, (uint16_t)d); wr16(0x25138, (uint16_t)d);
    wr16(0x2510C, (uint16_t)(d == 3 ? 0x22 : 0x23));       /* the panel's x: one column left (its edge cut the third) */
    wr16(0x2510C, (uint16_t)(d == 3 ? 0x22 : 0x23));       /* the panel's x: one column left (its edge cut the third) */
}
static void (*orig_quest_from_hub)(M68K *), (*orig_quest_from_stage)(M68K *);
static void quest_from_hub(M68K *c)                    /* 0x1A0E: the hub's level has ended (a doorway) */
{
    int L;
    if (mods_enabled && rd16(0xFFE84E) == 0x1F && !rd8(0xFFE866)) quest_return = 1;   /* the Magical Room, game not won:
                                                           back to the QUEST menu (no password screen: the passwords made
                                                           here are saved, 0x1AC8 -> save_store) */
    orig_quest_from_hub(c);
    if (quest_return) wr8(0xFFE871, 0);                  /* (0x1ABA set it: the game's "continue" -- after the game over
                                                           it skips the menus straight to the name/password screen) */
    if (!mods_quest_nes() && rd16(0xFFE842) == 0 && getenv("G4G4FLOOR")) {   /* test aid G4G4FLOOR=area,floor: GAUNTLET IV's
                                                           Quest, any doorway leads to that tower floor (Q = area*10+floor+142) */
        int a = 0, f = 1; M68K s = *c;
        sscanf(getenv("G4G4FLOOR"), "%d,%d", &a, &f);
        wr16(0xFFE844, (uint16_t)a); wr16(0xFFE846, (uint16_t)f);
        JSR(c, 0x001A5E, 0x01310A);
        s.a[7] = c->a[7]; s.a[6] = c->a[6]; *c = s;
    }
    if (!mods_quest_nes() || rd16(0xFFE842) != 0) return;
    nq_lab = -1;
    for (L = 0; L < 5; L++) if (nq_labs[L].box == (int16_t)rd16(0xFFE844)) { nq_lab = L; nq_stage = 0; }
    if (nq_lab >= 0 && getenv("G4NESSTAGE")) {           /* test aid: start at that stage (0 = the first) */
        nq_stage = atoi(getenv("G4NESSTAGE")); if (nq_stage >= nq_labs[nq_lab].count - 1) nq_stage = nq_labs[nq_lab].count - 2;
        if (!strcmp(getenv("G4NESSTAGE"), "boss")) nq_stage = nq_labs[nq_lab].count - 1; }   /* G4NESSTAGE=boss: its boss floor */
    if (nq_lab >= 0) {
        while (nq_labs[nq_lab].stage[nq_stage].kind == NQ_TREASURE) nq_stage++;   /* no treasure rooms */
        wr16(0xFFE846, (uint16_t)(nq_labs[nq_lab].first + nq_stage));  /* shown: the NES map number */
        wr16(NQ_SHOWN, (uint16_t)(nq_labs[nq_lab].first + nq_stage)); nq_digits();
        if (rd16(0xFFE844) == 4) wr16(0xFFE844, 0);        /* the Vault's stages use a tower's area (its intro
                                                           list has the second line); the hub return is set below */
        if (getenv("G4NESSTAGE") && !strcmp(getenv("G4NESSTAGE"), "boss") && nq_labs[nq_lab].box != 4) {   /* (test aid: as
                                                           quest_from_stage sets the boss floor up -- G4's top floor) */
            nq_progress[0] = rd8(0xFFE869); nq_progress[1] = rd8(0xFFE86A); nq_progress[2] = rd8(0xFFE878);
            wr16(0xFFE844, (uint16_t)nq_labs[nq_lab].boss_area); wr16(0xFFE846, rd16(0x1B24 + 2u * (uint32_t)nq_labs[nq_lab].boss_area));
        }
    }
    if (nq_lab >= 0 && orb_state != ORB_EPILOGUE && orb_state != ORB_END2) orb_state = ORB_NONE;
    if (nq_lab >= 0 && nq_labs[nq_lab].box == 4 && getenv("G4ORBTEST")) {   /* test aid: G4ORBTEST=10 (the Vault's
                                                           dragon floor) or 11 (the Orb chamber, dragon beaten) at once */
        int t = atoi(getenv("G4ORBTEST")), fl = t == 11 ? 11 : 10; M68K s = *c;   /* 12: floor 10, Morack's second form */
        if (t == 12) orb_state = ORB_DRAGON2;
        if (fl == 10) { wr8(0xFFE874, 0xFF); wr16(0xFFE914, 0); }
        wr8(0xFFE878, 0x0F);                             /* the four keys (the castle's dragon can be hurt) */
        nq_stage = nq_labs[nq_lab].count - 1;
        wr16(0xFFE844, 4); wr16(0xFFE846, (uint16_t)fl); wr8(0xFFE875, 0xFF);
        if (fl == 11) { wr8(0xFFE866, 0xFF); wr16(0xFFE864, 1); wr16(0xFFE85C, 1); wr16(0xFFE84C, 16); wr16(0xFFE84E, 1); }
        JSR(c, 0x001A5E, 0x01310A);
        s.a[7] = c->a[7]; s.a[6] = c->a[6]; *c = s;
    }
    nes_texts();
    if (getenv("G4MODDEBUG") && nq_lab >= 0) fprintf(stderr, "GAUNTLET III: into %s\n", nq_labs[nq_lab].name);
}
static void quest_from_stage(M68K *c)                  /* 0x1B2E: a stage has ended */
{
    static const int top[5] = {1, 1, 10, 10, 10};       /* 0x1B24: each tower's top floor */
    const nq_labyrinth *lab;
    if (!mods_quest_nes() || nq_lab < 0) { orig_quest_from_stage(c); return; }
    lab = &nq_labs[nq_lab];
    if (lab->box == 4 && nq_stage >= lab->count - 1) {    /* the Vault's dragon floor (10) and the Orb chamber (11) */
        uint16_t fl = rd16(0xFFE846); int st = (int16_t)rd16(0xFFE85C);
        if (getenv("G4MODDEBUG")) fprintf(stderr, "GAUNTLET III Vault: floor %d left (stairs %d, cell %d,%d), orb state %d\n", fl, st, rd16(0xFFE84C), rd16(0xFFE84E), orb_state);
        if (fl == 10 && st == 1 && rd8(0xFFE866) && orb_state == ORB_NONE) {   /* the stairs behind the dragon */
            orb_state = ORB_SHUT; wr16(0xFFE844, 4); orig_quest_from_stage(c); return; }
        if (fl == 11 && orb_state == ORB_TAKEN) {         /* the Orb taken: Ending 1, as Gauntlet IV ends its Quest
                                                           (the hub's exit row, 0x1AA8) */
            g3_ending = 1; nq_lab = -1; wr16(0xFFE84C, 16); wr16(0xFFE84E, 0x1F); wr8(0xFFE866, 0xFF);
            orig_quest_from_hub(c); return; }
        if (fl == 11 && st == -1 && orb_state == ORB_GONE) {   /* the Orb destroyed, down the stairs: Morack again */
            orb_state = ORB_DRAGON2; wr8(0xFFE866, 0); wr16(0xFFE844, 4); orig_quest_from_stage(c);
            wr8(0xFFE78D, 0);                            /* (the Orb chamber's 0x169A2 switched G4's level time
                                                           limit on, 0x393E: a countdown printed over the panel's logo
                                                           -- user 2026-12-08 -- that ends the game at 0) */
            wr8(0xFFE874, 0xFF); wr16(0xFFE914, 0);         /* the dragon's logic runs again (0xA86E -> 0x14312; set at
                                                           the top floor only while the castle's gem bit is clear) */
            return; }
        if (orb_state == ORB_DRAGON2_WON) orb_state = ORB_EPILOGUE;   /* -> the hub, the merchant's epilogue */
        else if (orb_state != ORB_EPILOGUE) orb_state = ORB_NONE;
    }
    if (nq_stage >= lab->count - 1 || rd16(0xFFE85C) == 0) {   /* the boss is beaten (or the stage was left):
                                                           back to the hub, beside the Labyrinth's box */
        wr16(0xFFE85C, 0); wr16(0xFFE844, (uint16_t)lab->box);
        if (nq_stage >= lab->count - 1) {                /* what the boss's tower gave (its gem, tower cleared:
                                                           $FFE86A, $FFE878, $FFE869 bits by area; all four gems
                                                           open the castle) goes to the Labyrinth's own box */
            static const uint32_t reg[3] = {0xFFE869, 0xFFE86A, 0xFFE878}; int q;
            for (q = 0; q < 3; q++) {
                uint8_t now = rd8(reg[q]);
                if (now & ~nq_progress[q]) wr8(reg[q], (uint8_t)(nq_progress[q] | (lab->box < 4 ? 1u << lab->box : 0)));
            }
        }
        if (getenv("G4MODDEBUG")) fprintf(stderr, "GAUNTLET III: %s %s, back to the hub\n", lab->name, nq_stage >= lab->count - 1 ? "done" : "left");
        nq_lab = -1;
        orig_quest_from_stage(c);
        return;
    }
    nq_stage++;
    while (lab->stage[nq_stage].kind == NQ_TREASURE) nq_stage++;   /* no treasure rooms (user 2026-11-27: "remove the
                                                           treasure rooms, entirely"); the other maps keep their numbers */
    wr16(0xFFE85C, 1);
    if (lab->stage[nq_stage].room == NQ_BOSS) {          /* the tower top of the boss's tower */
        nq_progress[0] = rd8(0xFFE869); nq_progress[1] = rd8(0xFFE86A); nq_progress[2] = rd8(0xFFE878);
        wr16(0xFFE844, (uint16_t)lab->boss_area);
        wr16(0xFFE846, (uint16_t)(top[lab->boss_area] - 1));
    } else {
        wr16(0xFFE844, (uint16_t)(lab->box == 4 ? 0 : lab->box));
        wr16(0xFFE846, 4);                               /* a middle floor: never the top (1 or 10) */
    }
    wr16(NQ_SHOWN, (uint16_t)(lab->first + nq_stage)); nq_digits();   /* the panel's number (nes_texts) */
    if (getenv("G4MODDEBUG")) fprintf(stderr, "GAUNTLET III: %s stage %d\n", lab->name, lab->first + nq_stage);
    orig_quest_from_stage(c);
    if (lab->stage[nq_stage].room != NQ_BOSS) wr16(0xFFE846, (uint16_t)(lab->first + nq_stage));   /* shown: the
                                                           NES map number (set back to a middle floor at the next exit) */
}

/* 0x2266 places the heroes at a level's start: after stairs ($FFE85C set) on the stairs' cell $FFE84C (where
   they left the floor below -- Gauntlet IV's floors line up), else on the map's own start squares ($FFE7BC,
   from the start cells). NES rooms don't line up: the exit's cell can be inside a wall or a closed-off corner
   of the next room (user test 2026-11-27: COURT 7, FOREST 21, WATER 64), so a Labyrinth's rooms always use
   the room's own start (the NES hero's place). */
/* GAUNTLET III boss floors (Gauntlet IV tower tops; user's Labyrinth plans 2026-11-27): each Labyrinth's dragon
   colour, no special floor tiles, and the plan's wall/floor style. */
static int nq_boss_now(void)
{
    return mods_quest_nes() && nq_lab >= 0 && nq_labs[nq_lab].stage[nq_stage].room == NQ_BOSS && rd16(0xFFE842) == 0;
}
/* 0x1EB1E loads the dragon's palette: table *(0x42DE) + 32 x ($FFE844, +1 once $FFE866 is set). Rows: 0 green
   (Earth), 1 blue (Water), 2 red (Fire), 3 grey (Wind), 4 yellow (Castle), 5 dark gold. The Labyrinth's colour
   is used instead (Dungeon's Wind chamber: yellow; the Vault: gold); the game's own fades then follow it. */
static void (*orig_dragon_pal)(M68K *);
static void dragon_pal(M68K *c)
{
    static const int row[5] = {2, 0, 4, 1, 5};          /* NQ_DRAGON_RED GREEN YELLOW BLUE GOLD */
    if (nq_boss_now()) {
        uint16_t area = rd16(0xFFE844); uint8_t done = rd8(0xFFE866);
        wr16(0xFFE844, (uint16_t)row[nq_labs[nq_lab].dragon % 5]); wr8(0xFFE866, 0);
        orig_dragon_pal(c);
        wr16(0xFFE844, area); wr8(0xFFE866, done);
        return;
    }
    orig_dragon_pal(c);
}
/* 0x19122 decodes the level into $FFE246 (then 0x18D8C builds and draws it): on a boss floor the tower's special
   floor tile (code 1: Fire damage, Earth slow, Water slip, Wind stream) becomes plain floor (user: "no damage/slow/
   stream/slip tiles"). The Vault (Castle) chamber is left as it is. */
static void (*orig_level_decode)(M68K *);
static void level_decode(M68K *c)
{
    orig_level_decode(c);
    if (nq_boss_now() && nq_labs[nq_lab].box != 4) {
        int i, n = 0;
        for (i = 0; i < 1024; i++) if (rd8(0xFFE246 + (uint32_t)i) == 0x01) { wr8(0xFFE246 + (uint32_t)i, 0x00); n++; }
        if (getenv("G4MODDEBUG")) fprintf(stderr, "GAUNTLET III boss floor: %d special tiles removed\n", n);
        /* (user 2026-12-08: "stairways to escape to a previous map ... just have the EXITs in the corners") -- the tower
           top's stairs in the bottom rows (0x19 up / 0x1A down: the corners) become exits 0x18; the ones further in stay */
        for (i = 29 * 32; i < 1024; i++) { int t = rd8(0xFFE246 + (uint32_t)i); if (t == 0x19 || t == 0x1A) wr8(0xFFE246 + (uint32_t)i, 0x18); }
    }
}
/* Gauntlet 4's per-floor memory $FFE879[area * 10 + floor - 1] (10 floors a tower; bits = what is cleared there):
   0x13166 (level build 0x18DB0) strips a floor whose tower is cleared ($FFE869 bit) or whose bits say so, 0x13302 (0x18ED6)
   answers "may this appear", 0x13130 (0x7364) records. In a GAUNTLET III Labyrinth room the "floor" $FFE846 is the NES map
   number (63-100), so all three read and wrote far past the table ($FFE8B7..$FFE904, the dragon's health among it), and
   with every Labyrinth done the VAULT's rooms (tower area 0) were built EMPTY (user 2026-12-08, VAULT 85: no enemies).
   NES rooms have no such memory: each plays fresh. Boss floors (G4's own tower tops) keep Gauntlet 4's rules. */
static int nq_room_now(void)
{
    return mods_quest_nes() && nq_lab >= 0 && rd16(0xFFE842) == 0 && rd16(0xFFE838) == 1 && !nq_boss_now();
}
static void (*orig_floor_mem_build)(M68K *), (*orig_floor_mem_may)(M68K *), (*orig_floor_mem_set)(M68K *);
static void floor_mem_build(M68K *c)                       /* 0x13166 */
{
    uint16_t fl; uint8_t gems, b; uint32_t slot;
    if (!nq_room_now()) { orig_floor_mem_build(c); return; }
    fl = rd16(0xFFE846); gems = rd8(0xFFE869);              /* as a fresh floor 1 of an uncleared tower */
    slot = 0xFFE879 + 10u * (uint32_t)(rd16(0xFFE844) & 3); b = rd8(slot);
    wr16(0xFFE846, 1); wr8(0xFFE869, (uint8_t)(gems & ~(1 << (rd16(0xFFE844) & 7)))); wr8(slot, 0);
    orig_floor_mem_build(c);
    wr8(slot, b); wr8(0xFFE869, gems); wr16(0xFFE846, fl);
}
static void floor_mem_may(M68K *c)                         /* 0x13302: d1 = 1 normal */
{
    if (!nq_room_now()) { orig_floor_mem_may(c); return; }
    c->d[1] = (c->d[1] & 0xFFFF0000u) | 1;
}
static void floor_mem_set(M68K *c)                         /* 0x13130: nothing kept for NES rooms */
{
    if (!nq_room_now()) { orig_floor_mem_set(c); return; }
    wr16(0xFFE85E, (uint16_t)(rd16(0xFFE85E) + 1));        /* (its count is still kept) */
}
/* 0x11E96 (from the hub's level end, 0x1A8A): Gauntlet 4's tower PASSWORD screen on entering a tower (skipped once the
   tower is cleared, $FFE869, or was entered before, $FFE86E); at its end the tower's floor memory is cleared and $FFE86E /
   $FFE868 get its bit. GAUNTLET III (user 2026-12-08): no such password -- its Labyrinths have no trap puzzles across
   floors, no way back and no middle starts -- so only the end's bookkeeping is done. */
static void (*orig_tower_pw)(M68K *);
static void tower_pw(M68K *c)
{
    int a = rd16(0xFFE844) & 7, k;
    if (!mods_enabled) { orig_tower_pw(c); return; }    /* (GIV too since 2026-12-10: no password screen; a loaded save's
                                                           tower memory instead -- tow_*) */
    if ((rd8(0xFFE869) >> a & 1) || (rd8(0xFFE86E) >> a & 1)) return;
    if (a < 5) for (k = 0; k < 10; k++)
        wr8(0xFFE879 + 10u * (uint32_t)a + (uint32_t)k, !mods_quest_nes() && tow_have && (tow_pend[50] >> a & 1) ? tow_pend[a * 10 + k] : 0);
    if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld tower %d entered: memory %s\n", cur_frame, a, !mods_quest_nes() && tow_have && (tow_pend[50] >> a & 1) ? "from the save" : "new");
    wr8(0xFFE86E, (uint8_t)(rd8(0xFFE86E) | 1 << a)); wr8(0xFFE868, (uint8_t)(rd8(0xFFE868) | 1 << a));
}
static void (*orig_hero_place)(M68K *);
static void hero_place(M68K *c)
{
    uint16_t stairs = rd16(0xFFE85C);
    int own = mods_quest_nes() && nq_lab >= 0 && rd16(0xFFE842) == 0;
    if (own && nq_labs[nq_lab].box == 4 && rd16(0xFFE846) == 11) own = 0;   /* the Orb chamber: Gauntlet IV's own
                                                           stairs placement (from the dragon floor's stairs) */
    if (own) wr16(0xFFE85C, 0);
    if (own && nq_labs[nq_lab].stage[nq_stage].room == NQ_BOSS) {
        /* the boss floor: Gauntlet IV's stairs would put the heroes on the NES exit's cell (user 2026-11-27: COURT's
           boss room put them in the upper-left corner, room 18's exit (1,1)). Every boss floor has its stairs pocket
           at the bottom middle -> the four start places (pixels, $FFE7BC x/y words) are set there. */
        static const int px[4] = {16, 15, 17, 16}, py[4] = {30, 30, 30, 29}; int i;
        static const int dx[4] = {13, 19, 12, 20}, dy[4] = {21, 21, 22, 22};   /* Morack's second form (the Orb shot,
                                                           down its stairs): in the arena, below the dragon (user
                                                           2026-12-08: not back in the pocket "as if never fought") */
        int two = orb_state == ORB_DRAGON2 && rd16(0xFFE846) == 10;
        for (i = 0; i < 4; i++) { wr16(0xFFE7BC + 4u * (uint32_t)i, (uint16_t)((two ? dx[i] : px[i]) * 16)); wr16(0xFFE7BE + 4u * (uint32_t)i, (uint16_t)((two ? dy[i] : py[i]) * 16)); }
    }
    if (getenv("G4PLACELOG")) {                         /* test aid */
        int i; fprintf(stderr, "hero_place: stairs %d cell %04X starts", stairs, rd16(0xFFE84C));
        for (i = 0; i < 8; i++) fprintf(stderr, " %04X", rd16(0xFFE7BC + 2 * i));
        fprintf(stderr, " | exits:"); for (i = 0; i < 1024; i++) if (rd8(0xFFE246 + i) >= 4 && rd8(0xFFE246 + i) <= 6) fprintf(stderr, " %d,%d=%02X", i & 31, i >> 5, rd8(0xFFE246 + i));
        fprintf(stderr, "\n"); }
    orig_hero_place(c);
    if (own) wr16(0xFFE85C, stairs);
}

/* ULTIMATE CHALLENGE (SHOP, user 2026-11-30): bought in the shop (GAUNTLET III / IV, after finishing that Quest with
   all four heroes), switched on in the Quest Options ("Locked" until bought: offline by any of this computer's
   players, online by the host -- the same on every copy). While on, in that Quest: no shop upgrades (shop_levels),
   health locked to 750 (GAUNTLET III) / 2000 (GAUNTLET IV) (shop_tick: health and its maximum $134), equipment off
   (q_stats: 0x11680 sees the three slots $298/$29A/$29C empty) and no XP (quest_tally: the floor's $12E/$132 = 0). */
static int ult_bought(int g3)
{
    int p;
    if (mods_online) return net_upg[0][SB_ULT] >> (g3 ? 0 : 1) & 1;
    shop_load();
    for (p = 0; p < 4; p++) if (g3 ? shop_p[p].g3_ult : shop_p[p].g4_ult) return 1;
    return 0;
}
static int ultimate(void)                                /* (test aid: G4ULTIMATE=1 switches it on) */
{
    return mods_enabled && rd16(0xFFE838) == 1 && (ult_on[quest_nes ? 1 : 0] || getenv("G4ULTIMATE"));
}
static void ult_change(M68K *c) { (void)c; if (ult_bought(quest_nes)) ult_on[quest_nes ? 1 : 0] ^= 1; }
/* GIII MUSIC (user 2026-12-09: "a setting under QUEST OPTIONS to allow for alternate tracks for GIII"): Gauntlet 4 (the
   towers' tunes) or NES -- each Labyrinth's tune becomes an NES Gauntlet tune, track 0x20 + Labyrinth (music_core). A
   menu setting, so online it is the same on every copy (the factory Off at the start, then the host's choice). */
static void g3mus_change(M68K *c) { (void)c; g3_alt_music ^= 1; }
static void g3mus_draw(M68K *c)
{
    uint32_t d2 = c->d[2], d3 = c->d[3], a1 = c->a[1];
    SETW(c->d[2], W(c->d[2]) + 4); SETW(c->d[3], W(c->d[3]) + 1);
    c->a[1] = g3_alt_music ? str_g3m_nes : str_g3m_g4;
    JSR(c, FN_G3MUS_DRAW + 2, 0x01D0F2);
    c->d[2] = d2; c->d[3] = d3; c->a[1] = a1;
}
static void ult_draw(M68K *c)
{
    uint32_t d2 = c->d[2], d3 = c->d[3], a1 = c->a[1];
    if (!ult_bought(quest_nes)) ult_on[quest_nes ? 1 : 0] = 0;
    SETW(c->d[2], W(c->d[2]) + 4); SETW(c->d[3], W(c->d[3]) + 1);
    c->a[1] = !ult_bought(quest_nes) ? str_ult_locked : ult_on[quest_nes ? 1 : 0] ? str_ult_on : str_ult_off;
    JSR(c, FN_ULT_DRAW + 2, 0x01D0F2);
    c->d[2] = d2; c->d[3] = d3; c->a[1] = a1;
}
/* draw the value under the label, like 0x24692: column D2 + 4, row D3 + 1, colour D1 */
static void level_draw(M68K *c)
{
    uint32_t d2 = c->d[2], d3 = c->d[3], a1 = c->a[1];
    SETW(c->d[2], W(c->d[2]) + 4);
    SETW(c->d[3], W(c->d[3]) + 1);
    c->a[1] = level_mix ? (start_level8 ? str_mx_8 : str_mx_1) : level_set_g3 ? (start_level8 ? str_g3_8 : str_g3_1) : level_set_g2 ? (start_level8 ? str_g2 : str_g4) : (start_level8 ? str_8 : str_1);
    JSR(c, FN_LEVEL_DRAW + 2, 0x01D0F2);
    c->d[2] = d2; c->d[3] = d3; c->a[1] = a1;
}

/* 0x244DE: draw every item, label then value, last item first; the selected one (D1) in
   colour 1, the others in 2. In: D2 items, D1 selected, A3 draw routines, D6/D7 labels.
   Same as the original except that ten items start on row 6 instead of 7. */
static void item_list(M68K *c)
{
    uint32_t save[16], i;
    int n = (int16_t)W(c->d[2]), sel = (int16_t)W(c->d[1]), k;
    for (i = 0; i < 8; i++) { save[i] = c->d[i]; save[8 + i] = c->a[i]; }
    for (k = n - 1; k >= 0; k--) {
        c->d[2] = 3;
        c->d[3] = (uint32_t)((n >= 10 ? 6 : 7) + 2 * k);
        c->d[1] = (k == sel) ? 1 : 2;
        c->d[0] = (uint32_t)(4 * k);
        c->a[1] = rd32((rd8(0xFFE791) ? save[7] : save[6]) + 4 * (uint32_t)k);
        JSR(c, 0x024516, 0x01D0F2);
        c->d[0] = (uint32_t)(4 * k);
        c->a[0] = rd32(save[8 + 3] + 4 * (uint32_t)k);
        JSR(c, 0x02451C, c->a[0]);
    }
    /* the original saves and restores d0-d5/a0-a1/a5 */
    for (i = 0; i <= 5; i++) c->d[i] = save[i];
    c->a[0] = save[8]; c->a[1] = save[9]; c->a[5] = save[13];
}

static int music_pending;
static int map8_pending;                 /* the next arcade_next goes to the real map 8 */

/* 0xF06 arcade_next. On reaching level 8 it takes map $FFE762 -- unless the countdown
   $FFE770 is still at its power-on 3, when it marks a hidden power-up level and picks a
   random map (0x890); $FFE762 itself holds the level the last Arcade game ended on (>= 8).
   For a Start Level 8 game: map 8, and the countdown left where a first visit leaves it (2). */
static void (*orig_next_level)(M68K *);
static void next_level(M68K *c)
{
    if (level_set_g2 && mods_enabled) { orig_next_level(c); wr16(0xFFE768, 99); return; }   /* Gauntlet II mode:
                                     its own treasure rooms instead of Gauntlet 4's countdown ($FFE768) */
    if (map8_pending) {
        map8_pending = 0;
        wr16(0xFFE762, 8);
        wr16(0xFFE770, 2);
        orig_next_level(c);
        wr16(0xFFE770, 2);
        return;
    }
    orig_next_level(c);
}                /* Arcade level-8 start: the first level still needs its song */

static void (*orig_setup_arcade)(M68K *);
static void setup_arcade(M68K *c)
{
    orig_setup_arcade(c);
    if (start_level8) {
        /* the game's own way into level 8: with the level counter at 7, arcade_next (0xF06)
           counts to 8 and starts the treasure-room countdown; map8_pending makes it take the
           real map 8 (see next_level). The difficulty ramp ($FFE782) starts fresh, as after
           the level 4 "exit to 8" */
        uint32_t d0 = c->d[0];
        wr16(0xFFE760, 7);
        map8_pending = 1;
        JSR(c, 0x000C80, 0x000F06);
        JSR(c, 0x000C80, 0x0040D8);                     /* level data pointer, as 0xC7C does */
        c->d[0] = d0;
        music_pending = 1;
    }
}

/* 0x288E, level-start music (Arcade: 0x28AE). Arcade starts its song only on level 1
   (counter $FFE760 <= 1, BGM on) and lets it play on; from level 8 on it starts none. On the
   first level of a level-8 start it runs once as if on level 1. */
static void (*orig_level_music)(M68K *);
static void level_music(M68K *c)
{
    if (music_pending && rd16(0xFFE838) == 0) {
        uint16_t counter = rd16(0xFFE760);
        music_pending = 0;
        wr16(0xFFE760, 1);
        orig_level_music(c);
        wr16(0xFFE760, counter);
        return;
    }
    music_pending = 0;
    orig_level_music(c);
}

static void (*orig_record_start)(M68K *);
static void record_start(M68K *c)                       /* 0x17B2C, reached only from the new-record path */
{
    orig_record_start(c);
    /* it chose the record ($FFE96C); 0x17A70 runs next and starts from the record's level
       counter (+$1AA, 0 for a new one): 7 makes it level 8. 0x17A70 then picks Record mode's
       random level-8 map (0x17ABC) and calls arcade_next, where map8_pending makes it map 8 */
    if (start_level8) { wr16(rd32(0xFFE96C) + 0x1AA, 7); map8_pending = 1; }
}

/* ------------------------------------------------------------------ level set: Gauntlet II */
/* --level-set gauntlet2: Arcade and Record play the arcade Gauntlet II mazes, converted by
   g2_convert.py into host/gauntlet2_levels.bin ("G4L2", u16 count, u16 0, 64-byte remap table,
   count x u32 offsets, records). The file is loaded above the cartridge at G2_BASE; the level
   pointer routine 0x40D8 hands out its records for maps 1..count (not treasure rooms, not
   Quest/Battle), and the map remap 0x19340 uses the file's table for them (Gauntlet II needs
   trap groups the Arcade table lacks). */


/* Gauntlet II pictures for the host to draw (g2_sprites.bin: "G2SP", u16 n, per picture u16 id,
   u8 w, u8 h, RGBA) */
static struct { int id, w, h; uint8_t *px; } g2pic[256];   /* was 64: g2_sprites.bin holds 93 (the posts and
                                                           most mugger frames were dropped -- user 2026-11-27) */
static int n_g2pic;
static void g2_sprites_load(const char *path)
{
    FILE *f = fopen(path, "rb"); uint8_t hd[6];
    if (!f) return;
    if (fread(hd, 1, 6, f) == 6 && !memcmp(hd, "G2SP", 4)) {
        int n = hd[4] << 8 | hd[5], k;
        for (k = 0; k < n && n_g2pic < 256; k++) {
            uint8_t e[4]; int w, h;
            if (fread(e, 1, 4, f) != 4) break;
            w = e[2]; h = e[3];
            g2pic[n_g2pic].px = (uint8_t *)malloc((size_t)(w * h * 4));
            if (!g2pic[n_g2pic].px || fread(g2pic[n_g2pic].px, 1, (size_t)(w * h * 4), f) != (size_t)(w * h * 4)) break;
            g2pic[n_g2pic].id = e[0] << 8 | e[1]; g2pic[n_g2pic].w = w; g2pic[n_g2pic].h = h; n_g2pic++;
        }
        fprintf(stderr, "Gauntlet II pictures: %d from %s\n", n_g2pic, path);
    }
    fclose(f);
}
static short g2pic_idx[1024]; static int g2pic_built = -1;   /* (a table, not a search: called per pixel -- the
                                                           search made a zoomed Gauntlet II maze slow; user 2026-12-01) */
static int g2pic_find_slow(int id)
{
    int k;
    if (g2pic_built != n_g2pic) {                        /* (built on the main thread: its first frame) */
        for (k = 0; k < 1024; k++) g2pic_idx[k] = -1;
        for (k = n_g2pic - 1; k >= 0; k--) if (g2pic[k].id >= 0 && g2pic[k].id < 1024) g2pic_idx[g2pic[k].id] = (short)k;
        g2pic_built = n_g2pic;
    }
    if (id >= 0 && id < 1024) return g2pic_idx[id];
    for (k = 0; k < n_g2pic; k++) if (g2pic[k].id == id) return k;
    return -1;
}
static inline int g2pic_find(int id) { return g2pic_built == n_g2pic && (unsigned)id < 1024 ? g2pic_idx[id] : g2pic_find_slow(id); }
/* graphics packs: the Gauntlet II picture or shape whose box the pixel mods_overlay_px was asked
   about lies in (mods_pic_id -1 = none; set for the WHOLE box, so a pack picture may use all of it):
   its number, the place in it and the brightness it was drawn at (256 = as is).
   Numbers below 100 = g2_sprites.bin pictures; 100 up = the port's own drawn shapes: */
enum { SH_IT = 100, SH_STUN = 101, SH_BEAM = 102,  /* beams: +0 green across, +1 green up-down, +2 red across,
                                                       +3 red up-down, +4 off across, +5 off up-down */
       SH_FIREBALL = 108, SH_AMULET = 110,          /* amulets +0..+4: extras 5-9 */
       SH_EXIT6 = 115, SH_ORB = 116, SH_LAST = 116 };
/* per-thread state of the per-pixel drawing (the zoom passes render lines on several threads, g4host.cpp; slot 0 =
   the main thread, 1.. = helpers). A slot number is passed in, not thread_local: MinGW emulates thread_local with a
   function call per access -- per pixel it made the Windows zoom 9x slower */
typedef struct { int pic_id, pic_x, pic_y, pic_scale; int pal_pk; long c_frame[1024]; short c_pk[1024], c_mask[1024], c_lmask[1024];
                 long q_frame[4096]; signed char q_i[4096]; long m_frame; uint8_t busy[1024]; } pxctx_t;
static pxctx_t pxc[16];
const int *mods_pic(int slot) { return &pxc[slot & 15].pic_id; }   /* id, x, y, scale of the last pixel asked about */
static void pic_at(pxctx_t *C, int id, int x, int y) { C->pic_id = id; C->pic_x = x; C->pic_y = y; }
static void pic_pk(pxctx_t *C, int pk, int x, int y)
{
    pic_at(C, g2pic[pk].id, x, y);
    if (pack_dumping) pack_dump_pic(g2pic[pk].id, g2pic[pk].w, g2pic[pk].h, g2pic[pk].px);
}
int mods_pic_size(int id, int *w, int *h)
{
    int k;
    if (id >= 180 && id <= 185) { if ((k = g2pic_find(id)) < 0) return 0; *w = g2pic[k].w; *h = g2pic[k].h; return 1; }   /* wall sheets */
    if (id >= 100) { if (id > SH_LAST || id == 109) return 0; *w = *h = id == SH_FIREBALL ? 32 : 16; return 1; }
    if ((k = g2pic_find(id)) < 0) return 0;
    *w = g2pic[k].w; *h = g2pic[k].h; return 1;
}

/* The Gauntlet II narration (g2_speech.bin from g2_speech.py, next to the level file; optional):
   "G2VO", u16 count, u16 rate, count x (u32 offset, u32 samples), signed 8-bit clips. Phrases
   163-178 are "<colour> <hero>" (red, blue, yellow, green x Warrior, Valkyrie, Wizard, Elf). */
#include "g4audio.h"
#include "g4music.h"
#include "g4extract.h"
static uint8_t *g2_voice; static long g2_voice_size; static int g2_voice_n, g2_voice_rate;
static void g2_voice_load(const char *path)
{
    FILE *f = fopen(path, "rb"); long n;
    if (!f) return;
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    free(g2_voice); g2_voice = (uint8_t *)malloc((size_t)n);
    if (!g2_voice || fread(g2_voice, 1, (size_t)n, f) != (size_t)n || n < 8 || memcmp(g2_voice, "G2VO", 4)) {
        free(g2_voice); g2_voice = NULL; fclose(f); fprintf(stderr, "narration: %s is not a G2VO file\n", path); return;
    }
    fclose(f);
    g2_voice_size = n; g2_voice_n = g2_voice[4] << 8 | g2_voice[5]; g2_voice_rate = g2_voice[6] << 8 | g2_voice[7];
    fprintf(stderr, "narration: %d Gauntlet II phrases from %s\n", g2_voice_n, path);
}
/* ---- Gauntlet II attract screens (user, 2026-11-21): g2_attract.py runs the arcade's own attract
   code on the player's gauntlet2.zip and stores the title (colour-cycling logo), the demo game,
   LEGEND, MONSTERS, credits and SCORE PER COIN as a "G2AT" file (version 2, format: write_g2at() in
   g2_attract.py): the tile pictures from the player's ROM, then per frame the changes to the
   arcade's display memory. g2at_draw() draws a frame from that memory as the arcade's video does
   (playfield, motion objects on the SLIP chains, alpha layer; same rules as snap_idx() there).
   They play after Gauntlet 4's own attract loop (its SCORE PER COIN page), before its title. */
#define G2AT_STATE 0x5786                /* REGIONS in g2_attract.py: playfield 0x2000, motion objects
                                            0x2000, alpha 0xF00, SLIP 0x80, palette 0x800, bank 2, scroll 4 */
#define G2_PF 0x0000
#define G2_MO 0x2000
#define G2_AL 0x4000
#define G2_SLIP 0x4F00
#define G2_PAL 0x4F80
#define G2_BANK 0x5780
#define G2_SCROLL 0x5782
static uint8_t *g2at;                    /* the whole file */
static long g2at_size, g2at_first, g2at_pos;
static int g2at_w, g2at_h, g2at_frames, g2at_next, g2at_showing;
static const uint8_t *g2at_tiles, *g2at_chars;   /* 32 bytes each: 8x8, two pixels per byte */
static uint8_t g2at_mem[G2AT_STATE];
static uint32_t *g2at_rgb;
int mods_online;                         /* set by the host: online copies skip these screens */
static unsigned g2at_u16(long o) { return (unsigned)g2at[o] | (unsigned)g2at[o + 1] << 8; }
static uint32_t g2at_u32(long o) { return g2at_u16(o) | (uint32_t)g2at_u16(o + 2) << 16; }
static unsigned g2m(int o) { return (unsigned)g2at_mem[o] << 8 | g2at_mem[o + 1]; }   /* arcade word (big-endian) */
static void g2at_load(const char *path)
{
    FILE *f = fopen(path, "rb"); long n; int ns;
    if (!f) return;
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    free(g2at); g2at = (uint8_t *)malloc((size_t)n); g2at_size = 0;
    if (!g2at || n < 18 || fread(g2at, 1, (size_t)n, f) != (size_t)n || memcmp(g2at, "G2AT", 4) || g2at_u16(4) != 2) {
        free(g2at); g2at = NULL; fclose(f);
        fprintf(stderr, "attract: %s is not a G2AT version 2 file (make it again with make_data)\n", path); return;
    }
    fclose(f);
    g2at_size = n; g2at_w = (int)g2at_u16(6); g2at_h = (int)g2at_u16(8); g2at_frames = (int)g2at_u16(10);
    ns = (int)g2at_u16(12); g2at_first = 14 + 4L * ns;
    if (g2at_w != 336 || g2at_h != 240 || g2at_first + 4 > n || g2at_u16(g2at_first) != 0x3000 || g2at_u16(g2at_first + 2) != 1024
        || g2at_first + 4 + 32L * (0x3000 + 1024) > n) { free(g2at); g2at = NULL; fprintf(stderr, "attract: %s: bad header\n", path); return; }
    g2at_tiles = g2at + g2at_first + 4; g2at_chars = g2at_tiles + 32L * 0x3000;
    g2at_first += 4 + 32L * (0x3000 + 1024);
    g2at_rgb = (uint32_t *)realloc(g2at_rgb, sizeof(uint32_t) * (size_t)(g2at_w * g2at_h));
    fprintf(stderr, "attract: %d Gauntlet II attract frames from %s\n", g2at_frames, path);
}
static void g2at_rewind(void)
{
    g2at_pos = g2at_first; g2at_next = 0;
    memset(g2at_mem, 0, sizeof g2at_mem);
}
static int g2_px(const uint8_t *t, int y, int x) { uint8_t b = t[y * 4 + (x >> 1)]; return x & 1 ? b & 15 : b >> 4; }
static uint32_t g2_rgb(unsigned w)                    /* arcade colour word: intensity, R, G, B (4 bits each) */
{
    unsigned i = ((w >> 12) & 15) * 17;
    return (uint32_t)(((i * ((w >> 8) & 15) * 17) >> 8) << 16 | ((i * ((w >> 4) & 15) * 17) >> 8) << 8 | ((i * (w & 15) * 17) >> 8));
}
static void g2at_draw(void)
{
    static uint16_t img[240][336]; static uint8_t seen[1024];
    int W = 336, H = 240, sx, sy, band, k;
    unsigned bank = g2m(G2_BANK) & 3, xs = g2m(G2_SCROLL), ys = g2m(G2_SCROLL + 2);
    uint32_t pal[1024];
    for (k = 0; k < 1024; k++) pal[k] = g2_rgb(g2m(G2_PAL + 2 * k));
    for (sy = 0; sy < H; sy++) {                           /* playfield, scrolled */
        int Y = (int)((sy + ys) & 511);
        for (sx = 0; sx < W; sx++) {
            int X = (int)((sx + xs) & 511);
            unsigned w = g2m(G2_PF + 2 * ((X >> 3) * 64 + (Y >> 3)));
            const uint8_t *t = g2at_tiles + 32 * (((bank * 0x1000 + (w & 0xFFF)) ^ 0x800) % 0x3000);
            img[sy][sx] = (uint16_t)((0x28 + ((w >> 12) & 7)) * 16 + g2_px(t, Y & 7, (w >> 15) ? 7 - (X & 7) : X & 7));
        }
    }
    for (band = 0; band < 64; band++) {                    /* motion objects: per 8-line band, its SLIP chain */
        int top = (int)((band * 8 - ys) & 511), chain[1024], n = 0, i;
        if (top >= H && top + 8 <= 512) continue;
        memset(seen, 0, sizeof seen);
        for (i = (int)(g2m(G2_SLIP + 2 * band) & 0x3FF); !seen[i] && n < 1024; i = (int)(g2m(G2_MO + 0x1800 + 2 * i) & 0x3FF)) {
            seen[i] = 1; chain[n++] = i;
        }
        while (n--) {                                      /* earlier in the list = in front (drawn last) */
            int e = chain[n], r, c;
            unsigned code = g2m(G2_MO + 2 * e) & 0x7FFF, w1 = g2m(G2_MO + 0x800 + 2 * e), w2 = g2m(G2_MO + 0x1000 + 2 * e);
            int color = (int)(w1 & 15), wt = (int)((w2 >> 3) & 7) + 1, ht = (int)(w2 & 7) + 1, flip = (int)((w2 >> 6) & 1);
            int x0 = (int)(w1 >> 7) - (int)xs, y0 = 511 - (int)(w2 >> 7) - ht * 8 - (int)ys;
            for (r = 0; r < ht * 8; r++) {
                int Y = (y0 + r) & 511;
                if (((Y - top) & 511) >= 8 || Y >= H) continue;
                for (c = 0; c < wt * 8; c++) {
                    int X = (x0 + c) & 511, cc = flip ? wt * 8 - 1 - c : c, v;
                    if (X >= W) continue;
                    v = g2_px(g2at_tiles + 32 * (((code + (unsigned)((r >> 3) * wt + (cc >> 3))) ^ 0x800) % 0x3000), r & 7, cc & 7);
                    if (v) img[Y][X] = (uint16_t)(0x100 + color * 16 + v);
                }
            }
        }
    }
    for (sy = 0; sy < 30; sy++)                            /* alpha layer on top */
        for (sx = 0; sx < 42; sx++) {
            unsigned w = g2m(G2_AL + 2 * (sy * 64 + sx)), colr = ((w >> 10) & 0x0F) | ((w >> 9) & 0x20);
            const uint8_t *ch = g2at_chars + 32 * (w & 0x3FF);
            int yy, xx;
            for (yy = 0; yy < 8; yy++)
                for (xx = 0; xx < 8; xx++) {
                    int v = g2_px(ch, yy, xx);
                    if (v || (w & 0x8000)) img[sy * 8 + yy][sx * 8 + xx] = (uint16_t)(colr * 4 + v);
                }
        }
    for (sy = 0; sy < H; sy++)
        for (sx = 0; sx < W; sx++) g2at_rgb[sy * W + sx] = pal[img[sy][sx] & 1023];
}
static int g2at_step(void)                             /* apply the next frame's changes and draw it; 0 at the end */
{
    long o = g2at_pos, end; unsigned k, n;
    if (g2at_next >= g2at_frames || o + 4 > g2at_size) return 0;
    end = o + 4 + (long)g2at_u32(o); o += 4;
    if (end > g2at_size || o + 2 > end) return 0;
    n = g2at_u16(o); o += 2;
    for (k = 0; k < n; k++) {
        unsigned st, len;
        if (o + 4 > end) return 0;
        st = g2at_u16(o); len = g2at_u16(o + 2); o += 4;
        if (st > G2AT_STATE || len > G2AT_STATE - st || o + (long)len > end) return 0;
        memcpy(g2at_mem + st, g2at + o, len); o += len;
    }
    g2at_draw();
    g2at_pos = end; g2at_next++;
    return 1;
}
const uint32_t *mods_g2_attract_frame(int *w, int *h)
{
    if (!g2at_showing) return NULL;
    *w = g2at_w; *h = g2at_h; return g2at_rgb;
}
/* 0x2369A, called at 0x2290C when Gauntlet 4 leaves its SCORE PER COIN page (0x228DA shows it, then
   waits 0x1C0 frames for $FFE795 (Start) or 0x23628's buttons & 6 in d1). If that wait ran out,
   play the Gauntlet II screens first, one per frame, watching the same inputs; a press ends them
   and is passed on in d1 / $FFE795 exactly as if it had come during G4's own wait. */
static void (*orig_attract_clear)(M68K *);
/* Player-supplied music (user, 2026-11-21; g4music.cpp): MP3 files in a "music" folder next to the
   level file, decoded the first time they are needed. No file = the game's own music, as before.
   Slots:
     g4_XX.mp3        Gauntlet 4's track XX (two hex digits, the number the game asks 0x1F664 for):
                      played instead of the Mega Drive music whenever the game starts that track, so
                      the game's own order is kept (00 title; 06-0A the level tunes, Arcade picks one
                      at random on level 1 and lets it run; G4MUSICLOG=1 lists the requests).
     g2_level.mp3     Gauntlet II levels (from level 1, then on through the levels),
     g2_treasure.mp3  Gauntlet II treasure rooms, g2_secret.mp3 secret rooms (the music changes only
                      on entering / leaving a room, user's rule),
     g2_attract.mp3   the Gauntlet II attract screens. */
FILE *mods_music_log;                                    /* --music-log FILE (launcher Tools: "Log music tracks"; user
                                                          2026-12-06: everything in the launcher, no .bat files) */
static FILE *music_log(void)                             /* where the music requests are listed (NULL = nowhere) */
{
    if (!mods_music_log && getenv("G4MUSICLOG")) mods_music_log = stderr;   /* (test aid: on the console) */
    return mods_music_log;
}
static char music_dir[1024];
enum { MUS_G4 = 0, MUS_G2_LEVEL = 0x100, MUS_G2_TREASURE, MUS_G2_SECRET, MUS_G2_ATTRACT, MUS_SLOTS };
static music_track mus_tab[MUS_SLOTS]; static uint8_t mus_tried[MUS_SLOTS];
static int mus_cur = -1;                                 /* the slot playing as MP3, -1 none */
static char mus_set[128];                                /* the music set (g4music.h): "" the MP3s in "music", "original"
                                                           none, else a folder inside "music" */
static int mus_set_changed;
static int mus_want_t_get(void);                              /* a new set: play_tick starts the tune again from it */
static const music_track *music_slot(int id)
{
    if (id < 0 || id >= MUS_SLOTS) return NULL;
    if (!mus_tried[id]) {
        static const char *g2n[] = { "g2_level", "g2_treasure", "g2_secret", "g2_attract" };
        char p[1200]; mus_tried[id] = 1;
        char sub[160]; snprintf(sub, sizeof sub, "%s%s", mus_set, mus_set[0] ? "/" : "");
        if (id < 0x100) snprintf(p, sizeof p, "%smusic/%sg4_%02X.mp3", music_dir, sub, id);
        else snprintf(p, sizeof p, "%smusic/%s%s.mp3", music_dir, sub, g2n[id - 0x100]);
        if (strcmp(mus_set, "original") && music_decode(p, &mus_tab[id])) {   /* an MP3 (not in Original) */
            if (id <= 4 || id == 0x10 || id == 0x11) mus_tab[id].loop = 0;   /* MP3s loop, but the game's once-only tunes
                                                           play once, as its own do (user 2026-12-09): the title 00,
                                                           Treasure Room 01-04, Betrayer 10, Explosion 11 */
        } else if (id < 0x100) {                         /* no MP3 in this set (or Original): the track recorded by
                                                           --extract-music */
            snprintf(p, sizeof p, "%sg4_music.bin", music_dir);
            music_extracted(p, id, &mus_tab[id]);
        }
    }
    return mus_tab[id].pcm ? &mus_tab[id] : NULL;
}
/* ONLINE: never. Playing a recording/MP3 means the game's own sound code gets a different
   command (0x14 instead of the track), which changes 68000 and Z80 memory -- a copy with the
   files and one without would play different games (user, 2026-11-24: doors opened on the
   host's screen only). Online everyone hears the game's own FM music (the recordings are of it). */
static int music_mp3(int id)                             /* start slot id (looped) unless it is playing; 0 = no file */
{
    const music_track *m = mods_online ? NULL : music_slot(id);
    if (!m) return 0;
    if ((mus_cur != id || !audio_music_playing()) && music_log()) fprintf(music_log(), "f%ld music: %s %X starts (%s)\n", cur_frame,
        m->gain ? "recording" : !mus_set[0] ? "MP3" : mus_set, id, m->loop ? "loops" : "once");   /* (MP3s have gain 0; the set's name) */
    if (mus_cur != id || !audio_music_playing())
        audio_music_play_ex(m->pcm, m->frames, m->channels, m->rate, m->loop, m->loop_at, m->gain ? m->gain : audio_music_gain);
    mus_cur = id;
    return 1;
}
static void music_mp3_stop(void) { audio_music_stop(); mus_cur = -1; }
const char *mods_music_base(void) { return music_dir; }   /* the folder holding "music" */
const char *mods_music_set_get(void) { return mus_set; }
void mods_music_set(const char *set)                     /* choose a music set (start-up, launcher, pause menu, CAMP) */
{
    int i;
    if (!set || !strcmp(set, mus_set)) return;
    snprintf(mus_set, sizeof mus_set, "%s", set);
    {   int t = mus_want_t_get();                        /* start it again only if it is still going: an MP3 / recording
                                                           playing, or the game's own playing a looping tune (the "once"
                                                           tunes -- title, treasure rooms, Betrayer, Explosion -- have ended) */
        mus_set_changed = mus_cur >= 0 ? audio_music_playing() : !(t <= 4 || t == 0x10 || t == 0x11);
    }
    if (mus_cur >= 0) music_mp3_stop();                  /* (the mixing runs on this thread: nothing plays them now) */
    for (i = 0; i < MUS_SLOTS; i++) { if (mus_tab[i].pcm) music_track_free(&mus_tab[i]); mus_tried[i] = 0; }
    if (music_log()) fprintf(music_log(), "f%ld music: set \"%s\"\n", cur_frame, music_set_label(mus_set));
}
static uint32_t mcmd_from;                               /* the return address of the last stop (music log) */
static void mus_follow(int what)                       /* the game's own music commands (see mcmd0..5) */
{
    if (mus_cur < 0) return;
    if (music_log() && what != 4 && what != 5) fprintf(music_log(), "f%ld music: game command %d (%s)", cur_frame, what, what == 3 ? "fade out" : what == 1 ? "stop" : what == 6 ? "quieter" : "full again");
    if (music_log() && what != 4 && what != 5) fprintf(music_log(), what == 1 ? ", return %06X\n" : "\n", mcmd_from);
    if (what == 4) audio_music_pause(1);
    else if (what == 5) audio_music_pause(0);
    else if (what == 3) { audio_music_fade(53267 * 156 / 60); mus_cur = -1; }   /* as the game's own fade: 13 steps x 12 frames = 2.6 s */
    else if (what == 1) {                            /* a stop: faded too (user 2026-12-16, GIV Wind 10F: the top floor's stop at
                                                        0x1C1A cut the MP3 off before the boss tune). Paused (quitting from the
                                                        pause menu): at once, as the fade would wait for the pause to end */
        if (audio_music_paused()) music_mp3_stop(); else { audio_music_fade(53267 * 156 / 60); mus_cur = -1; }
    }
    else if (what == 6) audio_music_duck(1);         /* 0x1F6BC: the Quest CAMP opens (0x102C6), the Orb question (0x16A32) */
    else if (what == 7) audio_music_duck(0);         /* 0x1F6C6: back to full (0x10474, 0x16D5E) */
}
static void attract_clear(M68K *c)
{
    if (g2at && !mods_online && !extract_music_active && rd32(c->a[7]) == 0x022912 && !rd8(0xFFE795) && !(c->d[1] & 6)) {
        uint32_t keep[14], d1 = 0; int i;
        for (i = 0; i < 8; i++) keep[i] = c->d[i];
        for (i = 0; i < 6; i++) keep[8 + i] = c->a[i];             /* never A6/A7 (see CLAUDE.md) */
        uint32_t sr = c->sr;
        g4_move_sr(c, (uint16_t)c->d[4]);              /* G4 masked interrupts at 0x22902 (old SR in d4): the
                                                           frames need its vblank (pads, Start flag, sound) */
        g2at_rewind(); g2at_showing = 1;
        if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld attract: Gauntlet II screens start\n", cur_frame);
        music_mp3(MUS_G2_ATTRACT);
        while (g2at_step()) {
            JSR(c, 0x0FD030, 0x020496);                             /* one frame: the host shows our picture */
            JSR(c, 0x0FD030, 0x023628);                             /* the buttons, as G4's own wait loop */
            d1 = c->d[1] & 6;
            if (rd8(0xFFE795) || d1) break;
        }
        g2at_showing = 0;
        if (mus_cur == MUS_G2_ATTRACT) music_mp3_stop();
        g4_move_sr(c, (uint16_t)sr);
        for (i = 0; i < 8; i++) c->d[i] = keep[i];
        for (i = 0; i < 6; i++) c->a[i] = keep[8 + i];
        c->d[1] = (c->d[1] & ~0xFFu) | d1;
    }
    orig_attract_clear(c);
}
/* Deeper Dungeons (the Atari mazes) plays without Gauntlet II's sound effects; GAUNTLET III (the NES quest,
   which also sets level_set_g3) has them. The narration plays in both (user 2026-11-27). Game state only
   (lockstep-safe). */
static int g2_sounds_off(void) { return level_set_g3 && !mods_quest_nes(); }
static void g2_say(int phrase)                         /* queue one phrase (after what is playing) */
{
    const uint8_t *e; uint32_t off, len;
    if (!g2_voice || phrase < 0 || phrase >= g2_voice_n || rd8(0xFFE820)) return;   /* ($FFE820: the attract demo, which
                                                          Gauntlet 4 keeps silent -- user 2026-12-06 */
    e = g2_voice + 8 + 8 * phrase;
    off = (uint32_t)e[0] << 24 | (uint32_t)e[1] << 16 | (uint32_t)e[2] << 8 | e[3];
    len = (uint32_t)e[4] << 24 | (uint32_t)e[5] << 16 | (uint32_t)e[6] << 8 | e[7];
    if ((long)off + (long)len > g2_voice_size) return;
    audio_voice_queue((const int8_t *)(g2_voice + off), len, (uint32_t)g2_voice_rate);
    if (getenv("G4VOICELOG")) fprintf(stderr, "f%ld narration: phrase %d (%u samples)\n", cur_frame, phrase, len);
}
/* The Gauntlet II sound effects (g2_sfx.bin, made by the launcher from the player's gauntlet2.zip:
   g2sfx.cpp runs the arcade sound board): effect n = sound-test number n. rate_pct 100 = as recorded. */
static uint8_t *g2_fxdata; static long g2_fxsize; static int g2_fxn, g2_fxrate;
static void g2_fx_load(const char *path)
{
    FILE *f = fopen(path, "rb"); long n;
    if (!f) return;
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    g2_fxdata = (uint8_t *)malloc((size_t)n);
    if (!g2_fxdata || fread(g2_fxdata, 1, (size_t)n, f) != (size_t)n || n < 8 || memcmp(g2_fxdata, "G2FX", 4)) { free(g2_fxdata); g2_fxdata = NULL; fclose(f); return; }
    fclose(f);
    g2_fxsize = n; g2_fxn = g2_fxdata[4] << 8 | g2_fxdata[5]; g2_fxrate = g2_fxdata[6] << 8 | g2_fxdata[7];
    fprintf(stderr, "sound effects: %d Gauntlet II effects from %s\n", g2_fxn, path);
}
static void g2_fx_cut(int n, int rate_pct, int frames)  /* frames > 0: play at most that long */
{
    const uint8_t *e; uint32_t off, len;
    if (g2_sounds_off() || !g2_fxdata || n <= 0 || n >= g2_fxn || rd8(0xFFE820)) return;   /* (not in the attract demo:
                                                          Gauntlet 4 plays it silent, $FFE820 -- user 2026-12-06: "the
                                                          Gauntlet II intro is spamming and overlapping") */
    e = g2_fxdata + 8 + 8 * n;
    off = (uint32_t)e[0] << 24 | (uint32_t)e[1] << 16 | (uint32_t)e[2] << 8 | e[3];
    len = (uint32_t)e[4] << 24 | (uint32_t)e[5] << 16 | (uint32_t)e[6] << 8 | e[7];
    if (!len || (long)off + 2L * len > g2_fxsize) return;
    if (frames > 0 && (uint32_t)frames * (uint32_t)g2_fxrate / 60u < len) len = (uint32_t)frames * (uint32_t)g2_fxrate / 60u;
    if ((n == 43 || n == 44 || n == 58) && rate_pct == 100) {   /* (58 too: user 2026-12-07) */      /* moving walls / a reflected shot: each copy that overlaps one
                                                           still playing at another pitch (user 2026-12-07: "originally had
                                                           different pitches when played concurrent"; the steps are a guess) */
        static const int step[4] = {100, 119, 89, 133};
        rate_pct = step[audio_sfx_count((const int16_t *)(g2_fxdata + off)) & 3];
    }
    audio_sfx_play((const int16_t *)(g2_fxdata + off), len, (uint32_t)(g2_fxrate * rate_pct / 100));
    if (getenv("G4VOICELOG")) fprintf(stderr, "effect %d (%d%%)\n", n, rate_pct);
}
static void g2_fx_pitch(int n, int rate_pct) { g2_fx_cut(n, rate_pct, 0); }
static void g2_fx(int n) { g2_fx_pitch(n, 100); }
static void g2_fx_stop(int n)                          /* stop effect n wherever it plays */
{
    const uint8_t *e;
    if (!g2_fxdata || n <= 0 || n >= g2_fxn) return;
    e = g2_fxdata + 8 + 8 * n;
    audio_sfx_stop_clip((const int16_t *)(g2_fxdata + ((uint32_t)e[0] << 24 | (uint32_t)e[1] << 16 | (uint32_t)e[2] << 8 | e[3])));
}
/* Shooting poison (arcade 0x4B8B0 / main loop 0x40EB0): effect 55 (an 8 s recording) loops while the monsters
   are slowed, 56 sounds 30 frames before the end, then 57 stops it. Sound only (host side). */
static int slow_timer;
static void slow_sound_tick(void)
{
    static int on; static long at;
    if (slow_timer > 30) {
        if (!on || cur_frame - at >= 480 || cur_frame < at) { g2_fx_stop(55); g2_fx(55); on = 1; at = cur_frame; }
    } else if (slow_timer == 30 && on == 1) { g2_fx_stop(55); g2_fx(56); on = 2; }
    else if (slow_timer <= 0 && on) { g2_fx_stop(55); g2_fx_stop(56); on = 0; }
}
/* A lobber throws (arcade 0x41A14: effect 73). Gauntlet 4's thrown rocks are projectile slots $FFA834 (0x1C each)
   with +2 = 4 (sorcerers' fireballs: 0, silent in the arcade too); a slot that was free last frame = a new throw. */
static void rock_sound_tick(void)
{
    static uint8_t was[8]; int k, n = 0;
    for (k = 0; k < 8; k++) {
        uint32_t s = 0xFFA834 + 0x1Cu * (uint32_t)k;
        uint8_t now = rd8(s) && rd16(s + 2) == 4;
        if (now && !was[k]) n++;
        was[k] = now;
    }
    if (n && !level_set_g3) { g2_fx(73); if (getenv("G4VOICELOG")) fprintf(stderr, "f%ld lobber throws\n", cur_frame); }
}
static void g2_say_hero(int slot)                      /* "Red Warrior", "Blue Elf", ... */
{
    extern int16_t g4_hero_class_tab[4];
    int k = g4_hero_class_tab[slot & 3] >= 0 ? g4_hero_class_tab[slot & 3] & 3 : slot & 3;
    g2_say(163 + 4 * (slot & 3) + k);
}

int mods_load_g2(const char *path)
{
    FILE *f = fopen(path, "rb"); long n;
    if (!f) { fprintf(stderr, "level set: cannot open %s\n", path); return 0; }
    n = (long)fread(g4_mem + G2_BASE, 1, 0x80000, f);
    fclose(f);
    if (n < 72 || memcmp(g4_mem + G2_BASE, "G4L2", 4)) { fprintf(stderr, "level set: %s is not a G4L2 file\n", path); return 0; }
    g2_count = rd16(G2_BASE + 4); g2_end = G2_BASE + (uint32_t)n;
    g2_versions = rd16(G2_BASE + 6) >= 2 ? 4 : 1;         /* version 2: four mirror versions per maze */
    lset[0].end = g2_end; lset[0].count = g2_count; lset[0].versions = g2_versions;
    fprintf(stderr, "level set: %d Gauntlet II mazes from %s\n", g2_count, path);
    {   /* Gauntlet II pictures (g2_sprites.py), next to the level file: optional */
        char sp[1024]; const char *slash = strrchr(path, '/'), *bs = strrchr(path, '\\');
        int dir = (int)((bs && (!slash || bs > slash) ? bs : slash) ? ((bs && (!slash || bs > slash) ? bs : slash) - path + 1) : 0);
        snprintf(sp, sizeof sp, "%.*sg2_sprites.bin", dir, path);
        g2_sprites_load(sp);
        snprintf(sp, sizeof sp, "%.*sg2_speech.bin", dir, path);
        g2_voice_load(sp);
        snprintf(sp, sizeof sp, "%.*sg2_sfx.bin", dir, path);
        g2_fx_load(sp);
        snprintf(sp, sizeof sp, "%.*sg2_attract.bin", dir, path);
        g2at_load(sp);
        snprintf(music_dir, sizeof music_dir, "%.*s", dir, path);
    }
    return 1;
}
uint32_t mods_g2_size(void) { return lset[0].end ? lset[0].end - lset[0].base : 0; }
uint32_t mods_g3_size(void) { return lset[1].end ? lset[1].end - lset[1].base : 0; }
uint32_t mods_nes_size(void) { return lset[2].end ? lset[2].end - lset[2].base : 0; }
/* GAUNTLET III, the NES quest (user, 2026-11-27): nes_levels.bin (g2levels.cpp data_nes_levels: the NES rooms in
   the Labyrinths' stage order, one version each) at 0x280000. */
int mods_load_nes(const char *path)
{
    FILE *f = fopen(path, "rb"); long n; uint32_t b = lset[2].base;
    if (!f) return 0;
    n = (long)fread(g4_mem + b, 1, 0x80000, f);
    fclose(f);
    if (n < 72 || memcmp(g4_mem + b, "G4L2", 4)) { fprintf(stderr, "level set: %s is not a G4L2 file\n", path); lset[2].count = 0; return 0; }
    lset[2].count = rd16(b + 4); lset[2].end = b + (uint32_t)n; lset[2].versions = 1; lset[2].normal = lset[2].count;
    fprintf(stderr, "level set: %d GAUNTLET III (NES) stages from %s\n", lset[2].count, path);
    return 1;
}
/* The NES Gauntlet's music (user 2026-11-29: "throw them into the Battle Mode BGM shuffle"): nes_music.bin
   (nesmusic.cpp, made by the launcher from the player's own NES and Gauntlet 4 ROMs) at NES_MUSIC_AT. Song k plays
   as track NES_TRACK0 + k through Gauntlet 4's own music driver (nes_song_start), so it sounds the same online
   (the file is part of the ROM check there, like the level files). */
static int nesm_count; static uint32_t nesm_hdr[8], nesm_ch[8][10]; static uint8_t nesm_id[8]; static uint32_t nesm_size;
uint32_t mods_nes_music_size(void) { return nesm_size; }
int mods_load_nes_music(const char *path)
{
    FILE *f = fopen(path, "rb"); long n; int k, e;
    if (!f) return 0;
    n = (long)fread(g4_mem + NES_MUSIC_AT, 1, NES_MUSIC_MAX, f);
    fclose(f);
    if (n < 16 || memcmp(g4_mem + NES_MUSIC_AT, "NESM\x01", 5) || g4_mem[NES_MUSIC_AT + 5] > 8 || n < 16 + 56 * g4_mem[NES_MUSIC_AT + 5]) {
        fprintf(stderr, "music: %s is not an NES music file\n", path); memset(g4_mem + NES_MUSIC_AT, 0, (size_t)(n > 0 ? n : 0)); return 0; }
    nesm_count = g4_mem[NES_MUSIC_AT + 5]; nesm_size = (uint32_t)n;
    for (k = 0; k < nesm_count; k++) {
        uint32_t ent = NES_MUSIC_AT + 16 + 56u * (uint32_t)k;
        nesm_id[k] = rd8(ent); nesm_hdr[k] = NES_MUSIC_AT + rd32(ent + 4);
        for (e = 0; e < 10; e++) nesm_ch[k][e] = NES_MUSIC_AT + rd32(ent + 8 + 4u * (uint32_t)e);
    }
    fprintf(stderr, "music: %d NES Gauntlet tunes from %s\n", nesm_count, path);
    return 1;
}
/* GAUNTLET III (user, 2026-11-22): gauntlet3_levels.bin (g2levels.cpp data_g3_levels: the Atari 8-bit
   Gauntlet's Deeper Dungeons disk plus the Atari's own mazes) in the same format, at 0x300000. Played
   like Gauntlet (the Gauntlet II extras stay off) plus poisoned food; header byte 6 = the number of
   ordinary mazes (the rest are treasure rooms). */
void mods_use_g3(void) { if (lset[1].count) use_set(1); }
int mods_load_g3(const char *path)
{
    FILE *f = fopen(path, "rb"); long n; uint32_t b = lset[1].base;
    if (!f) return 0;
    n = (long)fread(g4_mem + b, 1, 0x80000, f);
    fclose(f);
    if (n < 72 || memcmp(g4_mem + b, "G4L2", 4)) { fprintf(stderr, "level set: %s is not a G4L2 file\n", path); lset[1].count = 0; return 0; }
    lset[1].count = rd16(b + 4); lset[1].end = b + (uint32_t)n; lset[1].versions = (rd8(b + 7) >= 2) ? 4 : 1;
    lset[1].normal = rd8(b + 6);
    if (lset[1].normal < 8 || lset[1].normal > lset[1].count) lset[1].normal = lset[1].count;
    fprintf(stderr, "level set: %d GAUNTLET III mazes (%d treasure rooms) from %s\n", lset[1].count, lset[1].count - lset[1].normal, path);
    {   int k, nrec = lset[1].count * lset[1].versions;   /* floor styles 10-15 (older files: maze % 16) point past Gauntlet
                                                           4's floor table (0-9) -- leftover tiles (user 2026-12-01: "DD 111 /
                                                           DD 112 floor tiles garbled under arcade colours"): -> style % 10,
                                                           as g2levels.cpp now writes them */
        for (k = 0; k < nrec; k++) {
            uint32_t r = b + rd32(b + 72 + 4u * (uint32_t)k);
            if (r + 14 > lset[1].end || rd8(r) != 'g' || rd8(r + 1) != '3') continue;
            if ((rd8(r + 8) >> 4) >= 10) wr8(r + 8, (uint8_t)((((rd8(r + 8) >> 4) % 10) << 4) | (rd8(r + 8) & 15)));
        }
    }
    return 1;
}

#define HUB_COPY 0x2F8000u                             /* GAUNTLET III's re-skinned hub record (level_ptr) */
#define BOSS_COPY 0x2F6000u                            /* a boss floor's record, re-skinned (0x1000 bytes) */
static int is_g2_record(uint32_t rec) { return level_set_g2 && rec >= G2_BASE && rec < g2_end; }

static void (*orig_level_ptr)(M68K *);
static int g2_active;                    /* the current level is a Gauntlet II maze (not a treasure room) */
static int shop_g2_active(void) { return g2_active; }
static long hero_frame = -100;            /* last frame a hero's routine (0x5C0A) ran */
static long play_frame = -100;           /* last frame the game ran its play logic (0x3D9A tick) */
static int in_talk_loop;
extern long pause_end_frame;
extern int in_pause_loop;                /* g4host.cpp: the pause loop is running */
/* Gauntlet II's maze order (Arcade): from the exit 0x52DB2 and the step routine 0x52ECA. Mazes
   1-5 in turn; then each level moves on 1 maze, plus a skip (0-7, $90400E) once past maze 5; maze 6's
   slot is the "continue" maze ($904010: where the last game ended, if it got past level 6);
   past maze 102 it wraps to maze 6, and each time the order comes round to that slot the skip grows.
   The exit to 6 leads to the continue maze. (Mazes 103-115 are not in the order -- 104 is the
   legend -- and 116/117 are Gauntlet II's treasure rooms.) Tracked from Gauntlet 4's level counter. */
/* treasure rooms (Gauntlet II): the level's secret-trick goal, per-hero counters, the trick timer,
   the room, the bonus multiplier -- see the section "Treasure rooms" */
static int tr_goal;                                  /* this maze's goal (0 none) */
#define SECRET_ODDS 64                                  /* a maze's secret trick counts 1 time in this many */
#define SECRET_SHOP_POINTS 250000000LL                  /* shop points for completing a secret room (user 2026-12-12) */
static int tc_food_shot[4], tc_wall_shot[4], tc_transport[4], tc_inv[4], tc_keypot[4], tc_food[4], tc_treasure[4];
static int trick_hero = -1, trick_timer;             /* a touch-trick performed: exit within the time */
static int room_pending = -1;                        /* the hero who earned a room (-1 none) */
static int in_room, room_goal, room_timer, room_started, room_open, room_done, room_treas[4], room_walls, room_transports;
/* room_kind: 1 a secret room (mazes 116/117, earned by a secret trick), 2 a treasure room (mazes
   105-115, every 3-5 levels from level 9-11 on, see troom_tick). Treasure rooms (Gauntlet II
   0x44E92): when the countdown $904B80 runs out, the level is room $904018 (0x68-0x72,
   from 105); then $904018 += step + 1 (step $904016, 0-3), wrapping round past 115, and the step
   grows each time it comes back to 105. 20/24/25/26 s by players (0x57358, 0x44F2C), the maze's
   own exits; out in time: 100 x coins x treasures (0x4D578, confirmed on the user's 2017 stream),
   else "NO BONUS !!". Secret rooms: 5,000 x coins each (0x4D748, by elimination). */
/* Gauntlet II narration traced in the arcade program (2026-12-04; sound test N -> clip as in G2_SOUND_TEST.txt) */
static long g2_hint_said = -100;                         /* frame a hint box spoke (the shot-food / -potion lines wait) */
static int food_run[4];                                  /* $904AF6: foods eaten in a row by one player */
static unsigned g2_rnd(unsigned n, unsigned salt)        /* game state only (lockstep) */
{
    return (unsigned)(rd16(0xFFE7E8) ^ (uint16_t)(cur_frame * 7) ^ (uint16_t)(salt * 0x9E37u)) % n;
}
static int room_kind, room_maze, troom_count = -1;
static int mult[4] = {1, 1, 1, 1}; static uint32_t last_score[4];
static void trick_performed(int p, long frame);
static int tc_hit[4], pushes_left = 2;       /* secret tricks 9 and 0x0F (see exit_goal_met) */
static int dragon_intro_done;            /* see dragon_tick */
/* Magic only STUNS super sorcerers (arcade legend), but Gauntlet 4's magic kills every monster in
   view: the ones alive when the magic starts are noted, and any it killed come back in the same
   square two frames later as a sorcerer still counted super, unable to fire for 300 frames. */
static int magic_saved_n, magic_saved_cell[48], magic_saved_k[48]; static long magic_frame = -1;
/* Poison (Gauntlet II 0x441A8): from level 3, at a maze's start, 24 in 64 times one extra item on a
   free square -- a magic potion or (half the time) poison, the skull flask 0x25ED. Touching it:
   -50 health (0x51C3E), "POISONED: YOU ARE DIZZY": disoriented 10-20 s (user) -- Gauntlet 4's
   CONFUSE TILE effect; eating ordinary food cures it at once (user). Shooting it: monsters slowed for 600 frames (0x4B8B0, "SHOOTING POISON SLOWS
   MONSTERS"; here they move every other frame). Carried by a Gauntlet 4 food cell (0x22). */
static uint32_t poison_obj; static int poison_cell = -1, dizzy[4], item_pending;   /* (slow_timer: above) */
static struct { uint32_t obj; int cell; } g3_poison[64]; static int n_g3_poison, g3_poison_pending;   /* GAUNTLET III */
static int poison_gone(void);
static void tr_level_reset(void);
static void set_cell(M68K *c, int cell, int code);
static int g2o_idx, g2o_last_count, g2o_skip, g2o_continue = 5, g2o_exit6;
static void g2_order_step(void)
{
    int steps = 1 + (g2o_idx >= 5 ? g2o_skip : 0);
    while (steps-- > 0) {
        g2o_idx++;
        if (g2o_idx == 5) g2o_idx = g2o_continue;
        if (g2o_idx > 101) g2o_idx = 5;
    }
    if (g2o_idx == 5) g2o_skip = (g2o_skip + 1) & 7;
}
/* The treasure-room countdown at a level change (Gauntlet II, traced 2026-11-22): rooms only after
   level 6 (0x44DCA, secret rooms too). At the START of level 6 (also after an exit to 6) the
   countdown $904B80 = 3 + random(3) (0x438E4); at the end of each normal maze from level 6 on it
   goes down by one (0x4A760: the next level number $904B52 > 6, not in a treasure/secret room;
   an exit to 6 makes $904B52 = 6, so it does not count); a level after 6 that starts with it at 0
   is a treasure room (0x44E92) and it restarts at 3 + random(3). First room: level 9, 10 or 11.
   The port's level number is Gauntlet 4's counter; after an exit to 6 the arcade's would be 6.
   Returns 1 (so it can sit in the secret-room test); sets troom_due. G4TROOM=n (test aid): the
   countdown starts at n at level 1 and rooms may come from level 2. */
static int troom_due;
static int hpot_count, hpot_due;                                   /* $904B7E: levels until the next hidden potion (see hidden_potion) */
static int troom_tick(int count)
{
    int lvl = g2o_exit6 ? 6 : count, from = getenv("G4TROOM") ? 1 : 6;
    if (!in_room && lvl > from && troom_count > 0) troom_count--;   /* the maze just finished */
    if (!in_room && lvl > 6 && hpot_count > 0) hpot_count--;        /* (the hidden potion's too: 0x4A76C) */
    if (lvl == 6 && from == 6) troom_count = 3 + rd16(0xFFE7E8) % 3;
    if (lvl > from && troom_count < 0) troom_count = 3 + rd16(0xFFE7E8) % 3;   /* started past level 6 */
    troom_due = lvl > from && troom_count == 0;
    if (lvl <= from) room_pending = -1;                  /* no secret room before level 7 either */
    return 1;
}
static int g2_music_room = -1;                         /* G2 levels: the room kind the music is for */
static int g2_order_maze(int count)                       /* maze number (1-based) for this level */
{
    if (count <= 1 || count < g2o_last_count) {           /* a new game */
        int q; for (q = 0; q < 4; q++) { mult[q] = 1; last_score[q] = 0; }
        in_room = 0; room_pending = -1; room_kind = 0;
        dragon_intro_done = 0;
        g2_music_room = -1;                               /* set again by the game's level-1 music */
        troom_count = getenv("G4TROOM") ? atoi(getenv("G4TROOM")) : -1;   /* set at level 6 (troom_tick) */
        troom_due = 0; hpot_count = 0;
        if (g2o_last_count >= 6) g2o_continue = g2o_idx;  /* where the last game ended */
        g2o_idx = count == 8 ? 7 : 0;                     /* "start on level 8" keeps maze 8 */
        g2o_exit6 = 0;
    } else if (count == g2o_last_count && in_room) {     /* asked again for the same level */
        return room_maze;
    } else if (count > g2o_last_count && troom_tick(count) && room_pending >= 0) {   /* a secret room, then on as before */
        room_goal = 0x50 + rd16(0xFFE7E8) % 14;
        in_room = 1; room_kind = 1; room_pending = -1;
        room_maze = room_goal >= 0x57 ? 117 : 116;
        g2o_last_count = count;
        fprintf(stderr, "level %d -> secret room (maze %d)\n", count, room_maze);
        snprintf(map_label, sizeof map_label, "GII %d S", room_maze);
        return room_maze;
    } else if (count > g2o_last_count && troom_due) {     /* a treasure room, then on as before */
        troom_due = 0;
        troom_count = 3 + rd16(0xFFE7E8) % 3;
        in_room = 1; room_kind = 2; room_goal = 0;
        room_maze = troom_next + 1;
        troom_next += troom_step + 1;
        if (troom_next > 0x72) {
            troom_next = 0x68 + (troom_next - 0x72) - 1;
            if (troom_next == 0x68) troom_step = (troom_step + 1) & 3;
        }
        g2o_last_count = count;
        fprintf(stderr, "level %d -> treasure room (maze %d; next in %d levels)\n", count, room_maze, troom_count);
        snprintf(map_label, sizeof map_label, "GII %d T", room_maze);
        return room_maze;
    } else if (count > g2o_last_count) {
        in_room = 0; room_kind = 0;
        if (g2o_exit6) { g2o_idx = g2o_continue; g2o_exit6 = 0; }
        else { int d; for (d = g2o_last_count; d < count; d++) g2_order_step(); }
    }
    g2o_last_count = count;
    fprintf(stderr, "level %d -> Gauntlet II maze %d (skip %d, continue %d)\n", count, g2o_idx + 1, g2o_skip, g2o_continue + 1);
    snprintf(map_label, sizeof map_label, "GII %d", g2o_idx + 1);
    return g2o_idx + 1;
}

static int g2_level_features(void);
static uint8_t g2_cell[1024], g2_aux[1024], g2_mark[6]; static int g2_wall_style, g2_floor_style; static long floor_frame; static uint16_t floor_cram[3];   /* the floor colours (CRAM 0x35-0x37) when the floor was set up */   /* style | wall colour set << 4 (row-0 marker 34) */
static uint32_t g2_cell_rec;
/* GAUNTLET III's maze order (the Atari program, $1245/$11FB): levels 1-7 play mazes 1-7; from level 8
   the others in a shuffled order ($0700, $1483), and a treasure room (a random one of the last mazes)
   when the countdown $12A6 (6 at the start; 4-7 after each room, counted down once per level from
   level 8) is 0: the first on level 14. Shuffled from the game's own random number (online: the same
   everywhere). */
static int g3_perm[256], g3_pos, g3_last, g3_cur, g3_count_down, g3_troom;
static int g3_order_maze(int count)
{
    int normal = lset[1].normal, n = lset[1].count, i;
    if (count == g3_last && g3_last) return g3_cur;    /* asked again for the same level */
    if (count <= 1 || count < g3_last || !g3_last) {      /* a new game */
        uint32_t s = (uint32_t)rd16(0xFFE7E8) * 2654435761u + rd16(0xFFE7E4) + 1;
        for (i = 0; i < normal - 7 && i < 256; i++) g3_perm[i] = 8 + i;
        for (i = normal - 8; i > 0; i--) { int j, t; s = s * 1103515245u + 12345u; j = (int)((s >> 16) % (uint32_t)(i + 1)); t = g3_perm[i]; g3_perm[i] = g3_perm[j]; g3_perm[j] = t; }
        g3_pos = 0; g3_count_down = 6; g3_last = 0; g2_music_room = -1;
        if (getenv("G4TROOM")) g3_count_down = atoi(getenv("G4TROOM"));   /* test aid */
    }
    if (count == g3_last) return g3_cur;                  /* asked again for the same level */
    g3_last = count; g3_troom = 0;
    if (count == 1 && getenv("G4G3MAZE")) g3_cur = atoi(getenv("G4G3MAZE"));   /* test aid: level 1 plays that maze */
    else if (count <= 7 && !getenv("G4TROOM")) g3_cur = count;   /* (levels 1-7: mazes 1-7 -- the test aid's "else" had
                                                           sent them to the shuffle; user 2026-12-10 saw it via the demo) */
    else {
        if (g3_count_down <= 0 && n > normal) {
            g3_count_down = 4 + rd16(0xFFE7E8) % 4;
            g3_cur = normal + 1 + rd16(0xFFE7E8) % (n - normal); g3_troom = 1;
        } else g3_cur = normal > 7 ? g3_perm[g3_pos++ % (normal - 7)] : count;
        g3_count_down--;
    }
    in_room = g3_troom; room_kind = g3_troom ? 2 : 0; room_goal = 0;   /* the Atari's treasure room rules: room_tick */
    fprintf(stderr, "level %d -> GAUNTLET III maze %d%s\n", count, g3_cur, g3_troom ? " (treasure room)" : "");
    snprintf(map_label, sizeof map_label, "DD %d%s", g3_cur, g3_troom ? " T" : "");
    return g3_cur;
}
/* FULL RANDOMIZER (Arcade, user 2026-11-29): Gauntlet, Gauntlet II and Deeper Dungeons in one shuffle. Levels 1-7
   are mazes 1-7 of one of the three (picked at random); from level 8 every other ordinary maze of all three, shuffled
   (Gauntlet 8-114 -- Gauntlet 4's own arcade pick, 0x17ABC -- Gauntlet II 8-102 -- its order's mazes -- and Deeper
   Dungeons 8..normal), each once before any again. Treasure rooms as Deeper Dungeons (first on level 14, then every
   4-7 levels), a random one of both games' (Gauntlet II 105-115, Deeper Dungeons normal+1..count); a Gauntlet II
   secret room still follows a Gauntlet II secret trick. Each maze plays by its own game's rules: level_set_g2/g3 and
   the level file (use_set) are switched here at each level start. All from the game's random numbers (online: the
   same everywhere). Returns the maze in its own set; *set = 0 Gauntlet, 1 Gauntlet II, 2 Deeper Dungeons. */
#define MIX_G1_LAST 114
static int mix_perm[400], mix_n, mix_pos, mix_cur, mix_cur_set, mix_intro, mix_count_down;
static int mix_order_maze(int count, int *set)
{
    int i;
    if (count == mix_last && mix_last) { *set = mix_cur_set; return mix_cur; }   /* asked again for the same level */
    if (count <= 1 || count < mix_last || !mix_last) {    /* a new game */
        uint32_t s = (uint32_t)rd16(0xFFE7E8) * 2654435761u + rd16(0xFFE7E4) + 7;
        int q, normal = lset[1].normal;
        for (q = 0; q < 4; q++) { mult[q] = 1; last_score[q] = 0; }
        in_room = 0; room_pending = -1; room_kind = 0; dragon_intro_done = 0; g2_music_room = -1;
        troom_count = -1; troom_due = 0; g2o_exit6 = 0; memset(food_run, 0, sizeof food_run);
        if (mods_online || net_active) { troom_next = 0x68; troom_step = 0; }   /* (online: the same on every computer) */
        mix_n = 0;
        for (i = 8; i <= MIX_G1_LAST; i++) mix_perm[mix_n++] = 0 << 8 | i;
        for (i = 8; i <= 102 && i <= lset[0].count; i++) mix_perm[mix_n++] = 1 << 8 | i;
        for (i = 8; i <= normal && mix_n < 400; i++) mix_perm[mix_n++] = 2 << 8 | i;
        for (i = mix_n - 1; i > 0; i--) { int j, t; s = s * 1103515245u + 12345u; j = (int)((s >> 16) % (uint32_t)(i + 1)); t = mix_perm[i]; mix_perm[i] = mix_perm[j]; mix_perm[j] = t; }
        s = s * 1103515245u + 12345u; mix_intro = (int)((s >> 16) % 3u);
        if (getenv("G4MIXINTRO")) mix_intro = atoi(getenv("G4MIXINTRO")) % 3;   /* test aid */
        mix_pos = 0; mix_count_down = getenv("G4TROOM") ? atoi(getenv("G4TROOM")) : 6; mix_last = 0;
    }
    if (count == mix_last) { *set = mix_cur_set; return mix_cur; }   /* asked again for the same level */
    mix_last = count; g2o_exit6 = 0;
    if (count <= 7 && !getenv("G4TROOM")) { mix_cur_set = mix_intro; mix_cur = count; in_room = 0; room_kind = 0; }
    else if (room_pending >= 0) {                         /* a Gauntlet II secret room (earned by a secret trick) */
        room_goal = 0x50 + rd16(0xFFE7E8) % 14;
        in_room = 1; room_kind = 1; room_pending = -1;
        mix_cur_set = 1; mix_cur = room_goal >= 0x57 ? 117 : 116; room_maze = mix_cur;
    } else {
        int n2 = lset[0].count >= 115 ? 11 : 0, n3 = lset[1].count - lset[1].normal;
        if (mix_count_down <= 0 && n2 + n3 > 0) {         /* a treasure room of either game */
            uint32_t h = ((uint32_t)rd16(0xFFE7E4) * 2654435761u ^ (uint32_t)rd16(0xFFE7E8) * 40503u ^ (uint32_t)count * 97u) >> 8;
            int k = (int)(h % (uint32_t)(n2 + n3));
            mix_count_down = 4 + (int)((h >> 12) % 4u);
            if (k < n2) { mix_cur_set = 1; mix_cur = 105 + k; } else { mix_cur_set = 2; mix_cur = lset[1].normal + 1 + (k - n2); }
            in_room = 1; room_kind = 2; room_goal = 0; room_maze = mix_cur;
        } else {
            int e = mix_perm[mix_pos++ % (mix_n ? mix_n : 1)];
            mix_cur_set = e >> 8; mix_cur = e & 0xFF; in_room = 0; room_kind = 0;
        }
        mix_count_down--;
    }
    if (count == 1 && getenv("G4MIXMAZE")) {             /* test aid: G4MIXMAZE=set,maze for level 1 */
        const char *e = getenv("G4MIXMAZE"); mix_cur_set = atoi(e) % 3; if (strchr(e, ',')) mix_cur = atoi(strchr(e, ',') + 1); }
    fprintf(stderr, "level %d -> FULL RANDOMIZER: %s maze %d%s\n", count,
        mix_cur_set == 0 ? "Gauntlet" : mix_cur_set == 1 ? "Gauntlet II" : "Deeper Dungeons", mix_cur, room_kind == 2 ? " (treasure room)" : room_kind == 1 ? " (secret room)" : "");
    snprintf(map_label, sizeof map_label, "%s %d%s", mix_cur_set == 0 ? "G1" : mix_cur_set == 1 ? "GII" : "DD", mix_cur, room_kind == 2 ? " T" : room_kind == 1 ? " S" : "");
    *set = mix_cur_set;
    return mix_cur;
}
/* Random rules (Gauntlet II 0x436FE). Keyed to the level number L (Gauntlet II $904004: +1 per
   exit) in mazes 6-102: r = L mod 400; r 104-200 wrap-around, 201-297 one random rule, 298-399
   both (no wrap in a maze with rule bit 0x04). Mazes 105-115: r = L mod 160; 41-80 wrap, 81-120
   "players can go off screen", 121-159 both. The random rule is table 0x57012[random(13)]:
   none, off screen (0x80; with bit 0x04 it becomes 0x02), shots stun others (0x01), shots hurt
   others (0x02), fake exits (0x40), and 8 rules with no message (0x10000-0x400000, 0x1000000).
   The 7 bits 0x10000 << k are FAST MONSTERS (0x40EFA: each picks the movement step of one kind
   of monster, 0x100 instead of 0x80 -- twice as fast; read by kind at 0x4126A). TRACED 2026-12-04: the
   list is on the stack after 3 fixed 0x80 entries are pushed, then bits 6..0; 0x4126A reads entry
   ((playfield code & 0xFC) - 0x48) / 4 = Gauntlet II maze code - 0x12: bit 0 ghost (12), 1 grunt (13),
   2 demon (14), 3 lobber (15), 4 sorcerer (16), 5 code 17 (only one cell each in secret rooms 116/117;
   converted to a grunt here -> no effect), 6 Death (18); acid (19), super sorcerer (1A), IT (1B) are
   never fast. Here
   that kind's Gauntlet 4 routine runs twice a frame (monster_step). Off screen 0x80: Gauntlet 4's own
   per-maze free-camera flag (record byte 7 bit 6), see level_ptr. 0x1000000 (it only patches the
   list's top bytes) acts as no rule. Test aids: G4RULELEVEL=L, G4RULEPICK=0..12. */
static uint32_t random_rule(int maze, int level, int no_wrap)
{
    static const uint32_t table[13] = {0, 0x80, 0x01, 0x02, 0x40, 0x1000000, 0x10000, 0x20000, 0x40000,
                                       0x80000, 0x100000, 0x200000, 0x400000};
    const char *fl = getenv("G4RULELEVEL"), *fp = getenv("G4RULEPICK");
    uint32_t pick, out = 0; int r;
    if (fl) level = atoi(fl);
    pick = table[fp ? atoi(fp) % 13 : (int)(((rd16(0xFFE7E4) >> 7) ^ (unsigned)level) % 13)];
    if (no_wrap && pick == 0x80) pick = 0x02;
    if (maze >= 6 && maze <= 102) {
        r = level % 400;
        if (r > 297) out = pick | (no_wrap ? 0 : 0x30);
        else if (r > 200) out = pick;
        else if (r > 103 && !no_wrap) out = 0x30;
    } else if (maze >= 105 && maze <= 115) {
        r = level % 160;
        out = r > 120 ? 0xB0 : r > 80 ? 0x80 : r > 40 ? 0x30 : 0;
    }
    out &= 0x01 | 0x02 | 0x40 | 0x30 | 0x80 | 0x7F0000; /* the ones the port has (0x1000000 -- no visible
                                                          effect found -- is dropped) */
    rnd_msg = (out & 0x01) ? "PLAYER SHOTS STUN OTHERS" : (out & 0x02) ? "PLAYER SHOTS HURT OTHERS" :
              (out & 0x40) ? "THERE ARE FAKE EXITS" : (out & 0x80) ? "PLAYERS CAN GO OFF SCREEN" : NULL;
    if (getenv("G4MODDEBUG")) fprintf(stderr, "maze %d level %d: random rule %X%s\n", maze, level, out, (out & 0x7F0000) ? " (fast monsters)" : "");
    return out;
}
static void g2_music_level(M68K *c, int kind);
static int zoom_tier_f(void);
/* HORDE MODE's panel (user 2026-12-15: "make the Horde side panel match Battle's"): Battle's panel shows ROUND n where Arcade's
   shows LEVEL n (0x25C0 prints list 0x24C2A[mode] / Japanese 0x24C8E[mode] at a level start: Arcade 0x24C9E, Battle 0x24CE4 --
   op 0 text (palette, column, row, string), op 4 number (palette, column, row, digits, 1, word), ops 0x14/0x18 the big text and
   number on the level's intro screen). Horde gets the same layout with WAVE n (horde_wave_w, a word in our data area) and
   "HORDE: n" (the arena) on the intro screen; the logo is Battle's GAUNTLET 4 (mods_logo_kind). Mode 0's entries are pointed
   at our list only while Horde plays. */
static uint32_t horde_list, horde_num, horde_wave_w, horde_arena_w, horde_keep[2];
static void horde_panel(int on)
{
    if (!horde_list) {
        uint32_t wave = put_string("WAVE "), big = put_string("HORDE:"), blank = 0x025A9D;
        horde_wave_w = put_long(0); horde_arena_w = put_long(0);
        horde_keep[0] = rd32(0x024C2A); horde_keep[1] = rd32(0x024C8E);
        horde_list = put_long(0x00000002); put_long(0x001B0004); put_long(blank);
        put_long(0x00000002); put_long(0x001D0004); put_long(wave);
        horde_num = put_long(0x00040002); put_long(0x00230004); put_long(0x00030001); put_long(horde_wave_w);
        put_long(0xFFFF0000);                            /* (the number alone: reprinted when a wave starts) */
        put_long(0x00140002); put_long(0x00040009); put_long(big);
        put_long(0x00180002); put_long(0x00100009); put_long(0x00030001); put_long(horde_arena_w);
        put_long(0xFFFF0000);
        {   /* the list goes on past the number record: horde_list's copy of it without the end mark */
            uint32_t a = horde_list, b = here, k;
            horde_list = b;
            for (k = 0; k < 10 * 4; k += 4) put_long(rd32(a + k));   /* blank, WAVE, number (10 longs) */
            for (k = 11 * 4; k < 19 * 4; k += 4) put_long(rd32(a + k));   /* big text, big number, end */
        }
    }
    wr16(horde_wave_w, (uint16_t)horde_wave); wr16(horde_arena_w, (uint16_t)(horde_arena + 1));
    wr32(0x024C2A, on ? horde_list : horde_keep[0]); wr32(0x024C8E, on ? horde_list : horde_keep[1]);
}
static void horde_panel_wave(M68K *c)                    /* a new wave: the panel's number again */
{
    wr16(horde_wave_w, (uint16_t)horde_wave);
    c->a[7] -= 4; wr32(c->a[7], horde_num); JSR(c, 0x0FD020, 0x01CCFA); c->a[7] += 4;
}
static void level_ptr(M68K *c)                           /* 0x40D8 */
{
    play_frame = -10000;                                 /* a new level: its screen comes first */
    uint16_t lv, mode = rd16(0xFFE838);
    if (getenv("G4LEVELCOUNT") && rd16(0xFFE760) < atoi(getenv("G4LEVELCOUNT")))   /* test aid: start at level N */
        wr16(0xFFE760, (uint16_t)atoi(getenv("G4LEVELCOUNT")));
    lv = rd16(0xFFE758);
    if (rd8(0xFFE820)) { level_set_g2 = level_set_g3 = level_mix = level_my = 0; horde_on = 0; }   /* the attract demo ($FFE820, set at 0x22BA2) plays
                                                           Gauntlet 4's own maze (user 2026-12-10: after a Deeper Dungeons game
                                                           the demo showed its level 1); SELECT GAME chooses the set again */
    orig_level_ptr(c);
    uint32_t mix_orig_rec = rd32(0xFFE75C);
    if (level_mix && mode == 0 && !rd8(0xFFE799)) {     /* FULL RANDOMIZER: this maze's game and rules */
        int set; lv = (uint16_t)mix_order_maze(rd16(0xFFE760), &set);
        level_set_g2 = set >= 1; level_set_g3 = set == 2;
        if (set) use_set(set == 2 ? 1 : 0);
        else wr32(0xFFE75C, rd32(0x025BC4 + 4u * (uint32_t)(lv - 1)) + rd32(0x004316));   /* Gauntlet 4's arcade maze lv */
        g2_music_level(c, room_kind);                    /* treasure / secret rooms: Gauntlet 4's Treasure Room music */
        if (getenv("G4MIXLOG")) fprintf(stderr, "mix: FFE758 %d FFE790 %02X orig rec %06X; table BC4[%d] %06X DC4 %06X\n", rd16(0xFFE758), rd8(0xFFE790), mix_orig_rec,
            rd16(0xFFE758), rd32(0x025BC4 + 4u * (uint32_t)(rd16(0xFFE758) - 1)) + rd32(0x004316), rd32(0x025DC4 + 4u * (uint32_t)(rd16(0xFFE758) - 1)) + rd32(0x004316));
    }
    else if (level_my && g2_count && mode == 0 && !rd8(0xFFE799)) {   /* MY MAZES: in order, then round again */
        lv = (uint16_t)((rd16(0xFFE760) - 1) % g2_count + 1); in_room = 0; room_kind = 0;
        if (my_test >= 1 && my_test <= g2_count) lv = (uint16_t)my_test;   /* (the editor's test play: that maze) */
        if (ed_mode) ed_enter = 1;                       /* (the editor opens as the level starts) */
        fprintf(stderr, "level %d -> MY MAZES maze %d\n", rd16(0xFFE760), lv);
        snprintf(map_label, sizeof map_label, "MY %d", lv);
        g2_music_level(c, 0);
    }
    else if (level_set_g3 && g2_count && mode == 0 && !rd8(0xFFE799)) { lv = (uint16_t)g3_order_maze(rd16(0xFFE760)); g2_music_level(c, room_kind); }
    else if (level_set_g2 && g2_count && mode == 0 && !rd8(0xFFE799)) { lv = (uint16_t)g2_order_maze(rd16(0xFFE760)); g2_music_level(c, room_kind); }
    else { fprintf(stderr, "level %d -> Gauntlet 4 %s maze %d (record %06X)\n", rd16(0xFFE760), mode == 0 ? "Arcade" : mode == 1 ? "Quest" : mode == 2 ? "Battle" : "Record", lv, rd32(0xFFE75C));
           snprintf(map_label, sizeof map_label, "G4 %c%d", "AQBR"[mode & 3], lv); }
                                                         /* (always, as the other sets' lines: a player's report can name
                                                            the map from the log) */
    if (horde_over) horde_unforce();                     /* (the game is over: the score page's backdrop) */
    if (horde_on && horde_over) horde_on = 0;            /* (user 2026-12-15: after the game over, G4's SCORE PER COIN page loads
                                                           a maze as its backdrop -- that was the Horde arena -- and Start stayed
                                                           blocked by coin_start's "a fallen hero stays out" on the title) */
    if (mode == 2 && getenv("G4BATTLEARENA"))            /* test aid: Battle plays that arena (0-12) */
        wr32(0xFFE75C, rd32(0x025FC4 + 4u * (uint32_t)(atoi(getenv("G4BATTLEARENA")) % 13)) + rd32(0x0042AA));
    horde_panel(horde_on && mode == 0);
    if (horde_on && mode == 0) {                         /* HORDE MODE: the game's Battle arena (0x40D8's table for 0x81-0x8D) */
        wr32(0xFFE75C, rd32(0x025FC4 + 4u * (uint32_t)horde_arena) + rd32(0x0042AA));
        in_room = 0; room_kind = 0;
        fprintf(stderr, "f%ld level %d -> HORDE MODE arena %d (record %06X)\n", cur_frame, rd16(0xFFE760), 0x81 + horde_arena, rd32(0xFFE75C));
        snprintf(map_label, sizeof map_label, "HORDE %d", horde_arena + 1);
    }
    {   const char *ls = getenv("G4G2LIST");                /* test aid: level n plays the n-th maze of a list */
        if (ls && !in_room) {                                   /* (G4G2LIST=7,14,18: then round again) */
            int m[128], n = 0;
            while (*ls && n < 128) { m[n++] = atoi(ls); while (*ls && *ls != ',') ls++; if (*ls) ls++; }
            if (n) lv = (uint16_t)m[(rd16(0xFFE760) + n - 1) % n];
        }
    }
    {   const char *sh = getenv("G4G2SHIFT");               /* test aid: level n plays maze n + shift */
        if (sh && !in_room) lv = (uint16_t)(lv + atoi(sh)); }
    if (getenv("G4G1MAZE") && mode == 0 && !in_room && !level_set_g2) {   /* test aid: G4G1MAZE=93 plays Gauntlet maze 93
                                                           (Gauntlet 4's arcade table, as the FULL RANDOMIZER's Gauntlet) */
        lv = (uint16_t)atoi(getenv("G4G1MAZE"));
        wr32(0xFFE75C, rd32(0x025BC4 + 4u * (uint32_t)(lv - 1)) + rd32(0x004316));
    }
    if (mods_quest_nes() && nq_lab >= 0 && rd16(0xFFE842) == 0 && lset[2].count) {   /* GAUNTLET III: a NES room */
        int k = nq_record(nq_lab, nq_stage);
        if (k >= 0 && k < g2_count) {
            wr32(0xFFE75C, G2_BASE + rd32(G2_BASE + 72 + 4u * (uint32_t)k));
            if (getenv("G4WALLPAT")) {                     /* test aid: G4WALLPAT=n forces the stage's wall style (byte 8 low) */
                uint32_t r = rd32(0xFFE75C); wr8(r + 8, (uint8_t)((rd8(r + 8) & 0xF0) | (atoi(getenv("G4WALLPAT")) & 15))); }
            g2_mirror = 0; g2_cell_rec = 0; g2_level_features(); rnd_rule = 0;
            fprintf(stderr, "level %d -> GAUNTLET III (NES) %s stage %d = file entry %d\n", rd16(0xFFE760), nq_labs[nq_lab].name, nq_labs[nq_lab].first + nq_stage, k);
            snprintf(map_label, sizeof map_label, "GIII %d", nq_labs[nq_lab].first + nq_stage);   /* (the MAP LABEL: not "G4 Q") */
        }
    }
    if (mods_quest_nes() && rd16(0xFFE842) == 1) {      /* GAUNTLET III's Quest Hub, re-skinned (user 2026-11-27:
                                                           wall type 0 colour 15, floor type 2 colour 7 in the Gauntlet II
                                                           numbers of the Labyrinth plans = record byte 8 floor/wall
                                                           pattern 0x20, byte 9 COL_FLOOR[7] 6 / COL_WALL[15] 10 = 0x6A):
                                                           a copy of Gauntlet 4's hub record at HUB_COPY with those bytes */
        uint32_t src = rd32(0xFFE75C);
        if (src != HUB_COPY) {
            memcpy(g4_mem + HUB_COPY, g4_mem + src, 0x1000);
            if (getenv("G4MODDEBUG")) fprintf(stderr, "GAUNTLET III hub: record %06X (look %02X %02X) re-skinned\n", src, rd8(src + 8), rd8(src + 9));
            wr8(HUB_COPY + 8, 0x20); wr8(HUB_COPY + 9, 0x6A);
            wr32(0xFFE75C, HUB_COPY);
        }
    }
    if (nq_boss_now()) {                                 /* a boss floor in the plan's wall/floor style (Gauntlet II
                                                           numbers, converted as g2levels.cpp header() does) */
        static const int col_floor[16] = {0, 1, 0, 2, 3, 4, 5, 6, 7, 8, 9, 4, 8, 13, 14, 15};
        static const int col_wall[16] = {0, 1, 2, 7, 4, 5, 6, 7, 1, 9, 15, 14, 12, 13, 14, 10};
        const nq_stage_t *st = &nq_labs[nq_lab].stage[nq_stage];
        uint32_t src = rd32(0xFFE75C);
        if (src != BOSS_COPY && src < 0x100000) {
            int wp = st->wall > 4 ? 0 : st->wall;
            memcpy(g4_mem + BOSS_COPY, g4_mem + src, 0x1000);
            wr8(BOSS_COPY + 8, (uint8_t)((st->floor & 15) << 4 | wp));
            wr8(BOSS_COPY + 9, (uint8_t)(col_floor[st->floor_col & 15] << 4 | col_wall[st->wall_col & 15]));
            if (getenv("G4MODDEBUG")) fprintf(stderr, "GAUNTLET III boss floor: record %06X look %02X %02X -> %02X %02X\n", src, rd8(src + 8), rd8(src + 9), rd8(BOSS_COPY + 8), rd8(BOSS_COPY + 9));
            wr32(0xFFE75C, BOSS_COPY);
        }
    }
    if (level_set_g2 && g2_count && (mode == 0 || mode == 3) && !rd8(0xFFE799) && lv >= 1 && lv <= g2_count) {
        /* Gauntlet II mirrors every maze at random each time it is played (0x436FE): one of the four
           versions in the level file, picked once per level from the game's own random number (the
           same on every machine online). G4MIRROR=0..3 forces one (test aid). */
        static int last_count = -1, last_lv = -1, version, fresh;
        static uint32_t patched; static uint8_t patched_opts;
        uint32_t rec;
        if (rd16(0xFFE760) != last_count || lv != last_lv) {
            const char *fm = getenv("G4MIRROR");
            last_count = rd16(0xFFE760); last_lv = lv; fresh = 1;
            if (getenv("G4FRESHLOG")) fprintf(stderr, "f%ld new maze: count %d lv %d (from %06X)\n", cur_frame, last_count, lv, (unsigned)rd32(c->a[7]));   /* test aid */
            version = fm ? atoi(fm) & 3 : (int)((rd16(0xFFE7E4) >> 4) & 3);
        }
        if (in_room && room_kind == 1 && !level_set_g3) version = 0;   /* the secret rooms (GII 116/117): as the arcade
                                                           shows them, never flipped (user 2026-12-12, screenshots) */
        rec = G2_BASE + rd32(G2_BASE + 72 + 4u * (uint32_t)((lv - 1) * g2_versions + (g2_versions > 1 ? version : 0)));
        wr32(0xFFE75C, rec);
        g2_mirror = g2_versions > 1 ? version : 0;
        if (fresh) {
            fresh = 0;
            if (patched) { wr8(patched + 7, patched_opts); patched = 0; }   /* undo the last random wrap */
            rnd_rule = 0;                                    /* (fixed 2026-12-05: the reset below used the last maze's rule,
                                                               and this maze's came after it -- fake exits never appeared) */
            g2_cell_rec = 0; g2_level_features();            /* this maze's extras (rule markers), fresh */
            rnd_rule = level_set_g3 || level_my ? 0 : random_rule(lv, last_count, g2_cell[11] == 33);   /* (MY MAZES: only the maze's own rules) */
            rule_apply();
            if (!level_set_g3 && (!in_room || room_kind == 1) && (mods_no_music || audio_vol_music == 0))
                g2_fx(in_room ? 59 : 66);                /* the arcade's maze-start tune (0x48148; ordinary mazes) or the
                                                            secret-room tune (59, 0x4818A), in place of the music when it
                                                            is off (user 2026-12-05); treasure rooms: none, as the arcade */
            if ((rnd_rule & 0x30) && zoom_tier_f() >= 512 * 1000 / 224
                && !(mods_online ? (net_upg[0][SB_ULT] >> 4) & 1 : host_screen_wrap())) {   /* (launcher option Screen wrap
                                                          keeps them; online the host's) */   /* SEE ENTIRE MAP owned: no wrap from a
                                                          random rule (user 2026-12-02: "unless the map requires it, the
                                                          map shouldn't screen-wrap"); mazes that wrap by themselves
                                                          (record byte 7) still do. The owned zoom is game state (online:
                                                          the host's), so every copy agrees. */
                if (getenv("G4MODDEBUG")) fprintf(stderr, "random wrap dropped (whole-map zoom)\n");
                rnd_rule &= ~0x30u;
            }
            if (rnd_rule & 0xB0) {                       /* wrap: record byte 7 bits 2/3; off screen: bit 6 =
                                                              Gauntlet 4's own free camera ($FFE7B5, set from it at
                                                              0x243E): the camera follows the group and nothing holds
                                                              a hero on screen (0x3F2C, 0x5D68...) -- as the arcade's
                                                              rule 0x80, which skips its own screen-edge checks */
                patched = rec; patched_opts = rd8(rec + 7);
                wr8(rec + 7, (uint8_t)(patched_opts | ((rnd_rule & 0x30) ? 0x0C : 0) | ((rnd_rule & 0x80) ? 0x40 : 0)));
            }
        }
    }
}

static int g2_level_features(void);
/* (g2_cell is defined above, with g2_aux) */
/* Invisible walls (Gauntlet II rules 0x800000 "ALL WALLS ARE INVISIBLE", mazes 6, 23, 101, and
   0x80000000 "TRAP WALLS ARE INVISIBLE", mazes 94, 97, 101, 115). Gauntlet II simply does not draw
   them (0x5EB2E, 0x5F048) nor their shadows (0x5E96C); they still block. Here the wall drawer
   0x19660 runs as usual (records, collision) and then the cell's four tiles are drawn as floor
   (as 0x19B7A does); the floor and wall drawers see hidden neighbours as floor, so no shadow or
   wall joint gives them away. */
static int inv_rule;                                   /* 1 all walls, 2 trap walls (cycling ones too) */
static int dragon_walls;                               /* the dragon's 2x2 block is solid wall 09 (dragon_place):
                                                          drawn as floor under its picture (user 2026-12-02: GII 14
                                                          "represented by wall tiles", GII 17/18 dark box behind it) */
static int wall_hidden(int cell)
{
    int k = rd8(0xFFE246 + (uint32_t)cell);
    if (!(inv_rule || dragon_walls) || !level_set_g2 || !is_g2_record(rd32(0xFFE75C))) return 0;
    if (dragon_walls && k == 0x09 && g2_cell[cell] == 25) return 1;
    if (!inv_rule) return 0;
    if (inv_rule & 1) return k >= 0x09 && k < 0x13;
    return (k >= 0x0A && k <= 0x0C) || (k == 0x09 && g2_cell[cell] >= 10 && g2_cell[cell] <= 12);
}
static int hide_neighbours(int x, int y, int *cells, uint8_t *keep)   /* map them as floor for a moment */
{
    int dx, dy, n = 0;
    for (dy = -1; dy <= 1; dy++) for (dx = -1; dx <= 1; dx++) {
        int cell = ((y + dy) & 31) * 32 + ((x + dx) & 31);
        if ((dx || dy) && wall_hidden(cell)) { cells[n] = cell; keep[n] = rd8(0xFFE246 + (uint32_t)cell); wr8(0xFFE246 + (uint32_t)cell, 0); n++; }
    }
    return n;
}
static void (*orig_floor_draw)(M68K *), (*orig_wall_draw)(M68K *);
static void floor_draw(M68K *c)                        /* 0x19B7A(d6 x, d7 y) */
{
    int cells[8], n, i; uint8_t keep[8];
    if (!level_set_g2 || !g2_level_features() || !(inv_rule || dragon_walls)) { orig_floor_draw(c); return; }
    n = hide_neighbours((int)(c->d[6] & 31), (int)(c->d[7] & 31), cells, keep);
    orig_floor_draw(c);
    for (i = 0; i < n; i++) wr8(0xFFE246 + (uint32_t)cells[i], keep[i]);
}
static void wall_draw(M68K *c)                         /* 0x19660(d6 x, d7 y): walls 09-12 */
{
    int x = (int)(c->d[6] & 31), y = (int)(c->d[7] & 31), cells[8], n, i, k, shade = 0; uint8_t keep[8];
    M68K save;
    if (!level_set_g2 || !g2_level_features() || !(inv_rule || dragon_walls)) { orig_wall_draw(c); return; }
    n = hide_neighbours(x, y, cells, keep);
    orig_wall_draw(c);
    if (wall_hidden(y * 32 + x)) {                    /* draw floor over it, as 0x19B7A does */
        static const int nb[3][3] = {{-1, 0, 0x08}, {-1, 1, 0x10}, {0, 1, 0x20}};   /* its frame -$A, -$6, -$B */
        for (i = 0; i < 3; i++) {
            int kk = rd8(0xFFE246 + (uint32_t)(((y + nb[i][1]) & 31) * 32 + ((x + nb[i][0]) & 31)));
            if (kk >= 0x09 && kk < 0x13) shade |= nb[i][2];
        }
        save = *c;
        c->d[4] = (uint32_t)shade; c->d[0] = 0;
        JSR(c, 0x019BBC, 0x019D42);                    /* the floor variant (random in Arcade/Record) */
        shade = (int)(c->d[4] & 0xFFFF);
        for (k = 0; k < 4; k++) {
            c->d[6] = (uint32_t)(2 * x + (k & 1)); c->d[7] = (uint32_t)(2 * y + (k >> 1)); c->d[1] = 3;
            c->d[0] = (uint32_t)((rd16(0x019C42 + (uint32_t)shade + 2u * (uint32_t)k) + 0x34) & 0xFFFF);
            JSR(c, 0x019BD4, 0x01DFB6);
        }
        save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save;
    }
    for (i = 0; i < n; i++) wr8(0xFFE246 + (uint32_t)cells[i], keep[i]);
}
static void (*orig_map_remap)(M68K *);
static void map_remap(M68K *c)                           /* 0x19340: cells at A4 through a table */
{
    uint32_t i, a = c->a[4];
    if (!is_g2_record(rd32(0xFFE75C))) { orig_map_remap(c); return; }
    for (i = 0; i < 0x400; i++) wr8(a + i, rd8(G2_BASE + 8 + rd8(a + i)));
    for (i = 32; i < 0x400; i++) if (g2_cell[i] == 18 && rd8(a + i) == 0x04) wr8(a + i, 0x06);   /* exit to 6: the
                                                       "EXIT TO 8" tile; the overlay turns its 8 into a 6 */
    if (g2_level_features()) {                           /* Gauntlet II maze rules on traps (0x439B0, 0x43BA0) */
        int r = rd16(0xFFE7E8), shift = g2_mark[2] == 17 ? r % 3 : 0, g = (r / 3) % 3, open = 0;
        if (shift)                                      /* rule 0x08: trap n opens group (n + shift) mod 3 */
            for (i = 0; i < 0x400; i++) {
                int t = rd8(a + i);
                if (t >= 0x14 && t <= 0x16) wr8(a + i, (uint8_t)(0x14 + (t - 0x14 + shift) % 3));
            }
        if (g2_mark[0] == 13) open |= 1 << g;            /* rule 0x1000: one group starts open */
        if (g2_mark[1] == 16) { int h = (r / 9) % 3; open |= 1 << h | 1 << (h + 1) % 3; }   /* 0x2000: two */
        for (i = 0; i < 0x400; i++) {
            int t = rd8(a + i);
            if ((t >= 0x0A && t <= 0x0C && open >> (t - 0x0A) & 1) || (t >= 0x14 && t <= 0x16 && open >> (t - 0x14) & 1))
                wr8(a + i, 0x00);
        }
        if (getenv("G4MODDEBUG")) fprintf(stderr, "maze rules: trap shift %d, open groups mask %d\n", shift, open);
    }
}

/* ------------------------------------------------------------------ Gauntlet II features run by the host */
/* Stun tiles and force fields: Gauntlet 4 has neither. The level file lists them per maze
   (version 1 "extras": 1 stun tile, 2 force-field post -- itself a wall in the map -- 3/4 cells
   of a horizontal/vertical beam). The cells are floor in Gauntlet 4's map; the host checks the
   players after each VBlank (pads read, logic not yet run) and draws the features itself.
   From Gauntlet II's code: a stun tile freezes the player for 120/45/120/60 frames (Warrior,
   Valkyrie, Wizard, Elf; 0x51304); a live beam costs 2/2/6/4 health (0x4AA84) with a 16-frame
   flash between hits; posts pair across open floor (0x53398). Approximated: the beams' on/off
   cycle (1 s each), re-stunning only after stepping off. Only game state is used, so every
   online copy does the same. */
                                         /* g2_cell: current maze, feature per cell (0 none) */
/* (g2_cell_rec: defined above -- the record they belong to) */
static int stun_timer[4], ff_timer[4], on_stun[4];
/* amulets (Gauntlet II pickups 0x517BA-0x518CE): timers in frames, or for the rest of the level */
static int invuln[4], repulse[4], reflect[4], transport[4], super_shots[4];
static const int repulse_frames[4] = {908, 1208, 608, 908};
static const char *hero_name_tab[4] = {"WARRIOR", "VALKYRIE", "WIZARD", "ELF"};
static const char *hero_name_of(int slot)              /* player slot -> the hero chosen there (user 2026-12-02:
                                                          the Red Elf became IT and the banner said WARRIOR) */
{
    extern int16_t g4_hero_class_tab[4];
    return hero_name_tab[g4_hero_class_tab[slot & 3] >= 0 ? g4_hero_class_tab[slot & 3] & 3 : slot & 3];
}
/* (banner, banner_until: declared at the top) */
static int g2_give_pending;              /* test aid G4G2GIVE=5..9: player 1 gets that amulet once alive */
static long cycle_frame = -1;              /* last cycling step (cur_frame: declared at the top) */
static int cycle_timer, cycle_phase, random_timer;
static void tp_crowd_aid(void);
static int teleport_to[4]; static void push_off(int cell);   /* (GAUNTLET III transporters, below) */
/* acid puddles: pixel position, direction of travel (0 none), touch cool-down per hero */
static struct { int x, y, dx, dy, stun; } acid[64];   /* stun: frames left frozen by magic */
static int n_acid, acid_cool[4];
/* IT: objects chasing the heroes; it_player = the hero who is IT (-1 none) */
static struct { int x, y, dx, dy, stun; } it_obj[16];   /* stun: frames left, frozen by a shot */
static int n_it, it_player = -1, it_cool;
/* the thief / mugger: state 0 not yet, 1 hunting, 2 fleeing with loot, 3 gone */
static struct { int state, x, y, dx, dy, target, loot, mugger, timer; long play; } thief;
static int shot_flying[4];
static int drop_item;

/* exits (Gauntlet II rules 0x8000/0x4000/0x40): the exit spots, which is real, the move timer */
static short exit_pos[256]; static int n_exits, exit_real = -1, exit_timer, exits_done, exit_moves, fake_cool;
#define DRAGON_HITS 10                                  /* head hits to slay it: the arcade's is 9 (0x5418E), the port
                                                           had assumed 20; user 2026-12-05: 14, then 10 (with the arcade's
                                                           "only while it breathes" rule, dragon_hit) */
/* the dragon: bottom-left cell of its 2x2 block (-1 none), head hits left, breath cool-down */
static struct { int cell, hp, cool, placed, breath; uint32_t fb; int fb_x0, fb_y0; } dragon;   /* fb: its fireball's slot */
static int dragon_pic = 1, dragon_awake, dragon_aim, dragon_face;   /* the dragon's look (see dragon_look); face 0 W 1 E 2 S 3 N */
static int dragon_state, dragon_count, dragon_pat, dragon_step, dragon_turn, dragon_turn_to, dragon_stun;   /* see dragon_tick */                    /* (cell << 8 | code): an item for the game to place (needs its context) */
/* super sorcerers: the sorcerer objects (type 0x10) that started on marked cells, and a cool-down */
#define TINT_DX 0
#define TINT_DY 0
static uint32_t super_sorc[48]; static int super_cool[48], n_super, super_found;               /* the hero's shot has flown (super-shot counting) */               /* pending lone-transporter move: cell + 1 */     /* Gauntlet II $90401A / $90401C */
static const int stun_frames[4] = {120, 45, 120, 60}, ff_damage[4] = {2, 2, 6, 4};

static int g2_level_features(void)
{
    uint32_t rec = rd32(0xFFE75C); int k, n, i;
    if (!is_g2_record(rec) || rd8(G2_BASE + 7) < 1) return 0;
    if (rec == g2_cell_rec) return 1;
    {   static int listed;                                 /* test aid: G4G2MARKS lists the mazes' row-0 markers once */
        if (getenv("G4G2MARKS") && !listed++)
            for (k = 0; k < g2_count * g2_versions; k++) {
                uint32_t ex = G2_BASE + rd32(G2_BASE + 72 + 4u * (uint32_t)(g2_count * g2_versions + k));
                for (i = 0; i < rd16(ex); i++) if ((rd16(ex + 2 + 4u * (uint32_t)i) & 0x3FF) < 6)
                    fprintf(stderr, "maze record %d: marker %d at cell %d\n", k, rd8(ex + 4 + 4u * (uint32_t)i), rd16(ex + 2 + 4u * (uint32_t)i) & 0x3FF);
            } }
    memset(g2_cell, 0, sizeof g2_cell); memset(g2_aux, 0, sizeof g2_aux); g2_cell_rec = rec;
    for (k = 0; k < g2_count * g2_versions; k++)
        if (G2_BASE + rd32(G2_BASE + 72 + 4u * (uint32_t)k) == rec) {
            uint32_t ex = G2_BASE + rd32(G2_BASE + 72 + 4u * (uint32_t)(g2_count * g2_versions + k));
            n = rd16(ex);
            for (i = 0; i < n; i++) {
                g2_cell[rd16(ex + 2 + 4u * (uint32_t)i) & 0x3FF] = rd8(ex + 4 + 4u * (uint32_t)i);
                g2_aux[rd16(ex + 2 + 4u * (uint32_t)i) & 0x3FF] = rd8(ex + 5 + 4u * (uint32_t)i);
            }
            break;
        }
    memcpy(g2_mark, g2_cell, sizeof g2_mark); memset(g2_cell, 0, sizeof g2_mark);   /* row-0 cells 0-5: the trap and exit
                                                           rule markers (13 16 17 26 27 28), read during play -- kept apart:
                                                           marker 26 is also the poison's feature number, so a cider jug was
                                                           drawn in the top wall (user 2026-12-02/04, GII 95 screenshot) */
    inv_rule = (g2_cell[9] == 31 ? 1 : 0) | (g2_cell[10] == 32 ? 2 : 0); g2_cell[9] = g2_cell[10] = 0;
    if (ed_on) inv_rule = 0;                             /* (MAZE EDITOR: hidden walls shown while editing; TEST PLAY hides them) */
    g2_wall_style = g2_cell[12] == 34 ? 0x100 | g2_aux[12] : 0; g2_cell[12] = 0; g2_aux[12] = 0;   /* Gauntlet II wall style (+ colour << 4;
                                                           0x100 = present: since 2026-12-04 every maze, styles 0-5 too) */
    g2_floor_style = g2_cell[13] == 35 ? 0x100 | g2_aux[13] : 0; g2_cell[13] = 0; g2_aux[13] = 0;   /* floor style (+ colour << 4) */
    n_super = 0; super_found = 0;                         /* found on the first frame of play */
    memset(&thief, 0, sizeof thief);
    dragon.cell = -1; dragon.placed = 0; dragon_walls = 0;
    n_exits = 0; exit_real = -1; exits_done = 0; exit_moves = 0;
    tr_level_reset();
    n_acid = 0; memset(acid_cool, 0, sizeof acid_cool);
    n_it = 0; it_player = -1; it_cool = 0;
    for (i = 32; i < 1024; i++)
        if (g2_cell[i] == 21) {
            if (n_it < 16) { it_obj[n_it].x = (i & 31) * 16; it_obj[n_it].y = (i >> 5) * 16; it_obj[n_it].dx = it_obj[n_it].dy = 0; it_obj[n_it].stun = 0; n_it++; }
            g2_cell[i] = 0;
        }
    for (i = 32; i < 1024; i++)
        if (g2_cell[i] == 20) {
            if (n_acid < 64) { acid[n_acid].x = (i & 31) * 16; acid[n_acid].y = (i >> 5) * 16; acid[n_acid].dx = acid[n_acid].dy = 0; acid[n_acid].stun = 0; n_acid++; }
            g2_cell[i] = 0;
        }
    memset(stun_timer, 0, sizeof stun_timer); memset(ff_timer, 0, sizeof ff_timer); memset(on_stun, 0, sizeof on_stun);
    memset(reflect, 0, sizeof reflect); memset(transport, 0, sizeof transport);   /* these last one level */
    memset(super_shots, 0, sizeof super_shots); memset(shot_flying, 0, sizeof shot_flying);   /* so do super
                                         shots (user; G2 clears $905F68 at 0x48318) -- and IT (it_player) */
    cycle_timer = cycle_phase = 0; random_timer = 119;
    g2_give_pending = getenv("G4G2GIVE") != NULL;       /* test aid: see mods_after_vblank */
    return 1;
}

static long mods_overlay_calls, mods_overlay_hits;       /* debug (G4MODDEBUG) */
/* force-field beams (user's 2017 arcade footage): green, off, red, off -- about half a second each;
   lit beams fill their squares with crackling speckles, unlit ones are dark with faint dots */
static int beams_on(long frame) { return (frame / 30) % 2 == 0; }
static int beams_red(long frame) { return (frame / 60) % 2 == 1; }

/* Acid puddles (Gauntlet II 0x19, "ACID PUDDLES MOVE RANDOMLY"; shots cannot kill them). They
   wander over open floor a pixel a frame, turning at random at each cell. Touching one costs
   60 health and stuns the hero for a quarter of their stun-tile time (user, from the arcade), unless
   invulnerable; the puddle is used up. Randomness from the game's frame counter: the same in
   every online copy. */
#define ACID_DAMAGE 60
static int wrapd(int a, int b) { int d = ((a - b) + 256) & 511; return d - 256; }
static const int acid_stun[4] = {30, 11, 30, 15};     /* stun tile 120/45/120/60 frames, / 4 */
static int acid_free(int cx, int cy)            /* open for puddles and IT: not a wall, door or item
                                                   (user 2026-12-02: they must not pass through items;
                                                   0x14-0x16 trap plates and 1-6 floor tiles/exits stay open) */
{
    int cell = (cy & 31) * 32 + (cx & 31), code;
    if (cell < 32) return 0;
    code = rd8(0xFFE246 + (uint32_t)cell);
    return !((code >= 0x07 && code <= 0x12) || code >= 0x17);
}
/* a monster or item object (collision grid $FFC246; heroes don't count) that a puddle / IT at (x,y) would run
   into by stepping to (nx,ny): overlapping there and closer than now (so one already touching can move away) */
static int acid_bumps(int x, int y, int nx, int ny)
{
    int k, cx = ((nx + 8) >> 4) & 31, cy = ((ny + 8) >> 4) & 31;
    for (k = 0; k < 9; k++) {
        int gx = (cx + k % 3 - 1) & 31, gy = (cy + k / 3 - 1) & 31, ox, oy, dn, dc;
        uint32_t e = rd32(0xFFC246 + 4u * (uint32_t)(gy * 32 + gx)), o = e & 0xFFFFFF;
        if (!e || o < 0xFF0000) continue;
        if (o >= 0xFF0040 && o < 0xFF0040 + 4 * 0x2C4) continue;              /* a hero */
        ox = rd16(o + 2); oy = rd16(o + 4);
        if (abs(wrapd(ox, nx)) >= 16 || abs(wrapd(oy, ny)) >= 16) continue;
        dn = abs(wrapd(ox, nx)) + abs(wrapd(oy, ny)); dc = abs(wrapd(ox, x)) + abs(wrapd(oy, y));
        if (dn < dc) return 1;
    }
    return 0;
}
static void acid_overlap_log(long frame)          /* test aid G4ACIDLOG: puddles / IT deep inside a monster or item */
{
    int i, k, n = 0;
    for (i = 0; i < n_acid + n_it; i++) {
        int x = i < n_acid ? acid[i].x : it_obj[i - n_acid].x, y = i < n_acid ? acid[i].y : it_obj[i - n_acid].y;
        for (k = 0; k < 9; k++) {
            int gx = (((x + 8) >> 4) + k % 3 - 1) & 31, gy = (((y + 8) >> 4) + k / 3 - 1) & 31;
            uint32_t e = rd32(0xFFC246 + 4u * (uint32_t)(gy * 32 + gx)), o = e & 0xFFFFFF;
            if (!e || o < 0xFF0000 || (o >= 0xFF0040 && o < 0xFF0040 + 4 * 0x2C4)) continue;
            if (abs(wrapd(rd16(o + 2), x)) < 10 && abs(wrapd(rd16(o + 4), y)) < 10) {
                n++; fprintf(stderr, "f%ld OVERLAP %s %d (%d,%d) obj %06X type %04X (%d,%d)\n", frame, i < n_acid ? "acid" : "IT",
                             i < n_acid ? i : i - n_acid, x, y, o, rd16(o), rd16(o + 2), rd16(o + 4));
            }
        }
    }
    if (frame % 300 == 0) fprintf(stderr, "f%ld acidlog: %d acid %d IT\n", frame, n_acid, n_it);
}
static void acid_step(long frame)
{
    static const int dir[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    int i, p;
    for (i = 0; i < n_acid; i++) {
        if (acid[i].stun > 0) { acid[i].stun--; continue; }   /* frozen by magic */
        if (!(acid[i].x & 15) && !(acid[i].y & 15)) {         /* on a cell: choose the next one */
            int cx = acid[i].x >> 4, cy = acid[i].y >> 4, k, r = (int)((frame * 7 + i * 13) & 0xFFFF), tries;
            r = r * 1103 + 12345;
            if (!acid[i].dx && !acid[i].dy) k = (r >> 4) & 3;
            else k = ((r >> 4) & 3) == 0 ? (r >> 6) & 3 : -1;   /* mostly keep going, sometimes turn */
            if (k < 0) { for (k = 0; k < 4; k++) if (dir[k][0] == acid[i].dx && dir[k][1] == acid[i].dy) break; }
            for (tries = 0; tries < 4 && (!acid_free(cx + dir[k][0], cy + dir[k][1])
                     || acid_bumps(acid[i].x, acid[i].y, acid[i].x + dir[k][0], acid[i].y + dir[k][1])); tries++) k = (k + 1) & 3;
            if (tries == 4) { acid[i].dx = acid[i].dy = 0; continue; }
            acid[i].dx = dir[k][0]; acid[i].dy = dir[k][1];
        }
        if (acid_bumps(acid[i].x, acid[i].y, acid[i].x + acid[i].dx, acid[i].y + acid[i].dy)) {   /* something moved
                                                                 into its way: back to the square it came from */
            acid[i].dx = -acid[i].dx; acid[i].dy = -acid[i].dy;
            if (acid_bumps(acid[i].x, acid[i].y, acid[i].x + acid[i].dx, acid[i].y + acid[i].dy)) continue;   /* hemmed in: wait */
        }
        acid[i].x = (acid[i].x + acid[i].dx) & 0x1FF; acid[i].y = (acid[i].y + acid[i].dy) & 0x1FF;
    }
    for (p = 0; p < 4; p++) {
        uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p;
        int hp = (int)rd16(pl + 0xB8);
        if (acid_cool[p] > 0) { acid_cool[p]--; continue; }
        if (hp <= 0) continue;
        for (i = 0; i < n_acid; i++) {
            int dx = (((int)rd16(pl + 2) - acid[i].x) + 256) & 511, dy = (((int)rd16(pl + 4) - acid[i].y) + 256) & 511, k;
            dx -= 256; dy -= 256;
            if (dx <= -12 || dx >= 12 || dy <= -12 || dy >= 12) continue;
            if (acid[i].stun > 0) continue;                    /* a frozen puddle does no harm (assumed) */
            if (!invuln[p]) {
                hp -= ACID_DAMAGE; if (hp < 0) hp = 0; wr16(pl + 0xB8, (uint16_t)hp);
                g2_fx(54);                               /* acid (sound test 054) */
                if (stun_timer[p] < acid_stun[p]) stun_timer[p] = acid_stun[p];
            }
            if (tr_goal == 1) trick_performed(p, frame);
            acid[i] = acid[--n_acid];                          /* the puddle is used up */
            (void)k;
            if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld acid: player %d health %d\n", frame, p, hp);
            break;
        }
    }
}

/* IT (Gauntlet II 0x1B, touch 0x4967A: the toucher becomes IT ($9049DC), is held 16 frames, the
   IT object goes; "MONSTERS FOLLOW PLAYER WHO IS IT"). The IT object heads for the nearest hero a
   pixel a frame over open floor. While a hero is IT every monster chases that hero (monster_step).
   With several heroes, IT passes on by touching another (tag) -- confirmed by the user. Lasts until
   the level ends. */
/* Health (+$B8) is UNSIGNED 16-bit (the shop's 50000 tier; the game counts it so): read as int16 it went negative and
   play_tick's "nobody alive" check stopped the zoom in play (user 2026-12-01: zoom only while paused / under a hint) */
static int hero_alive(int p) { return (int)rd16(0xFF0040 + 0x2C4u * (uint32_t)p + 0xB8) > 0; }
static void become_it(int p, long frame)
{
    static const char *msg = "%s IS IT";
    it_player = p; stun_timer[p] = 16;
    g2_fx(53);                                           /* touches IT (sound test 053) */
    snprintf(banner, sizeof banner, msg, hero_name_of(p)); banner_until = frame + 150;
    g2_say_hero(p); g2_say(186);                       /* narration: "... is now IT" */
    if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld player %d is IT\n", frame, p);
}
static short it_dist[1024];
static void it_paths(void)                     /* distances (in cells) from the heroes over open floor */
{
    static short queue[1024];
    int head = 0, tail = 0, p, k;
    for (k = 0; k < 1024; k++) it_dist[k] = 0x7FFF;
    for (p = 0; p < 4; p++) {
        uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p; int cell;
        if (!hero_alive(p)) continue;
        cell = (((rd16(pl + 4) + 8) >> 4) & 31) * 32 + (((rd16(pl + 2) + 8) >> 4) & 31);
        if (it_dist[cell]) { it_dist[cell] = 0; queue[tail++] = (short)cell; }
    }
    while (head < tail) {
        int c = queue[head++], cx = c & 31, cy = c >> 5;
        static const int d4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (k = 0; k < 4; k++) {
            int nx = (cx + d4[k][0]) & 31, ny = (cy + d4[k][1]) & 31, n = ny * 32 + nx;
            if (it_dist[n] != 0x7FFF || !acid_free(nx, ny)) continue;
            it_dist[n] = (short)(it_dist[c] + 1); queue[tail++] = (short)n;
        }
    }
}
static void it_step(long frame)
{
    static const int dir[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    int i, p, q;
    if (n_it) it_paths();
    for (i = 0; i < n_it; i++) {
        if (it_obj[i].stun > 0) { it_obj[i].stun--; continue; }   /* shot: stunned (arcade legend) */
        if (!(it_obj[i].x & 15) && !(it_obj[i].y & 15)) {     /* on a cell: next step on the shortest
                                                                 path to the nearest hero */
            int cx = it_obj[i].x >> 4, cy = it_obj[i].y >> 4, k, best = -1, bestd = 0x7FFF;
            for (k = 0; k < 4; k++) {
                int nx = (cx + dir[k][0]) & 31, ny = (cy + dir[k][1]) & 31, d = it_dist[ny * 32 + nx];
                if (acid_bumps(it_obj[i].x, it_obj[i].y, it_obj[i].x + dir[k][0], it_obj[i].y + dir[k][1])) continue;
                if (d < bestd) { bestd = d; best = k; }
            }
            if (best < 0 || bestd == 0x7FFF) {                /* no way to a hero: wander */
                int r = (int)((frame * 7 + i * 29) & 0xFFFF) * 1103 + 12345, tries;
                k = (r >> 4) & 3;
                if ((it_obj[i].dx || it_obj[i].dy) && ((r >> 7) & 3)) {
                    for (k = 0; k < 4; k++) if (dir[k][0] == it_obj[i].dx && dir[k][1] == it_obj[i].dy) break;
                }
                for (tries = 0; tries < 4 && (!acid_free(cx + dir[k & 3][0], cy + dir[k & 3][1])
                         || acid_bumps(it_obj[i].x, it_obj[i].y, it_obj[i].x + dir[k & 3][0], it_obj[i].y + dir[k & 3][1])); tries++) k++;
                if (tries == 4) { it_obj[i].dx = it_obj[i].dy = 0; continue; }
                best = k & 3;
            }
            it_obj[i].dx = dir[best][0]; it_obj[i].dy = dir[best][1];
        }
        if (acid_bumps(it_obj[i].x, it_obj[i].y, it_obj[i].x + it_obj[i].dx, it_obj[i].y + it_obj[i].dy)) {
            it_obj[i].dx = -it_obj[i].dx; it_obj[i].dy = -it_obj[i].dy;           /* as the puddles */
            if (acid_bumps(it_obj[i].x, it_obj[i].y, it_obj[i].x + it_obj[i].dx, it_obj[i].y + it_obj[i].dy)) continue;
        }
        it_obj[i].x = (it_obj[i].x + it_obj[i].dx) & 0x1FF; it_obj[i].y = (it_obj[i].y + it_obj[i].dy) & 0x1FF;
    }
    for (p = 0; p < 4; p++) {                                  /* touching an IT object */
        uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p;
        if (!hero_alive(p)) continue;
        for (i = 0; i < n_it; i++)
            if (abs(wrapd(rd16(pl + 2), it_obj[i].x)) < 12 && abs(wrapd(rd16(pl + 4), it_obj[i].y)) < 12) {
                it_obj[i] = it_obj[--n_it]; become_it(p, frame); break;
            }
    }
    if (it_cool > 0) it_cool--;
    else if (it_player >= 0 && hero_alive(it_player)) {         /* tag: IT passes to a hero touched */
        uint32_t a = 0xFF0040 + 0x2C4u * (uint32_t)it_player;
        for (q = 0; q < 4; q++) {
            uint32_t b = 0xFF0040 + 0x2C4u * (uint32_t)q;
            if (q == it_player || !hero_alive(q)) continue;
            if (abs(wrapd(rd16(a + 2), rd16(b + 2))) < 16 && abs(wrapd(rd16(a + 4), rd16(b + 4))) < 16) {
                become_it(q, frame); it_cool = 60; break;
            }
        }
    }
    if (it_player >= 0 && !hero_alive(it_player)) it_player = -1;
    if (getenv("G4MODDEBUG") && frame % 60 == 0)
        for (i = 0; i < n_it; i++) fprintf(stderr, "f%ld IT %d at (%d,%d)+(%d,%d) dir %d,%d\n", frame, i, it_obj[i].x >> 4, it_obj[i].y >> 4, it_obj[i].x & 15, it_obj[i].y & 15, it_obj[i].dx, it_obj[i].dy);
}

/* The thief (Gauntlet II: one roaming figure, $904BA0; 0x4E1FE on contact). From the code: it
   goes for the hero with the most valuable belongings and steals an amulet if one is held, else a
   potion or a key (potions x 3 against keys x 2; 0x4E288); a mugger (flag 0x80) takes 100 health
   instead ("KILL MUGGER TO ..."); "KILL THIEF TO RECOVER STOLEN ITEM", "THIEF ESCAPED".
   Thieves keep coming, one after another, any number per level (user). Assumed (not traced): the
   next comes after 30 s of play, 12+ cells from every hero,
   moves 2 px a frame, flees for 10 s with its loot, dies to one shot (dropping the loot), and is
   a mugger from level 50 on. */
static short thief_dist[1024];
static void bfs_from(short *dist, int only)          /* distances from the living heroes (or one) */
{
    static short queue[1024];
    static const int d4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    int head = 0, tail = 0, p, k;
    for (k = 0; k < 1024; k++) dist[k] = 0x7FFF;
    for (p = 0; p < 4; p++) {
        uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p; int cell;
        if (!hero_alive(p) || (only >= 0 && p != only)) continue;
        cell = (((rd16(pl + 4) + 8) >> 4) & 31) * 32 + (((rd16(pl + 2) + 8) >> 4) & 31);
        if (dist[cell]) { dist[cell] = 0; queue[tail++] = (short)cell; }
    }
    while (head < tail) {
        int c = queue[head++], cx = c & 31, cy = c >> 5;
        for (k = 0; k < 4; k++) {
            int nx = (cx + d4[k][0]) & 31, ny = (cy + d4[k][1]) & 31, n = ny * 32 + nx;
            if (dist[n] != 0x7FFF || !acid_free(nx, ny)) continue;
            dist[n] = (short)(dist[c] + 1); queue[tail++] = (short)n;
        }
    }
}
static int hero_wealth(int p)
{
    uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p;
    int w = 3 * rd16(pl + 0xCE) + 2 * rd16(pl + 0xCC);
    if (invuln[p] || super_shots[p] || reflect[p] || transport[p] || repulse[p]) w += 100;
    return w;
}
static const char *thief_take(int p)                   /* returns what was taken (NULL: nothing) */
{
    uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p;
    int pot = rd16(pl + 0xCE), key = rd16(pl + 0xCC);
    if (invuln[p]) { invuln[p] = 0; thief.loot = 9; return "INVULNERABILITY"; }
    if (super_shots[p]) { super_shots[p] = 0; thief.loot = 8; return "SUPER SHOTS"; }
    if (reflect[p]) { reflect[p] = 0; thief.loot = 6; return "REFLECTING SHOTS"; }
    if (transport[p]) { transport[p] = 0; thief.loot = 7; return "TRANSPORTABILITY"; }
    if (repulse[p]) { repulse[p] = 0; thief.loot = 5; return "REPULSIVENESS"; }
    if (pot && pot * 3 >= key * 2) { wr16(pl + 0xCE, (uint16_t)(pot - 1)); thief.loot = 0x23; return "A POTION"; }
    if (key) { wr16(pl + 0xCC, (uint16_t)(key - 1)); thief.loot = 0x1B; return "A KEY"; }
    thief.loot = 0; return NULL;
}
static void thief_step(long frame)
{
    static const int dir[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    int p, i, step;
    if (thief.state == 0) {                               /* waiting to come */
        if (++thief.play < (getenv("G4THIEFAT") ? atoi(getenv("G4THIEFAT")) : 1800)) return;   /* test aid */
        bfs_from(thief_dist, -1);
        for (i = 0; i < 1024; i++) {                      /* a reachable cell far from everyone */
            int c = (int)((frame * 37 + i * 101) & 1023);
            if (c >= 32 && thief_dist[c] >= 12 && thief_dist[c] < 0x7FFF && rd8(0xFFE246 + (uint32_t)c) == 0 && !rd32(0xFFC246 + 4u * (uint32_t)c)) {
                int best = -1, bw = -1;
                for (p = 0; p < 4; p++) if (hero_alive(p) && hero_wealth(p) > bw) { bw = hero_wealth(p); best = p; }
                thief.state = 1; thief.x = (c & 31) * 16; thief.y = (c >> 5) * 16; thief.dx = thief.dy = 0;
                thief.target = best; thief.mugger = rd16(0xFFE758) >= 50; thief.timer = 0;
                snprintf(banner, sizeof banner, thief.mugger ? "A MUGGER IS ABOUT" : "A THIEF IS ABOUT"); banner_until = frame + 150;
                if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld thief appears at (%d,%d), after player %d\n", frame, c & 31, c >> 5, best);
                return;
            }
        }
        thief.play = 1500;                                /* try again in 5 s */
        return;
    }
    if (thief.state == 3) { thief.state = 0; thief.play = 0; return; }   /* gone: another comes later
                                                                         (any number per level, user) */
    if (thief.state != 1 && thief.state != 2) return;
    if (getenv("G4MODDEBUG") && frame % 60 == 0) fprintf(stderr, "f%ld thief state %d at (%d,%d)+(%d,%d)\n", frame, thief.state, thief.x >> 4, thief.y >> 4, thief.x & 15, thief.y & 15);
    if (thief.state == 1 && (thief.target < 0 || !hero_alive(thief.target))) {
        int bw = -1; thief.target = -1;
        for (p = 0; p < 4; p++) if (hero_alive(p) && hero_wealth(p) > bw) { bw = hero_wealth(p); thief.target = p; }
        if (thief.target < 0) return;
    }
    for (step = 0; step < 2; step++) {                    /* 2 px a frame */
        if (!(thief.x & 15) && !(thief.y & 15)) {
            int cx = thief.x >> 4, cy = thief.y >> 4, k, best = -1, bestd;
            bfs_from(thief_dist, thief.state == 1 ? thief.target : -1);
            bestd = thief.state == 1 ? 0x7FFF : -1;
            for (k = 0; k < 4; k++) {
                int nx = (cx + dir[k][0]) & 31, ny = (cy + dir[k][1]) & 31, d = thief_dist[ny * 32 + nx];
                if (!acid_free(nx, ny) || d == 0x7FFF) continue;
                if (thief.state == 1 ? d < bestd : d > bestd) { bestd = d; best = k; }
            }
            if (best < 0) { thief.dx = thief.dy = 0; break; }
            thief.dx = dir[best][0]; thief.dy = dir[best][1];
        }
        thief.x = (thief.x + thief.dx) & 0x1FF; thief.y = (thief.y + thief.dy) & 0x1FF;
    }
    for (p = 0; p < 4; p++) {                             /* shot by a hero: it dies, the loot drops */
        uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p;
        if (!rd8(pl + 0x69) || (int16_t)rd16(pl + 0x76) < 1) continue;
        if (abs(wrapd(rd16(pl + 0x6C) >> 6, thief.x)) < 12 && abs(wrapd(rd16(pl + 0x6E) >> 6, thief.y)) < 12) {
            int cell = (((thief.y + 8) >> 4) & 31) * 32 + (((thief.x + 8) >> 4) & 31);
            if (thief.state == 2 && thief.loot) {
                if (thief.loot >= 5 && thief.loot <= 9) g2_cell[cell] = (uint8_t)thief.loot;   /* an amulet to pick up */
                else drop_item = (cell << 8) | thief.loot;                                      /* placed by the game */
            }
            if (thief.state == 2 && thief.mugger && thief.loot == 100 && hero_alive(thief.target)) {
                uint32_t v = 0xFF0040 + 0x2C4u * (uint32_t)thief.target;
                wr16(v + 0xB8, (uint16_t)((int)rd16(v + 0xB8) + 100 > 65535 ? 65535 : (int)rd16(v + 0xB8) + 100));
            }
            snprintf(banner, sizeof banner, thief.mugger ? "MUGGER KILLED" : "THIEF KILLED"); banner_until = frame + 120;
            thief.state = 3;
            if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld thief shot by player %d\n", frame, p);
            return;
        }
    }
    if (thief.state == 1) {                               /* reaches a hero */
        for (p = 0; p < 4; p++) {
            uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p;
            if (!hero_alive(p)) continue;
            if (abs(wrapd(rd16(pl + 2), thief.x)) < 12 && abs(wrapd(rd16(pl + 4), thief.y)) < 12) {
                const char *what;
                thief.target = p;
                if (thief.mugger) {
                    int hp = (int)rd16(pl + 0xB8) - 100; if (hp < 0) hp = 0;
                    if (!invuln[p]) wr16(pl + 0xB8, (uint16_t)hp);
                    thief.loot = 100; what = "100 HEALTH";
                } else what = thief_take(p);
                if (what) snprintf(banner, sizeof banner, "%s LOST %s", hero_name_of(p), what);
                else snprintf(banner, sizeof banner, "THE THIEF FOUND NOTHING");
                banner_until = frame + 150;
                thief.state = 2; thief.timer = 600;
                if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld thief robs player %d: %s\n", frame, p, what ? what : "nothing");
                break;
            }
        }
    } else if (--thief.timer <= 0) {
        snprintf(banner, sizeof banner, thief.mugger ? "MUGGER ESCAPED" : "THIEF ESCAPED"); banner_until = frame + 150;
        thief.state = 3;
    }
}

/* ------------------------------------------------------------------ Treasure rooms (Gauntlet II)
   From level 7 each maze has a secret-trick goal (header byte 0, set at 0x4393E). Some are met by a
   touch (1: an acid puddle, 2: Death; 0x50C30) -- then "YOU HAVE PERFORMED A SECRET TRICK / YOU HAVE
   nn SECONDS TO EXIT" (20/24/25/26 s by players, table 0x57358); the rest are judged at the exit
   (0x52B40): 5 shot food at most once, 6 shot secret walls at most once, 7 still 11 super shots,
   8 not "picked invulnerability and unhurt since", 0x0B no transporter used, 0x0C keys + potions,
   0x0D food eaten, 0x0E treasure -- in multiples of 8 / 4 / 8 (at least one: our reading), 0x10 being
   IT, 0x11 no shot at another player. The rest, from the hint table 0x597D8 (index = goal - 1;
   the NES version shows the same hints) and the code: 3/4 "TRY TRANSPORTABILITY" (here: go
   through a wall with the amulet -- condition not traced), 9 "DON'T GET HIT" (hits by other
   players' shots, a multiple of 4), 0x0A "TRY PUSHING A WALL" (a push, 0x42846), 0x0F "BE PUSHY"
   (two pushes, $904BF2). 0x0B's hint is "DON'T BE FOOLED" (kept as: no transporter used).
   The hero then goes to a treasure room (mazes 116/117 by its own condition 0x50 + random(14),
   0x44E0C): nn seconds (tables 0x57360/0x5737C) to meet the condition ("AFTER COLLECTING 6
   TREASURES" ...) -- then every wall becomes an exit (0x5E80C) -- and get out: BONUS = players x 100
   x coins (1 here) x treasures (0x4D578), else "NO BONUS !!". In Gauntlet 4 the whole party enters.
   Bonus multiplier (2+ players, 0x51A16): a treasure raises its taker's by 2 (cap 2 x players) and
   lowers every other hero's by 1; every score gain is multiplied by it (0x5214C). */
static const uint16_t room_base[14] = {1200, 1140, 1200, 1080, 900, 840, 1020, 960, 1320, 660, 1080, 1140, 960, 1260};
static const uint8_t room_rand[14] = {6, 4, 6, 4, 6, 4, 6, 4, 6, 5, 5, 9, 4, 5};
static const char *room_text(int g)
{
    switch (g) {
    case 0x50: return "COLLECT 6 TREASURES";
    case 0x51: case 0x5D: return "COLLECT ALL POTIONS";
    case 0x52: case 0x5B: return "SHOOT 3 SECRET WALLS";
    case 0x56: return "USE 5 TRANSPORTERS";
    case 0x5A: return "TAKE ALL THE TREASURE";
    case 0x5C: return "WHILE YOU ARE IT";
    }
    return NULL;
}
static int players_in(void) { int p, n = 0; for (p = 0; p < 4; p++) n += hero_alive(p); return n ? n : 1; }
static int goal_active(void)
{
    int count = rd16(0xFFE760);
    if (!tr_goal || in_room || (count <= 6 && !getenv("G4TRICKANY"))) return 0;   /* G4TRICKANY: test aid */
    if (tr_goal == 9 && count < 12) return 0;
    return 1;
}
static void trick_performed(int p, long frame)
{
    static const int exit_time[4] = {1200, 1440, 1500, 1560};
    if (!goal_active() || trick_hero >= 0 || room_pending >= 0) return;
    trick_hero = p; trick_timer = exit_time[players_in() - 1];
    snprintf(banner, sizeof banner, "SECRET TRICK! EXIT IN %d SECONDS", trick_timer / 60); banner_until = frame + 180;
    if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld secret trick by player %d (goal %d)\n", frame, p, tr_goal);
}
static int exit_goal_met(int p)
{
    switch (tr_goal) {
    case 5:    return tc_food_shot[p] <= 1;
    case 6:    return tc_wall_shot[p] <= 1;
    case 7:    return super_shots[p] >= 11;
    case 8:    return tc_inv[p] != 1;
    case 9:    return !(tc_hit[p] & 3);                /* "DON'T GET HIT": hits by other players' shots, a
                                                          multiple of 4 (none counts; 0x4B2A2, 0x52BE0) */
    case 0x0F: return pushes_left <= 0;               /* "BE PUSHY": push walls (G2 $904BF2 from 2 down) */
    case 0x0B: return tc_transport[p] == 0;
    case 0x0C: return tc_keypot[p] > 0 && !(tc_keypot[p] & 7);
    case 0x0D: return tc_food[p] > 0 && !(tc_food[p] & 3);
    case 0x0E: return tc_treasure[p] > 0 && !(tc_treasure[p] & 7);
    case 0x10: return it_player == p;
    case 0x11: return 1;                               /* no player-shoots-player in Gauntlet 4 */
    }
    return 0;
}
/* Shots between players (Gauntlet II rule bits 0x01 / 0x02, 0x4B06A): a hero's shot that reaches
   another hero (not invulnerable) stuns them 40 frames more, at most 90 ("PLAYER SHOTS STUN
   OTHERS"), or takes 2 health ("PLAYER SHOTS HURT OTHERS"); either way the shot ends there.
   The idle rule (G2 $9048C6, 0x5E80C): after 21000 frames with no shot fired and no score made,
   every wall becomes an exit, so a maze can never hold the players for ever. */
static int pvp_rule, idle_frames, idle_done, rule_say;   /* (tc_hit, pushes_left: above) */
static uint32_t idle_score;
static void room_open_exits(M68K *c);
static void idle_tick(M68K *c)
{
    int p; uint32_t total = 0, i;
    if (idle_done || in_room) return;
    for (p = 0; p < 4; p++) {
        uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p;
        total += rd32(pl + 0xC6);
        if (rd8(pl + 0x69)) idle_frames = 0;             /* a shot in the air */
    }
    if (total != idle_score) { idle_score = total; idle_frames = 0; }   /* a kill (or other points) */
    {   const char *t = getenv("G4IDLE");                  /* test aid: a shorter idle time, in frames */
        if (++idle_frames < (t ? atoi(t) : 21000)) return; }
    idle_done = 1; total = 0;                          /* (now: walls changed) */
    for (i = 32; i < 1024; i++) {
        int k = rd8(0xFFE246 + i);
        if (k >= 0x09 && k <= 0x0C) { set_cell(c, (int)i, 0x04); total++; }
    }
    if (total) g2_fx(39);                             /* arcade 0x4AD26: effect 39 if a wall changed */
    snprintf(banner, sizeof banner, "ALL WALLS ARE NOW EXITS"); banner_until = cur_frame + 150;
    if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld idle rule: walls -> exits\n", cur_frame);
}
/* GAUNTLET III (user, 2026-11-27): 300 seconds into a Labyrinth room (not a boss floor) every door opens by
   itself, so a room can't hold the heroes for ever when the keys run out. Locked chests stay shut. */
static int g3_door_frames, g3_doors_done;
static void g3_door_tick(M68K *c)
{
    int i, n = 0;
    if (g3_doors_done || in_room || nq_boss_now()) return;
    {   const char *t = getenv("G4DOORTIME");              /* test aid: a shorter time, in frames */
        if (++g3_door_frames == 1 && getenv("G4TRAPLOG")) {   /* test aid: the room's trap walls */
            int j, m = 0; for (j = 32; j < 1024; j++) { int k = rd8(0xFFE246 + (uint32_t)j); if (k >= 0x0A && k <= 0x0C) { fprintf(stderr, m ? " (%d,%d)" : "trap walls (%d,%d)", j & 31, j >> 5); m++; } }
            if (m) fprintf(stderr, " -- %d trap walls\n", m); }
        if (g3_door_frames < (t ? atoi(t) : 300 * 60)) return; }
    g3_doors_done = 1;
    for (i = 32; i < 1024; i++) {
        int k = rd8(0xFFE246 + (uint32_t)i);
        if ((k == 0x07 || k == 0x08) && g2_cell[i] != 22) { set_cell(c, i, 0x00); n++; if (getenv("G4MODDEBUG")) fprintf(stderr, "  door (%d,%d)\n", i & 31, i >> 5); }
    }
    if (!n) return;
    { M68K save = *c; c->d[1] = 8; JSR(c, 0x0067AC, 0x01F616); save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save; }   /* the door sound */
    snprintf(banner, sizeof banner, "ALL DOORS ARE NOW OPEN"); banner_until = cur_frame + 180;
    if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld GAUNTLET III: %d doors opened by the timer\n", cur_frame, n);
}
static void rule_apply(void)                           /* the random rule's effects (level 201 on) */
{
    pvp_rule |= (int)(rnd_rule & 3);
    if (pvp_rule == 3) pvp_rule = 1;
    if ((rnd_rule & 0x40) && g2_mark[3] == 26) g2_mark[5] = 28;   /* fake exits: only where one exit is real */
    else if (rnd_rule & 0x40) rnd_msg = NULL;
}
static void tr_level_reset(void)                       /* a new maze */
{
    memset(tc_food_shot, 0, sizeof tc_food_shot); memset(tc_wall_shot, 0, sizeof tc_wall_shot);
    memset(tc_transport, 0, sizeof tc_transport); memset(tc_inv, 0, sizeof tc_inv);
    memset(tc_keypot, 0, sizeof tc_keypot); memset(tc_food, 0, sizeof tc_food); memset(tc_treasure, 0, sizeof tc_treasure);
    trick_hero = -1; trick_timer = 0;
    tr_goal = (g2_cell[6] & 0x80) ? (g2_cell[6] & 0x7F) : 0; g2_cell[6] = 0;
    if (tr_goal && !getenv("G4TRICKANY")) {             /* a rarity (user 2026-12-12: completing the secret room was a
                                                           contest): the maze's secret trick counts 1 time in 64, from the
                                                           game's own random number (the same on every copy online) */
        uint32_t r = (uint32_t)rd16(0xFFE7E4) * 2654435761u ^ (uint32_t)rd16(0xFFE760) * 40503u;
        if ((r >> 16) % SECRET_ODDS) tr_goal = 0;
        if (getenv("G4MODDEBUG")) fprintf(stderr, "secret trick this maze: %s\n", tr_goal ? "yes" : "no");
    }
    pvp_rule = (g2_cell[7] == 29 ? 1 : 0) | (g2_cell[8] == 30 ? 2 : 0); g2_cell[7] = g2_cell[8] = 0;
    rule_apply();
    g2_cell[11] = 0;
    idle_frames = 0; idle_done = 0; rule_say = 1;
    g3_door_frames = 0; g3_doors_done = 0;
    item_pending = 1; poison_obj = 0; poison_cell = -1; slow_timer = 0; memset(dizzy, 0, sizeof dizzy);
    n_g3_poison = 0; g3_poison_pending = 1;
    memset(tc_hit, 0, sizeof tc_hit); pushes_left = 2;
    memset(room_treas, 0, sizeof room_treas); room_walls = room_transports = 0;
    room_started = room_open = room_done = 0;
}
static void treasure_taken(int p, long frame)          /* the multiplier (normal levels, 2+ players) */
{
    int q, n = players_in();
    if (in_room || n < 2) return;
    mult[p] += 2; if (mult[p] > 2 * n) mult[p] = 2 * n;
    for (q = 0; q < 4; q++) if (q != p && hero_alive(q) && mult[q] > 1) mult[q]--;
    snprintf(banner, sizeof banner, "%s SCORES x%d", hero_name_of(p), mult[p]); banner_until = frame + 120;
}
static void scale_scores(void)                         /* every score gain times the multiplier */
{
    int p;
    for (p = 0; p < 4; p++) {
        uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p, sc = rd32(pl + 0xC6);
        if (sc > last_score[p] && mult[p] > 1) { sc += (sc - last_score[p]) * (uint32_t)(mult[p] - 1); wr32(pl + 0xC6, sc); }
        last_score[p] = sc;
    }
}
static void room_open_exits(M68K *c)                   /* every wall becomes an exit (0x5E80C) */
{
    int i;
    room_open = 1;
    for (i = 32; i < 1024; i++) if (rd8(0xFFE246 + (uint32_t)i) == 0x09) set_cell(c, i, 0x04);
    snprintf(banner, sizeof banner, "THE WALLS ARE EXITS - GET OUT!"); banner_until = cur_frame + 120;
}
static int room_condition_met(void)
{
    int i, p, t = 0;
    switch (room_goal) {
    case 0x50: for (p = 0; p < 4; p++) t += room_treas[p]; return t >= 6;
    case 0x51: case 0x5D: for (i = 32; i < 1024; i++) { int k = rd8(0xFFE246 + (uint32_t)i); if (k == 0x23 || k == 0x24 || (k >= 0x26 && k <= 0x2B)) return 0; } return 1;
    case 0x52: case 0x5B: return room_walls >= 3;
    case 0x56: return room_transports >= 5;
    case 0x5A: for (i = 32; i < 1024; i++) { int k = rd8(0xFFE246 + (uint32_t)i); if (k == 0x1E || k == 0x1C) return 0; } return 1;
    case 0x5C: return it_player >= 0;
    }
    return 1;
}
static void room_exit(int p);
int mods_room_seconds(int p)                             /* the secret room's time left for player p's panel, -1 = none */
{
    if (!in_room || room_kind != 1 || !room_started || room_done || room_timer <= 0 || !hero_alive(p & 3)) return -1;
    return room_timer / 60;
}
static void room_all_out(M68K *c)                       /* every hero still in the room (the active list $FF0B50, count
                                                          $FF0B60 = n - 1) leaves through the game's own exit (0x6BFE; it
                                                          skips a hero already leaving: $5A set) */
{
    uint32_t list[4]; int k, n = (int16_t)rd16(0xFF0B60) + 1;
    if (n > 4) n = 4;
    for (k = 0; k < n; k++) list[k] = rd32(0xFF0B50 + 4u * (uint32_t)k) & 0xFFFFFF;   /* (the list changes as they go) */
    for (k = 0; k < n; k++) {
        uint32_t pl = list[k]; M68K save = *c; int cx, cy;
        if (pl < 0xFF0040 || pl >= 0xFF0040 + 4 * 0x2C4 || rd16(pl + 0x5A) || !rd16(pl + 0xB8)) continue;   /* (health is 0-65535: read
                                                           signed, over 32767 counted as dead -- user 2026-12-12, GII 116 S) */
        cx = ((rd16(pl + 2) + 8) >> 4) & 31; cy = ((rd16(pl + 4) + 8) >> 4) & 31;
        c->a[0] = pl; c->d[1] = 0x10; c->d[4] = (uint32_t)cx; c->d[5] = (uint32_t)(cy << 5);
        JSR(c, 0x003D9A, 0x006BFE);
        save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save;
        if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld room time up: player %d leaves\n", cur_frame, (int)((pl - 0xFF0040) / 0x2C4));
    }
}
static void room_tick(M68K *c)                         /* from play_tick, in a treasure room */
{
    const char *t;
    if (!room_started && room_kind == 2) {             /* a treasure room */
        static const int troom_time[4] = {1201, 1441, 1501, 1561};   /* 0x57358 + 1 */
        room_started = 1; room_open = 1;               /* its own exits: nothing to open */
        room_timer = troom_time[players_in() - 1];
        if (level_set_g3) {                            /* the Atari (0x3932): 20-30, from a table of 16 by a random
                                                          number, shown as seconds */
            static const uint8_t a8_time[16] = {20, 22, 24, 26, 28, 30, 21, 23, 25, 27, 29, 20, 21, 22, 23, 24};
            room_timer = a8_time[rd16(0xFFE7E8) & 15] * 60 + 1;
        }
        snprintf(banner, sizeof banner, "TREASURE ROOM: %d SECONDS", room_timer / 60);   /* fits the play area */
        banner_until = cur_frame + 180;
        {   static const short hello[3] = {14, 15, 16};   /* arcade 0x48398: "try and find the way out", "welcome to the
                                                           treasure room", "you have found my treasure" */
            g2_say(hello[g2_rnd(3, 21)]); }
        if (getenv("G4MODDEBUG")) fprintf(stderr, "treasure room, %d frames\n", room_timer);
        return;
    }
    if (!room_started) {
        room_started = 1;
        /* (user 2026-12-12: 99 seconds; the room as the arcade has it -- its one exit, no goal, no walls turning into
           exits; the time is shown in each player's part of the panel, mods_room_seconds) */
        room_timer = 99 * 60 + 59; room_open = 1;
        snprintf(banner, sizeof banner, "SECRET ROOM: FIND THE EXIT IN 99 SECONDS");
        banner_until = cur_frame + 180;
        if (getenv("G4MODDEBUG")) fprintf(stderr, "secret room, goal %02X, %d frames\n", room_goal, room_timer);
        return;
    }
    if (room_done) {                                   /* a hero is out (or time is up): Gauntlet 4 lets each hero leave on
                                                          their own, so the ones still inside go when the time runs out
                                                          (user 2026-12-06: in GII 116 only player 1 left, player 2 stayed
                                                          shut in -- and the idle rule is off in rooms) */
        if (room_timer > 0 && --room_timer == 0) room_all_out(c);
        return;
    }
    if (room_kind == 1 && getenv("G4ROOMWIN") && cur_frame >= atol(getenv("G4ROOMWIN"))) { room_exit(0); return; }   /* test aid:
                                                           the secret room counts as done (by player 1) at that frame */

    if (--room_timer >= 0 && room_kind == 2 && room_timer % 60 == 0) {   /* a whole second: the arcade's countdown voice
                                                           (0x4D2DC; clips: 1-10 = ONE..TEN, 11 = ZERO) */
        static const uint8_t fake[4][5] = {{4, 7, 9, 6, 8}, {3, 4, 5, 6, 7}, {2, 3, 4, 8, 9}, {8, 7, 6, 5, 4}};   /* 0x5AB90 */
        static const short hurry[4] = {128, 129, 130, 131}, hurry_wait[4] = {1, 2, 2, 2};   /* 0x5AC08, 0x5AC18 */
        static const short timeout[4] = {11, 127, 11, 135};   /* 0x5ABF8: "zero", "better luck next time", "looks like you lose" */
        static int taunt, wait;
        int sec = room_timer / 60;
        if (sec == 10) {                                 /* now and then (level > 30): a fake countdown */
            wait = 0; taunt = 0;
            if (room_maze < 116 && !g2_rnd(16, 4) && rd16(0xFFE760) > 30) taunt = (int)g2_rnd(4, 5) + 1;
        }
        if (wait) wait--;
        else if (taunt && sec >= 6) {
            g2_say(fake[taunt - 1][sec - 6]);
            if (sec == 6) { g2_say(g2_rnd(2, 6) ? 134 : 132); wait = 1; taunt = 0; }   /* "fooled you!" / "just kidding!" */
        } else if (sec == 6 && !g2_rnd(4, 7)) { int r = (int)g2_rnd(4, 8); g2_say(hurry[r]); wait = hurry_wait[r]; }
        else if (sec == 0) g2_say(timeout[g2_rnd(4, 9)]);
        else if (sec <= 10) g2_say(sec);                 /* "ten", "nine", ... "one" */
    }
    if (room_timer <= 0) {                           /* out of time: no bonus, the room ends */
        room_done = 1;
        snprintf(banner, sizeof banner, "NO BONUS !!"); banner_until = cur_frame + 150;   /* (said: see above) */
        room_all_out(c);
        return;
    }
    if (room_kind == 2 && room_timer % 60 == 0 && cur_frame >= banner_until) {   /* (secret rooms: the panel shows the time) */
        t = room_text(room_goal);
        snprintf(banner, sizeof banner, room_open || !t ? "%d SECONDS TO GET OUT" : "%d SECONDS - %s", room_timer / 60, t);
        banner_until = cur_frame + 61;
    }
}
static void room_exit(int p)                           /* a hero leaves the room in time */
{
    int t = room_treas[0] + room_treas[1] + room_treas[2] + room_treas[3];
    if (room_kind == 1) {                              /* secret room: 5,000 x coins for each hero who gets
                                                          out (0x4D748; one coin each here; the whole party
                                                          leaves together in Gauntlet 4) */
        int q;
        room_done = 1;
        for (q = 0; q < 4; q++) if (hero_alive(q)) {
            uint32_t ql = 0xFF0040 + 0x2C4u * (uint32_t)q;
            wr32(ql + 0xC6, rd32(ql + 0xC6) + 5000); last_score[q] = rd32(ql + 0xC6);
        }
        snprintf(banner, sizeof banner, "5,000 x COINS = 5000"); banner_until = cur_frame + 180;
        if (mods_enabled) {                             /* and shop points, in any mode (user 2026-12-12: 250M) -- each
                                                           living hero played on this computer */
            int paid = 0;
            shop_load();
            for (q = 0; q < 4; q++) if (hero_alive(q)) {
                int prof = shop_profile(q);
                if (prof < 0) continue;
                shop_p[prof].points += SECRET_SHOP_POINTS;
                if (shop_p[prof].points > SHOP_POINTS_MAX) shop_p[prof].points = SHOP_POINTS_MAX;
                paid++;
            }
            if (paid) { shop_save(); snprintf(banner, sizeof banner, "SECRET ROOM: 250M SHOP POINTS"); banner_until = cur_frame + 240; }
        }
        if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld player %d leaves the secret room in time\n", cur_frame, p);
        return;
    }
    if (level_set_g3) {                                /* GAUNTLET III (the Atari, 0x39AF): each hero who gets out in
                                                          time scores 100 for each treasure they took there */
        int q; uint32_t total = 0;
        room_done = 1;
        for (q = 0; q < 4; q++) if (hero_alive(q)) {
            uint32_t ql = 0xFF0040 + 0x2C4u * (uint32_t)q, b = 100u * (uint32_t)room_treas[q];
            wr32(ql + 0xC6, rd32(ql + 0xC6) + b); last_score[q] = rd32(ql + 0xC6); total += b;
        }
        if (total) snprintf(banner, sizeof banner, "TREASURES x%d  BONUS = %u", t, total);
        else snprintf(banner, sizeof banner, "NO BONUS !!");
        banner_until = cur_frame + 180;
        if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld the party leaves the treasure room: %d treasures, bonus %u\n", cur_frame, t, total);
        return;
    }
    /* treasure room: 100 x coins x treasures (0x4D578; seen on the user's 2017 stream: "100 x COINS
       5100 / TREASURES x 45 / BONUS = 229500"); coins = one per player here */
    uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p, bonus = (uint32_t)(players_in() * 100 * t);
    room_done = 1;
    wr32(pl + 0xC6, rd32(pl + 0xC6) + bonus); last_score[p] = rd32(pl + 0xC6);   /* not multiplied */
    if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld player %d leaves the treasure room: %d treasures, bonus %u\n", cur_frame, p, t, bonus);
    if (t) snprintf(banner, sizeof banner, "TREASURES x%d  BONUS = %u", t, bonus);
    else snprintf(banner, sizeof banner, "NO BONUS !!");
    banner_until = cur_frame + 180;
}

static void move_hero(uint32_t pl, int cell);
static void transport_step(int p);
static void class_fields(int slot);
static int warn_said[4], warn_wait[4] = {-1, -1, -1, -1};   /* the arcade's low-health warning 0x487CA ($904ACA, $904ACE) */
static void g2_low_warn(int p)                           /* "<hero> needs food, badly" / "your life force is running out" /
                                                           "is about to die", or with 2+ powers half the time "all your
                                                           powers will be lost"; then not until food and 30 s */
{
    static const short line[3] = {24, 28, 31};
    uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p; int k, n = 0, which;
    if (warn_said[p] || warn_wait[p] >= 0) return;
    for (k = 0; k < 6; k++) n += rd16(pl + 0x96 + 2u * (uint32_t)k) != 0;
    which = (n && g2_rnd(8, 10 + (unsigned)p) > 3 && n > 1) ? 29 : line[g2_rnd(3, 14 + (unsigned)p)];
    g2_say_hero(p); g2_say(which);
    warn_said[p] = 1; warn_wait[p] = 1800;
}
static long bat_ko_at = -1;                              /* test aid G4BATTLEKO (battle_tune's caller) */
static void orb_test_warp(int x, int y);
void mods_after_vblank(long frame)
{
    if (getenv("G4NQBOXES") && mods_quest_nes() && rd16(0xFFE842) == 1 && play_frame >= frame - 2) {   /* test aid:
                                                           G4NQBOXES=1 -- on the hub, player 1 holds all four crystals
                                                           (+$16D) and visits the four boxes by the Vault, 2 s each;
                                                           hold Up and shoot: a box takes its crystal when shot) */
        static const int bx[4][2] = {{12, 3}, {20, 3}, {14, 5}, {18, 5}}; static int n; n++;
        if (n == 60) wr8(0xFF0040 + 0x16D, 0x0F);
        if (n >= 120 && n < 600 && n % 120 == 0) orb_test_warp(bx[(n - 120) / 120][0], bx[(n - 120) / 120][1] + 1);
        if (n % 60 == 30 && n < 900) fprintf(stderr, "f%ld G4NQBOXES: $FFE86A %02X, barrier (16,5) %02X\n", frame, rd8(0xFFE86A), rd8(0xFFE246 + 5 * 32 + 16)); }
    if (getenv("G4KOAT") && frame == atol(getenv("G4KOAT"))) wr16(0xFF0040 + 0xB8, 0);   /* test aid: player 1 health 0 at that frame */
    {   long sf; unsigned long sv;                       /* test aid: G4SCOREAT=frame,score -- player 1's score */
        if (getenv("G4SCOREAT") && sscanf(getenv("G4SCOREAT"), "%ld,%lu", &sf, &sv) == 2 && frame == sf) wr32(0xFF0040 + 0xC6, (uint32_t)sv); }
    if (getenv("G4SHOPLOG") && frame % 30 == 0) fprintf(stderr, "f%ld p1 coins %d health %d score %u mode %d\n", frame, rd16(0xFF0040 + 0xD0), (int)rd16(0xFF0040 + 0xB8), rd32(0xFF0040 + 0xC6), rd16(0xFFE838));
    if (bat_ko_at >= 0 && cur_frame >= bat_ko_at) { bat_ko_at = -1; wr16(0xFF0040 + 0x2C4u + 0xB8, 0); }   /* G4BATTLEKO */
    /* Gauntlet II floors only while a room is shown: off once the play step has stopped AND Gauntlet 4 has changed the
       floor's colours (a fade at the level's end, a screen change), or after 10 s without it. Not just "the play step
       stopped": during a dragon's death it runs only every few frames, and switching the floor off and on then flashed
       the whole screen several times a second (user 2026-11-29: a seizure risk). */
    if (mods_floor_on && cur_frame - floor_frame > 2 && !in_talk_loop) {   /* (not under a talk box or the castle dragon's
                                                           death scene: Gauntlet 4's own floor showed there -- 2026-12-09) */
        int k, changed = 0;
        for (k = 0; k < 3; k++) if (host_cram(0x35 + k) != floor_cram[k]) changed = 1;
        if (changed || (cur_frame - floor_frame > 600 && !ed_on)) mods_floor_on = 0;
    }
    {   static int was_demo;                             /* the attract demo ($FFE820) has ended: its floors go at once
                                                          (user 2026-12-06: the menu after it showed darkened floor
                                                          tiles -- the menu keeps the floor's colours, so the check above
                                                          waited 10 s) */
        int demo = rd8(0xFFE820) != 0;
        if (was_demo && !demo) mods_floor_on = 0;
        was_demo = demo;
    }
    if (mods_enabled) nes_texts();
    int p;
    {   extern int16_t g4_hero_class_tab[4]; uint16_t m = rd16(0xFFE838);   /* Battle: no character select (Quest has it
                                                           since 2026-11-28, user: "Gauntlet II character select in both quest modes") */
        if (0 && m == 2 && !getenv("G4CLASS")) for (p = 0; p < 4; p++) if (g4_hero_class_tab[p] >= 0) { g4_hero_class_tab[p] = -1; class_fields(p); } }
    if (getenv("G4JUMPAT") && frame >= atol(getenv("G4JUMPAT")) && (frame - atol(getenv("G4JUMPAT"))) % 300 == 0 && g2_active) {   /* test aid: player 1 jumps 3 cells, every 5 s */
        uint32_t q = 0xFF0040; int cx = ((rd16(q + 2) + 8) >> 4) & 31, cy = ((rd16(q + 4) + 8) >> 4) & 31, k;
        static const int dd[4][2] = {{3, 0}, {-3, 0}, {0, 3}, {0, -3}};   /* onto free floor, as a teleport lands */
        for (k = 0; k < 4; k++) {
            int nx = cx + dd[k][0], ny = cy + dd[k][1], cell = ny * 32 + nx;
            if (nx < 1 || nx > 30 || ny < 1 || ny > 31) continue;
            if (rd8(0xFFE246 + (uint32_t)cell) || rd32(0xFFC246 + 4u * (uint32_t)cell)) continue;
            move_hero(q, cell);
            if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld test jump to (%d,%d)\n", frame, nx, ny);
            break;
        }
    }
    if (getenv("G4OVLTEST") && n_acid && frame % 30 == 0)   /* test aid: the overlay at acid 0's centre */
        fprintf(stderr, "f%ld acid0 %d,%d ovl %08X play_frame %ld g2_active %d\n", frame, acid[0].x, acid[0].y,
                mods_overlay_px(acid[0].x + 8, acid[0].y + 8, frame, 0), play_frame, g2_active);
    if (getenv("G4HINTAT")) {                          /* test aid: a hint-box pause at that frame, and a log */
        long at = atol(getenv("G4HINTAT"));
        if (frame == at) wr16(0xFFE7EA, 200);
        if (frame >= at - 20 && frame <= at + 240 && frame % 20 == 0)
            fprintf(stderr, "f%ld hint %d acid0 %d,%d obj %04X,%04X\n", frame, rd16(0xFFE7EA), n_acid ? acid[0].x : -1, n_acid ? acid[0].y : -1, rd16(0xFF0040 + 2), rd16(0xFF7002));
    }
    if (getenv("G4MODDEBUG") && frame % 60 == 0) {
        int i, n[5] = {0, 0, 0, 0, 0};
        for (i = 0; i < 1024; i++) if (g2_cell[i] < 5) n[g2_cell[i]]++;
        fprintf(stderr, "f%ld rec %06X g2 %d: stun %d post %d beam %d/%d; overlay calls %ld feature px %ld; ba reg2 %02X\n",
                frame, rd32(0xFFE75C), is_g2_record(rd32(0xFFE75C)), n[1], n[2], n[3], n[4], mods_overlay_calls, mods_overlay_hits, 0);
        mods_overlay_calls = mods_overlay_hits = 0;
    }
    if (mods_enabled) { stats_tick(play_frame >= cur_frame - 1); opt_tick(); }
    cur_frame = frame;
    g2_active = mods_enabled && level_set_g2 && g2_level_features();
    if (getenv("G4SELLOG") && frame >= atol(getenv("G4SELLOG")) && frame <= atol(getenv("G4SELLOG")) + 400 && frame % 20 == 0) {   /* test aid: hero selection */
        int r; fprintf(stderr, "f%ld 79b=%d", frame, rd8(0xFFE79B)); fprintf(stderr, " 796=%d 82c=%d 838=%d", rd8(0xFFE796), rd8(0xFFE82C), rd16(0xFFE838));
        for (r = 0; r < 4; r++) { uint32_t q = rd32(0xFFEAFC + 4u * (uint32_t)r);
            fprintf(stderr, " | %06X b4=%d d4=%d d0=%d da=%d 22=%02X 24=%02X", q, rd16(q + 0xB4), rd16(q + 0xD4), rd16(q + 0xD0), rd16(q + 0xDA), rd8(q + 0x22), rd8(q + 0x24)); fprintf(stderr, " 61=%d 165=%d 68=%d 5a=%d", rd8(q + 0x61), rd8(q + 0x165), rd8(q + 0x68), rd16(q + 0x5A)); }
        fprintf(stderr, "\n");
    }
    if (getenv("G4POSLOG") && frame % (getenv("G4POSLOG")[0] == '1' ? 50 : atoi(getenv("G4POSLOG"))) == 0)           /* test aid: player 1's position */
        fprintf(stderr, "f%ld p1 at %d,%d (cell %d,%d)\n", frame, rd16(0xFF0042), rd16(0xFF0044), rd16(0xFF0042) >> 4, rd16(0xFF0044) >> 4);
    if (getenv("G4MIXEXIT") && (level_mix || mods_quest_nes() || rd16(0xFFE838) == 3)) {   /* test aid: G4MIXEXIT=n -- n frames into each level's play,
                                                           player 1 is put on an exit (FULL RANDOMIZER runs) */
        static long played, last_lv = -1; long want = atol(getenv("G4MIXEXIT"));
        if (rd16(0xFFE760) != last_lv) { last_lv = rd16(0xFFE760); played = 0; }
        if (play_frame >= frame - 2 && ++played == want) {
            int i; for (i = 32; i < 1024; i++) if (rd8(0xFFE246 + (uint32_t)i) == 0x04) { move_hero(0xFF0040, i); break; }
        }
    }
    if (getenv("G4TILEWARP") && rd16(0xFFE838) == 1 && rd16(0xFFE842) != 1 && play_frame >= frame - 2) {   /* test aid: G4TILEWARP=code,n
                                                           -- n play frames into each Quest floor, player 1 onto the first cell with that map code */
        static long played, last = -1; int code = 0, n = 60, i;
        sscanf(getenv("G4TILEWARP"), "%x,%d", &code, &n);
        if ((long)(rd32(0xFFE75C) ^ rd16(0xFFE846)) != last) { last = (long)(rd32(0xFFE75C) ^ rd16(0xFFE846)); played = 0; }
        if (++played == n) for (i = 32; i < 1024; i++) if (rd8(0xFFE246 + (uint32_t)i) == code) { move_hero(0xFF0040, i);
            if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld G4TILEWARP: player 1 to cell %d,%d (code %02X)\n", frame, i % 32, i / 32, code); break; }
    }
    if (getenv("G4G2SEEK") && level_set_g2 && play_frame >= frame - 2) {   /* test aid: G4G2SEEK=m,XX,n or f,NN,n -- n play
                                                           frames into each maze, player 1 onto the first cell with map code XX
                                                           (hex) or Gauntlet II feature NN (decimal; 29 = fake exit) */
        static long played, last = -1; char kind = 0; int code = 0, n = 60, i;
        sscanf(getenv("G4G2SEEK"), "%c,%x,%d", &kind, &code, &n);
        if (kind == 'f') sscanf(getenv("G4G2SEEK"), "%c,%d,%d", &kind, &code, &n);
        if ((long)g2_cell_rec != last) { last = (long)g2_cell_rec; played = 0; }
        if (++played == n) for (i = 32; i < 1024; i++)
            if (kind == 'f' ? g2_cell[i] == code : rd8(0xFFE246 + (uint32_t)i) == code) { move_hero(0xFF0040, i);
                fprintf(stderr, "f%ld G4G2SEEK: player 1 to cell %d,%d\n", frame, i % 32, i / 32); break; }
    }
    if (getenv("G4NESDOOR") && (mods_quest_nes() || rd16(0xFFE838) == 1) && rd16(0xFFE842) == 1 && play_frame >= frame - 2) {
        /* test aid: G4NESDOOR=area (0 Earth box/FOREST, 1 Water/WATER, 2 Fire/COURT, 3 Wind/DUNGEON, 4 Castle/VAULT)
           puts player 1 into that hub doorway after 60 frames of the hub being played (every hub visit) */
        static const int door[6] = {11 * 32 + 28, 28 * 32 + 4, 11 * 32 + 4, 28 * 32 + 28, 3 * 32 + 16, 31 * 32 + 16};   /* 5: the Magical Room */
        static long hub_frames, hub_last;
        if (frame > hub_last + 30) hub_frames = 0;   /* (a new hub visit: the count again) */
        hub_last = frame; ++hub_frames;
        if (hub_frames == 30 && getenv("G4NQPROG")) {     /* test aid: G4NQPROG=e869,e86a,e878 (hex) -- Labyrinth progress */
            unsigned a = 0, b = 0, d = 0; sscanf(getenv("G4NQPROG"), "%x,%x,%x", &a, &b, &d);
            wr8(0xFFE869, (uint8_t)a); wr8(0xFFE86A, (uint8_t)b); wr8(0xFFE878, (uint8_t)d); }
        if (getenv("G4NESDOOR2") && frame > 6000 && hub_frames == 400)   /* test aid: G4NESDOOR2=n -- player 1 into door n
                                                           (5 = the Magical Room) 400 frames into a hub visit after f6000 */
            move_hero(rd32(0xFF0B50), door[atoi(getenv("G4NESDOOR2")) % 6]);
        if (hub_frames >= 60 && hub_frames < 60 + 4 * 30 && (hub_frames - 60) % 30 == 0) {   /* every hero, one by one */
            int k = (int)(hub_frames - 60) / 30;
            if (k <= (int16_t)rd16(0xFF0B60)) move_hero(rd32(0xFF0B50 + 4u * (uint32_t)k), door[atoi(getenv("G4NESDOOR")) % 6]);
        }
    }
    if (!g2_active) return;
    if (getenv("G4TPCROWD")) tp_crowd_aid();
    if (getenv("G4GRIDLOG") && cur_frame == atol(getenv("G4GRIDLOG"))) {   /* test aid: the collision grid's entries */
        int m; for (m = 32; m < 1024; m++) { uint32_t e = rd32(0xFFC246 + 4u * (uint32_t)m);
            if (e) fprintf(stderr, "grid (%d,%d) %08X type %04X\n", m & 31, m >> 5, e, (e & 0xFFFFFF) >= 0xFF0000 ? rd16(e & 0xFFFFFF) : 0xFFFF); } }
    if (n_acid && play_frame == frame - 1 && !in_pause_loop) acid_step(frame);   /* only while the maze is played */
    if ((n_it || it_player >= 0) && play_frame == frame - 1 && !in_pause_loop) it_step(frame);
    if (getenv("G4ACIDLOG") && play_frame == frame - 1 && !in_pause_loop) acid_overlap_log(frame);
    /* (the host-drawn Gauntlet II thief, thief_step, is retired: Gauntlet 4's own thief is used --
       see g4_thief_tick) */
    if (play_frame == frame - 1 && !in_pause_loop && trick_timer > 0 && --trick_timer == 0) trick_hero = -1;   /* too late */
    if (tr_goal == 2 && goal_active())                   /* goal 2: fight Death (touch it) */
        for (p = 0; p < 4; p++) {
            uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p; int k;
            if (!hero_alive(p)) continue;
            for (k = 0; k < 9; k++) {
                int cx = ((rd16(pl + 2) >> 4) + k % 3 - 1) & 31, cy = ((rd16(pl + 4) >> 4) + k / 3 - 1) & 31;
                uint32_t e = rd32(0xFFC246 + 4u * (uint32_t)(cy * 32 + cx)), o = e & 0xFFFFFF;
                if (e && !(e & 0x80000000u) && rd16(o) == 0x0018 && abs(wrapd(rd16(o + 2), rd16(pl + 2))) < 18 && abs(wrapd(rd16(o + 4), rd16(pl + 4))) < 18)
                    { trick_performed(p, frame); break; }
            }
        }
    scale_scores();
    for (p = 0; p < 4 && (int)rd16(0xFF0040 + 0x2C4u * (uint32_t)p + 0xB8) <= 0; p++) ;
    if (p == 4) play_frame = -10000;                    /* nobody alive: game over or back to the menus */
    if (getenv("G4G2WARP") && (getenv("G4WARPAT") ? cur_frame == atol(getenv("G4WARPAT")) : cur_frame - play_frame <= 2)) {   /* test aid:
                                                          G4G2WARP=x,y puts player 1 there once (G4WARPAT=frame: then) */
        static uint32_t warped_rec; static int warps;
        int x = 0, y = 0;
        if (warped_rec != g2_cell_rec && !(getenv("G4WARPONCE") && warps++) && sscanf(getenv("G4G2WARP"), "%d,%d", &x, &y) == 2) {
            int cx = x * 16 - 0x64, cy = y * 16 - 0x68;     /* camera on the hero, as 0x3D9A aims it */
            warped_rec = g2_cell_rec; move_hero(0xFF0040, (y & 31) * 32 + (x & 31));
            if (getenv("G4G2KEYS")) wr16(0xFF0040 + 0xCC, (uint16_t)atoi(getenv("G4G2KEYS")));   /* test aid */
            if (getenv("G4POTIONS")) wr16(0xFF0040 + 0xCE, (uint16_t)atoi(getenv("G4POTIONS")));   /* test aid */
            if (getenv("G4POWERUP")) {                     /* test aid: G4POWERUP=0..5 gives player 1 that power-up */
                int k = atoi(getenv("G4POWERUP")) % 6;    /* (the counter only; abilities not recalculated) */
                wr16(0xFF0040 + 0x96 + 2u * (uint32_t)k, 1);
            }
            if (!rd8(0xFFE7B6)) cx = cx < 5 ? 5 : cx > 0x134 ? 0x134 : cx;
            if (!rd8(0xFFE7B7)) cy = cy < 1 ? 1 : cy > 0x127 ? 0x127 : cy;
            wr16(0xFFE73C, (uint16_t)(cx & 0x1FF)); wr16(0xFFE73E, (uint16_t)(cy & 0x1FF));
            if (getenv("G4CAMOFF")) cx -= atoi(getenv("G4CAMOFF"));   /* test aid: the camera that far left of the hero
                                                           (a hero that outran it -- the zoomed camera check) */
            wr16(0xFFE740, (uint16_t)(cx & 0x1FF)); wr16(0xFFE742, (uint16_t)(cy & 0x1FF));
        }
    }
    {   static int done;                                   /* test aid: G4HEALTH=n sets player 1's health once in play */
        if (getenv("G4HEALTH") && !done && play_frame == frame - 1 && (int)rd16(0xFF0040 + 0xB8) > 0) { wr16(0xFF0040 + 0xB8, (uint16_t)atoi(getenv("G4HEALTH"))); done = 1; } }
    if (getenv("G4DRAIN") && play_frame == frame - 1 && (int)rd16(0xFF0040 + 0xB8) > 0) {   /* test aid: G4DRAIN=amount,seconds
                                                           -- player 1 loses that much health once a second, that many times */
        static int left = -1, amt; static long t;
        if (left < 0) { left = 0; sscanf(getenv("G4DRAIN"), "%d,%d", &amt, &left); }
        uint32_t dp = 0xFF0040 + 0x2C4u * (uint32_t)((getenv("G4DRAINP") ? atoi(getenv("G4DRAINP")) - 1 : 0) & 3);   /* G4DRAINP=n: player n */
        if (left > 0 && ++t % 60 == 0) { int hp = (int)rd16(dp + 0xB8) - amt; wr16(dp + 0xB8, (uint16_t)(hp < 1 ? 1 : hp)); left--; }
    }
    if (level_set_g2 && g2_active && play_frame == frame - 1 && !rd16(0xFFE7EA))
        for (p = 0; p < 4; p++) {                        /* the arcade's per-player damage watch (0x50E34, once a second):
                                                           low-health warning when health < 200 (0x46774) or < 500 and the
                                                           last second's damage x 4 > health; after a streak of heavy
                                                           damage (> 20 a second, average > 80 over 4+ s), on the first
                                                           quieter second: "that was a heroic effort" / "I've not seen
                                                           such bravery" (0x5B724), then 10 s quiet */
            static int prev_hp[4], dmg[4], tick[4], n_s[4], sum[4], quiet[4];
            int hp = (int)rd16(0xFF0040 + 0x2C4u * (uint32_t)p + 0xB8);
            if (!hero_alive(p) || hp <= 0) { prev_hp[p] = 0; dmg[p] = tick[p] = n_s[p] = sum[p] = quiet[p] = 0; continue; }
            if (prev_hp[p] > 0 && hp < prev_hp[p] - 1) dmg[p] += prev_hp[p] - hp;   /* (not the 1-point health drain) */
            prev_hp[p] = hp;
            if (warn_wait[p] >= 0) warn_wait[p]--;
            if (hp < 200) g2_low_warn(p);
            if (quiet[p] > 0) { if (--quiet[p] == 0) n_s[p] = sum[p] = 0; dmg[p] = 0; continue; }
            if (++tick[p] < 60) continue;
            tick[p] = 0; n_s[p]++;
            if (hp < 500 && dmg[p] * 4 > hp) g2_low_warn(p);
            if (dmg[p] > 20) { sum[p] += dmg[p]; if (sum[p] > 32000) sum[p] = 32000; }
            else {
                int avg = sum[p] / n_s[p];
                if (avg > 80 && n_s[p] > 3) {
                    static long said_rec = -1;             /* GAUNTLET III: once per room (user 2026-12-08: heard "a lot") */
                    if (!mods_quest_nes() || said_rec != (long)g2_cell_rec) g2_say(g2_rnd(2, 20) ? 34 : 35);
                    if (mods_quest_nes()) said_rec = (long)g2_cell_rec;
                    quiet[p] = 600; }
                else if (avg < 60) n_s[p] = sum[p] = 0;
            }
            dmg[p] = 0;
        }
    if (rd16(0xFFE7EA)) return;                          /* a hint box holds the game: timers wait too */
    for (p = 0; p < 4; p++) {
        uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p;
        int hp = (int)rd16(pl + 0xB8), cell, f;
        if (hp <= 0) {
            stun_timer[p] = ff_timer[p] = on_stun[p] = 0;
            invuln[p] = repulse[p] = reflect[p] = transport[p] = super_shots[p] = 0;
            continue;
        }
        cell = (((int)rd16(pl + 4) + 8) >> 4 & 31) * 32 + (((int)rd16(pl + 2) + 8) >> 4 & 31);
        f = g2_cell[cell];
        if (p == 0 && g2_give_pending) { f = atoi(getenv("G4G2GIVE")); g2_give_pending = 0; cell = -1; }
        if (f >= 5 && f <= 9) {                                         /* an amulet: pick it up */
            static const char *what[5] = {"REPULSIVENESS", "REFLECTING SHOTS", "TRANSPORTABILITY", "10 SUPER SHOTS", "INVULNERABILITY"};
            switch (f) {
            case 5: repulse[p] = repulse_frames[p]; break;
            case 6: reflect[p] = 1; break;
            case 7: transport[p] = 1; break;
            case 8: super_shots[p] += 11; break;
            case 9: invuln[p] = 900; tc_inv[p] = 1; break;
            }
            {   static const short said[5] = {183, 181, 182, -1, -1};   /* narration: repulsiveness, reflective
                                                                          shot, transportability (labels unsure) */
                if (said[f - 5] >= 0) { g2_say_hero(p); g2_say(100); g2_say(said[f - 5]); } }   /* "<hero> now has ..." */
            if (cell >= 0) g2_cell[cell] = 0;
            snprintf(banner, sizeof banner, "%s: %s", hero_name_of(p), what[f - 5]);   /* fits the play area */
            banner_until = frame + 150;
            f = 0;
        }
        wr8(pl + 0xEC, (reflect[p] || rd16(0xFFE838) == 2) ? 0xFF : 0x00);   /* bouncing shots: the amulet (Gauntlet 4
                                                    itself sets +$EC only in Battle mode, 0x8402) */
        if (super_shots[p] > 0) {                          /* one super shot used per shot that flew */
            if (rd8(pl + 0x69) && (int16_t)rd16(pl + 0x76) >= 1) shot_flying[p] = 1;
            else if (!rd8(pl + 0x69) && shot_flying[p]) {
                shot_flying[p] = 0; super_shots[p]--;
                if (getenv("G4MODDEBUG")) fprintf(stderr, "player %d: super shot used, %d left\n", p, super_shots[p]);
            }
        }
        if (invuln[p] > 0) invuln[p]--;
        if (repulse[p] > 0) repulse[p]--;
        if (f == 1 && !on_stun[p]) {
            stun_timer[p] = stun_frames[p]; g2_cell[cell] = 0; f = 0;
            g2_fx_cut(32, 100, stun_frames[p]);          /* the Death siphon (sound test 032; user 2026-11-30: the
                                                            stun tile's sound, not 046 electric floor): the recording is
                                                            an 8 s loop -> only as long as the stun */
            if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld player %d stunned at (%d,%d)\n", frame, p, cell & 31, cell >> 5);
        }   /* a stun tile
                                                                    stuns once, then is gone */
        on_stun[p] = f == 1;
        if (dizzy[p] > 0) {                            /* poisoned: Gauntlet 4's own CONFUSE TILE effect
                                                          (0x6B56: each new direction pressed is swapped for a
                                                          random neighbour, table 0x6BAE), slot 0x14 of the tile
                                                          effects 0x6942 -- the hero's routine 0x5C0A runs it from
                                                          +$138 at its start, before clearing it (0x5EDE) */
            dizzy[p]--;
            wr16(pl + 0x138, 0x14);
        }
        if (stun_timer[p] > 0) { stun_timer[p]--; wr8(pl + 0x22, 0xFF); wr8(pl + 0x23, 0xFF); }   /* no buttons */
        else if (transport[p]) transport_step(p);
        if (ff_timer[p] > 0) ff_timer[p]--;
        if ((f == 3 || f == 4) && beams_on(frame) && !ff_timer[p] && !invuln[p]) {
            hp -= ff_damage[p]; if (hp < 0) hp = 0;
            wr16(pl + 0xB8, (uint16_t)hp); ff_timer[p] = 16;
        }
    }
}

/* Cycling walls (Gauntlet II rule 0x800: 0x52F26 sets up, 0x5E62A runs): walls of phase 1-3.
   Every 120 frames the phase steps 1 -> 2 -> 3 -> 1; the walls of the old phase vanish and those
   of the new one return (not onto a player). At the start all are up, so the first two steps
   leave two groups, then one. Done inside the game's per-player routine 0x67BE so the game's
   own set-cell routine 0x18FAE (map $FFE246, redraws the wall and its neighbours) can be used. */
static void set_cell(M68K *c, int cell, int code)
{
    M68K save = *c;
    c->d[0] = (uint32_t)code; c->d[6] = (uint32_t)(cell & 31); c->d[7] = (uint32_t)(cell >> 5); c->a[4] = 0xFFE246;
    JSR(c, 0x0067BE, 0x018FAE);
    /* A6 is the game's free-list pointer for cell/object records (the drawers take records with
       move.l (a6)+ and give them back with -(a6)): it must keep its new value, or a record ends up
       both in use and free -- walls and monsters then share one (stale collision cells, monsters
       running wild) */
    save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save;
}
static int player_on(int cell)          /* any hero or object overlapping the cell (G2 0x5E722 checks
                                           its playfield word: no wall returns onto a monster either) */
{
    int p, k;
    for (p = 0; p < 4; p++) {
        uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p;
        int x = rd16(pl + 2), y = rd16(pl + 4), cx, cy;
        if ((int)rd16(pl + 0xB8) <= 0) continue;
        for (cy = (y >> 4) & 31; cy <= ((y + 15) >> 4 & 31); cy++)          /* every cell the hero overlaps */
            for (cx = (x >> 4) & 31; cx <= ((x + 15) >> 4 & 31); cx++)
                if (cy * 32 + cx == cell) return 1;
    }
    for (k = 0; k < 9; k++) {                           /* objects in the collision grid ($FFC246, a long
                                                           per cell -> object; position at +2/+4) */
        int nx = ((cell & 31) + k % 3 - 1) & 31, ny = ((cell >> 5) + k / 3 - 1) & 31, dx, dy;
        uint32_t e = rd32(0xFFC246 + 4u * (uint32_t)(ny * 32 + nx)), o = e & 0xFFFFFF;
        if (!e || o < 0xFF0000) continue;
        dx = ((int)rd16(o + 2) - (cell & 31) * 16) & 0x1FF; if (dx > 0xFF) dx -= 0x200;
        dy = ((int)rd16(o + 4) - (cell >> 5) * 16) & 0x1FF; if (dy > 0xFF) dy -= 0x200;
        if (dx > -16 && dx < 16 && dy > -16 && dy < 16) return 1;
    }
    return 0;
}
static void cycle_walls(M68K *c)
{
    int i, old = cycle_phase, now;
    if (cycle_timer-- > 0) return;
    cycle_timer = 119;
    now = old + 1 > 3 ? 1 : old + 1; cycle_phase = now;
    if (getenv("G4MODDEBUG")) { int k2, nc = 0; for (k2 = 32; k2 < 1024; k2++) if (g2_cell[k2] >= 10 && g2_cell[k2] <= 12) nc++;
        fprintf(stderr, "f%ld cycling walls: phase %d -> %d (%d cells)\n", cur_frame, old, now, nc); }
    for (i = 32; i < 1024; i++) {
        int f = g2_cell[i];
        if (f < 10 || f > 12) continue;
        if (f - 9 == old && rd8(0xFFE246 + (uint32_t)i) == 0x09) set_cell(c, i, 0x00);
        else if (f - 9 == now && rd8(0xFFE246 + (uint32_t)i) == 0x00 && !player_on(i)) set_cell(c, i, 0x09);
    }
}
/* 0x88E8: a shot hit a wall cell (d0 = cell index, from the dispatcher at 0x8800). Gauntlet II's
   secret walls (04: "FIND SECRET WALLS FOR EXTRA FOOD/POTIONS") look like walls; a shot removes
   one, leaving food or a magic potion (Gauntlet 4 codes 22 / 23), chosen from the game's frame
   counter so every online copy agrees. */
static void (*orig_shot_wall)(M68K *);
static void dragon_hit(M68K *c, int cell, long frame);
static void spawn_monster(M68K *c, int cell, int code);
static void shot_wall(M68K *c)
{
    int cell = (int)(c->d[0] & 0x3FF), f = level_set_g2 && g2_active ? g2_cell[cell] : 0;
    orig_shot_wall(c);
    if (f == 25) { dragon_hit(c, cell, cur_frame); return; }
    if (f == 14) {
        uint32_t sh = c->a[0];
        if (sh >= 0xFF0040 && sh < 0xFF0040 + 4 * 0x2C4) tc_wall_shot[(sh - 0xFF0040) / 0x2C4]++;
        room_walls++;
        g2_cell[cell] = 0;
        if (g2_aux[cell] >= 0x80) { set_cell(c, cell, 0x00); spawn_monster(c, cell, g2_aux[cell]); }   /* GAUNTLET III:
                                                           what the NES hid there (a generator, a monster ...) */
        else if (g2_aux[cell] == 0x7F) { set_cell(c, cell, 0x04); g2_cell[cell] = 29; }          /* a fake exit */
        else if (g2_aux[cell]) set_cell(c, cell, g2_aux[cell]);                                    /* (an exit, food ...) */
        else set_cell(c, cell, (rd16(0xFFE7E8) + cell) & 1 ? 0x23 : 0x22);
        g2_aux[cell] = 0;
    }
}

/* Random walls (Gauntlet II 06, 0x5E41A): every 120 frames each flips between wall and floor
   with even chances (never closing onto a hero). The game's frame counter decides. */
static void random_walls(M68K *c)
{
    int i, r = rd16(0xFFE7E8);
    if (random_timer-- > 0) return;
    random_timer = 119;
    for (i = 32; i < 1024; i++) {
        int now;
        if (g2_cell[i] != 15) continue;
        r = r * 1103 + 12345 + i;                        /* a hash of the counter: same everywhere */
        if (((r >> 5) & 31) <= 15) continue;
        now = rd8(0xFFE246 + (uint32_t)i);
        if (now == 0x09) set_cell(c, i, 0x00);
        else if (now == 0x00 && !player_on(i)) set_cell(c, i, 0x09);
    }
}

/* Put a hero on a cell the way Gauntlet 4's own placement does (0x22E8): position +2/+4, and the
   collision grid $FFC246 (long per cell: record | 0x80000000, back-pointer at +$12) moved along,
   so no stale solid cell stays behind. */
static void move_hero(uint32_t pl, int cell)
{
    uint32_t old = rd32(pl + 0x12), now = 0xFFC246 + 4u * (uint32_t)cell;
    if (old >= 0xFFC246 && old < 0xFFD246 && rd32(old) == (pl | 0x80000000u)) wr32(old, 0);
    wr16(pl + 2, (uint16_t)((cell & 31) * 16)); wr16(pl + 4, (uint16_t)((cell >> 5) * 16));
    if (!rd32(now)) wr32(now, pl | 0x80000000u);
    wr32(pl + 0x12, now);
}

/* Transportability (Gauntlet II 0x42744 -> 0x4FEB2): a hero holding it who walks into a wall comes
   out on the cell beyond, in the direction pushed (diagonals too), as often as wanted until the
   level ends -- unless that cell is the top row, not floor, or taken by anything. Checked after
   the VBlank (pads read, logic not yet run): the hero must stand square on a cell, against it. */
static int is_wall(int code) { return code >= 0x09 && code <= 0x12; }
static void transport_step(int p)
{
    uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p;
    int x = rd16(pl + 2), y = rd16(pl + 4), pad = ~rd8(pl + 0x22) & 0x0F, dx = 0, dy = 0, cx, cy, wall, beyond;
    if (pad & 0x01) dy = -1; if (pad & 0x02) dy = 1; if (pad & 0x04) dx = -1; if (pad & 0x08) dx = 1;
    static uint32_t last[4];
    uint32_t pos = (uint32_t)x << 16 | (uint32_t)y, was = last[p];
    last[p] = pos;
    if (!dx && !dy) return;
    if (pos != was) return;                                    /* only when the wall stopped the hero */
    if ((dx && (x & 15)) || (dy && (y & 15))) return;          /* not yet square against the wall */
    cx = (x >> 4) & 31; cy = (y >> 4) & 31;
    if ((!dx && (x & 15)) || (!dy && (y & 15))) return;        /* half across a cell sideways */
    if (!rd8(0xFFE7B6) && (cx + 2 * dx < 0 || cx + 2 * dx > 31)) return;   /* not across the maze's edge */
    if (!rd8(0xFFE7B7) && (cy + 2 * dy < 1 || cy + 2 * dy > 31)) return;   /* unless it wraps that way */
    wall = ((cy + dy) & 31) * 32 + ((cx + dx) & 31);
    beyond = ((cy + 2 * dy) & 31) * 32 + ((cx + 2 * dx) & 31);
    if (!is_wall(rd8(0xFFE246 + (uint32_t)wall))) return;
    if (beyond < 32 || rd8(0xFFE246 + (uint32_t)beyond) != 0x00 || rd32(0xFFC246 + 4u * (uint32_t)beyond)) return;
    if (g2_cell[beyond] == 2 || g2_cell[beyond] == 18) return;  /* posts, exits */
    move_hero(pl, beyond);
    if (tr_goal == 3 || tr_goal == 4) trick_performed(p, cur_frame);   /* "TRY TRANSPORTABILITY" (hint table
                                                          0x597D8; the exact condition is not traced) */
    if (getenv("G4MODDEBUG")) fprintf(stderr, "transport: player %d through (%d,%d) to (%d,%d)\n", p, wall & 31, wall >> 5, beyond & 31, beyond >> 5);
}

/* GAUNTLET III transporters (user 2026-12-08, DUNGEON 47: "a ghost is blocking the other end ... Normally, a player can
   displace an enemy with the teleporter"): a landing cell taken by a MONSTER (any object in the collision grid but a
   hero) still counts as free when the monster can be pushed onto a free floor cell beside it; push_off() moves it there
   (position + grid entry + its back-pointer +$12, as the game's own 0x513C) when the hero arrives. */
static int push_spot(int cell)                         /* the nearest free floor cell a displaced monster can walk to
                                                           from cell (over floor, crowded or not; user 2026-12-08, map 81:
                                                           "it should displace the enemy" -- a pack of them round the
                                                           transporter left no free cell beside it), or -1 */
{
    static const int ddx[8] = {1, -1, 0, 0, 1, -1, 1, -1}, ddy[8] = {0, 0, 1, -1, 1, 1, -1, -1};
    static short q[1024]; static uint8_t seen[1024];
    int head = 0, tail = 0, k;
    memset(seen, 0, sizeof seen); q[tail++] = (short)cell; seen[cell] = 1;
    while (head < tail) {
        int c0 = q[head++];
        for (k = 0; k < 8; k++) {
            int x = (c0 & 31) + ddx[k], y = (c0 >> 5) + ddy[k], n;
            if (x < 0 || x > 31 || y < 1 || y > 31) continue;
            n = y * 32 + x;
            if (seen[n] || rd8(0xFFE246 + (uint32_t)n) != 0x00 || player_on(n)) continue;
            seen[n] = 1;
            if (!rd32(0xFFC246 + 4u * (uint32_t)n)) return n;
            if (tail < 1024) q[tail++] = (short)n;
        }
    }
    return -1;
}
static int monster_on(int cell)                         /* the monster in cell's grid entry (not a hero), else 0 */
{
    uint32_t e = rd32(0xFFC246 + 4u * (uint32_t)cell), o = e & 0xFFFFFF;
    if (!e || (e & 0x80000000u) || o < 0xFF0000 || (o >= 0xFF0040 && o < 0xFF0040 + 4 * 0x2C4)) return 0;
    return (int)o;
}
static void push_off(int cell)
{
    uint32_t o = (uint32_t)monster_on(cell), slot = 0xFFC246 + 4u * (uint32_t)cell, e = rd32(slot), ns;
    int to;
    if (!o || (to = push_spot(cell)) < 0) return;
    ns = 0xFFC246 + 4u * (uint32_t)to;
    wr32(slot, 0); wr32(ns, e); wr32(o + 0x12, ns);
    wr16(o + 2, (uint16_t)((to & 31) * 16)); wr16(o + 4, (uint16_t)((to >> 5) * 16));
    if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld transporter: monster %06X (type %04X) pushed (%d,%d) -> (%d,%d)\n", cur_frame, o, rd16(o), cell & 31, cell >> 5, to & 31, to >> 5);
}
/* 0x6D92 transporter touch (A0 = player). Gauntlet 4 looks for another transporter; with only one
   (Gauntlet II maze 96) Gauntlet II puts the hero on a cell next to the same transporter (0x4FAD4:
   neighbour table 0x5B64A, diagonals too). Taken here: the free neighbour nearest an exit. */
static void (*orig_transporter)(M68K *);
static const int nes_ddx[8] = {1, 1, 0, -1, -1, -1, 0, 1}, nes_ddy[8] = {0, 1, 1, 1, 0, -1, -1, -1};
static int nes_side(int cx, int cy, int d)                /* GAUNTLET III: the cell on side d (0 E, then clockwise) of a
                                                           transporter if a hero can come out there (floor, nobody -- or a
                                                           monster that can be pushed aside), else -1 */
{
    int x = cx + nes_ddx[d], y = cy + nes_ddy[d];
    if (!(rd8(0xFFE7B6) || (x >= 0 && x <= 31)) || !(rd8(0xFFE7B7) || (y >= 1 && y <= 31))) return -1;
    x &= 31; y &= 31;
    {   int t = rd8(0xFFE246 + (uint32_t)(y * 32 + x));       /* anything a hero can stand on (user 2026-12-08, DUNGEON 50: the
                                                           way on is a diagonal onto a trap tile; "an item in the way: still
                                                           pick it up; an exit: still exit"): floor, exits 0x04-0x06, traps,
                                                           items and potions 0x14-0x2B -- not walls 0x09-0x13 nor doors */
        if (!y || !(t <= 0x06 || (t >= 0x14 && t <= 0x2B))) return -1; }
    if (rd32(0xFFC246 + 4u * (uint32_t)(y * 32 + x))
        && (!monster_on(y * 32 + x) || (rd16((uint32_t)monster_on(y * 32 + x)) & 0x8000))) return -1;   /* (generators, type
                                                           0x8004, stay put: blocked) */   /* a hero (or no monster) there:
                                                           taken. A monster is pushed aside (push_off), or if it
                                                           can't be, removed by Gauntlet 4's own landing 0x6FDC */
    return y * 32 + x;
}
static void tp_crowd_aid(void)                             /* test aid G4TPCROWD=x,y,frame: at that frame every free cell
                                                           round the transporter (x,y) gets a monster from elsewhere */
{
    int x = 0, y = 0, f = 0, k, m;
    if (sscanf(getenv("G4TPCROWD"), "%d,%d,%d", &x, &y, &f) != 3 || cur_frame != f) return;
    for (k = 0; k < 8; k++) {
        int cx = x + nes_ddx[k], cy = y + nes_ddy[k], cell = cy * 32 + cx;
        if (cx < 0 || cx > 31 || cy < 1 || cy > 31 || rd8(0xFFE246 + (uint32_t)cell) != 0 || rd32(0xFFC246 + 4u * (uint32_t)cell)) continue;
        for (m = 32; m < 1024; m++) {
            uint32_t o = (uint32_t)monster_on(m), e;
            if (!o || (abs((m & 31) - x) <= 1 && abs((m >> 5) - y) <= 1)) continue;
            e = rd32(0xFFC246 + 4u * (uint32_t)m);
            wr32(0xFFC246 + 4u * (uint32_t)m, 0); wr32(0xFFC246 + 4u * (uint32_t)cell, e); wr32(o + 0x12, 0xFFC246 + 4u * (uint32_t)cell);
            wr16(o + 2, (uint16_t)(cx * 16)); wr16(o + 4, (uint16_t)(cy * 16));
            fprintf(stderr, "G4TPCROWD: monster %06X -> (%d,%d)\n", o, cx, cy); break;
        }
    }
}
static int nes_tp_dir[4] = {-1, -1, -1, -1};             /* GAUNTLET III teleport under way: the way the hero walked in */
static int nes_tp_src[4];                                  /* ... and the transporter it was entered by */
/* NES bank 1 $8520 / $B097: the nearest OTHER transporter on screen with a free side, by steps across + steps down, else the
   same one. Equally near ones: the NES takes one by a value that changes with time ($0D, its colour cycle) -- here the one
   most in the direction held (hx,hy; user 2026-12-08, WATER 69: "nudge" to the far-right one), then the way walked in. */
static int nes_tp_pick(int tx, int ty, int wx, int wy, int hx, int hy)
{
    int e, k, best = ty * 32 + tx, bestd = 1 << 30, bh = 0, bw = 0;
    /* "on screen" = the NES screen (bank 1 $8E7F: camera = hero - 0x3D, clamped to 0..0x88 across / 0..0x71 down unless the
       room wraps; 8 units a cell), not Gauntlet 4's narrower view (user 2026-12-08, WATER 69: the far-right one fell out of it) */
    int camx = tx * 8 - 0x3D, camy = ty * 8 - 0x3D;
    if (!rd8(0xFFE7B6)) camx = camx < 0 ? 0 : camx > 0x88 ? 0x88 : camx;
    if (!rd8(0xFFE7B7)) camy = camy < 0 ? 0 : camy > 0x71 ? 0x71 : camy;
    for (e = 32; e < 1024; e++) {
        int ex = e & 31, ey = e >> 5, sx = (ex * 8 - camx) & 255, sy = ((ey * 8 - camy) % 240 + 240) % 240, free_ = 0, d, dh, dw;
        if (e == ty * 32 + tx || rd8(0xFFE246 + (uint32_t)e) != 0x13) continue;
        if (sx < 8 || sx >= 0x75 || sy < 0x0A || sy >= 0x6A) continue;   /* not on the NES screen ($8540-$855D) */
        for (k = 0; k < 8 && !free_; k++) free_ = nes_side(ex, ey, k) >= 0;
        if (!free_) continue;
        d = abs(ex - tx) + abs(ey - ty); dh = (ex - tx) * hx + (ey - ty) * hy; dw = (ex - tx) * wx + (ey - ty) * wy;
        if (bestd == 1 << 30 || d < bestd || (d == bestd && (dh > bh || (dh == bh && dw > bw)))) { best = e; bestd = d; bh = dh; bw = dw; }
    }
    return best;
}
/* Arcade and Record (every level set; user 2026-12-12: "most teleporters in Arcade mode only teleport players to the
   centre of the same teleporter", GII 60 "places players in the center instead of the edge"): Gauntlet 4's 0x6D92 looks
   for the nearest transporter inside the active box, then checks it is on screen (0x72F6). With ZOOM the box is the
   whole view, the on-screen check fails, the hero is blocked for ever (and the GII fallback put them beside the same
   one). Here: the nearest OTHER transporter anywhere in the maze, by square rings as Gauntlet 4 (wrap-aware), that a
   hero can come out of; ties: most in the direction held (hx,hy), then the way walked in (wx,wy). -1 = none. */
static int tp_arc[4];                                      /* this hero's teleport is an Arcade one (see nes_tp_tick) */
/* the heroes' screen box at the transporter (user 2026-12-12, G1 36: "P2 stuck on a wall in the lower-left corner" -- a
   transporter whose other end lay outside the box the game keeps every hero in: the hero was put back and stood on the
   transporter for ever). tp_box_ok: -1 = no box (free camera), else left, right, top, bottom as $FFE750 (taken in
   transporter(), inside the hero routine: zoomed, the widened box) */
static int tp_box[4][4], tp_box_on[4], tp_box_p;
static int tp_in_box(int ex, int ey)
{
    int k, px = ex * 16, py = ey * 16, *b = tp_box[tp_box_p & 3];
    if (!tp_box_on[tp_box_p & 3]) return 1;
    for (k = 0; k < 2; k++) {                            /* (9-bit wrapped, as the game compares) */
        int v = k ? py : px, lo = b[2 * k], hi = b[2 * k + 1], w = (hi - lo) & 0x1FF, o = (v - lo) & 0x1FF;
        if (o < 16 || o > w - 16) return 0;              /* (a cell in from each edge: the hero lands beside it) */
    }
    return 1;
}
static int arc_tp_range;                                  /* > 0: only transporters within that many steps (across + down) */
static int arc_tp_pick(int tx, int ty, int wx, int wy, int hx, int hy)
{
    int e, k, best = -1, bestd = 1 << 30, bh = 0, bw = 0;
    for (e = 32; e < 1024; e++) {
        int ex = e & 31, ey = e >> 5, ddx = ex - tx, ddy = ey - ty, d, dh, dw, free_ = 0;
        if (e == ty * 32 + tx || rd8(0xFFE246 + (uint32_t)e) != 0x13) continue;
        if (!tp_in_box(ex, ey)) continue;
        if (rd8(0xFFE7B6)) { if (ddx > 16) ddx -= 32; else if (ddx < -16) ddx += 32; }   /* (wrapping mazes: the short way) */
        if (rd8(0xFFE7B7)) { if (ddy > 16) ddy -= 32; else if (ddy < -16) ddy += 32; }
        if (arc_tp_range > 0 && abs(ddx) + abs(ddy) > arc_tp_range) continue;
        for (k = 0; k < 8 && !free_; k++) free_ = nes_side(ex, ey, k) >= 0;
        if (!free_) continue;
        d = abs(ddx) > abs(ddy) ? abs(ddx) : abs(ddy); dh = ddx * hx + ddy * hy; dw = ddx * wx + ddy * wy;
        if (best < 0 || d < bestd || (d == bestd && (dh > bh || (dh == bh && dw > bw)))) { best = e; bestd = d; bh = dh; bw = dw; }
    }
    return best;
}
static int arc_tp_go(M68K *c, uint32_t pl)              /* the Arcade rule below: 1 = the hero is on the way */
{
    int tx = (int)(c->d[4] & 31), ty = (int)((c->d[5] & 0x3E0) >> 5), p = (int)((pl - 0xFF0040) / 0x2C4);
    int hx = (int16_t)rd16(pl + 2) + 8, hy = (int16_t)rd16(pl + 4) + 8, dx, dy, dir = 0, k, dest;
    dx = tx * 16 + 8 - hx; dy = ty * 16 + 8 - hy;      /* the way the hero walked into it */
    dx = dx > 4 ? 1 : dx < -4 ? -1 : 0; dy = dy > 4 ? 1 : dy < -4 ? -1 : 0;
    for (k = 0; k < 8; k++) if (nes_ddx[k] == dx && nes_ddy[k] == dy) dir = k;
    tp_box_p = p; tp_box_on[p] = !rd8(0xFFE7B5) && !mods_pcam() && (int16_t)rd16(0xFF0B60) > 0;   /* (a lone hero: the box is
                                                           just the hero +-100 px and follows them -- user 2026-12-14, Q191: the
                                                           other transporter 6 cells away fell outside it) */
    for (k = 0; k < 4; k++) tp_box[p][k] = rd16(0xFFE750 + 2u * (uint32_t)k) & 0x1FF;
    dest = arc_tp_pick(tx, ty, nes_ddx[dir], nes_ddy[dir], 0, 0);
    if (dest >= 0) {                                  /* (none: the lone-transporter rules below) */
        wr16(pl + 0x138, 0x2C);
        nes_tp_dir[p] = dir; nes_tp_src[p] = ty * 32 + tx; tp_arc[p] = 1;
        wr16(pl + 0xAE, (uint16_t)(dest & 31)); wr16(pl + 0xB0, (uint16_t)(dest >> 5)); wr16(pl + 0xB2, 0x30);
        c->d[0] |= 0x8000;                            /* not blocked */
        { M68K save = *c; c->d[1] = 0x30; JSR(c, 0x006E5E, 0x01F616); JSR(c, 0x006E64, 0x01CC02); JSR(c, 0x006E6A, 0x00F9D0);
          save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save; }
        if (getenv("G4MODDEBUG")) fprintf(stderr, "transporter (%d,%d) -> (%d,%d): player %d, walked in going %d\n", tx, ty, dest & 31, dest >> 5, p, dir);
        return 1;
    }
    return 0;
}
static void transporter(M68K *c)
{
    uint32_t pl = c->a[0];
    if (pl >= 0xFF0040 && pl < 0xFF0040 + 4 * 0x2C4) {        /* count a use once per visit */
        static long last[4]; int p = (int)((pl - 0xFF0040) / 0x2C4);
        if (cur_frame - last[p] > 30) { tc_transport[p]++; room_transports++; }
        last[p] = cur_frame;
    }
    int i, n = 0, me = -1, best = -1, bestd = 1 << 30;
    if (getenv("G4TPDBG")) fprintf(stderr, "f%ld transporter call: pl %06X d4 %X d5 %X B2 %d 16A %d mode %d\n", cur_frame, pl, c->d[4], c->d[5], rd16(pl + 0xB2), rd8(pl + 0x16A), rd16(0xFFE838));
    {   uint16_t mode = rd16(0xFFE838);
        int arc_ok = mods_enabled && !mods_quest_nes() && pl >= 0xFF0040 && pl < 0xFF0040 + 4 * 0x2C4
            && !rd16(pl + 0xB2) && !rd8(pl + 0x16A) && !getenv("G4OLDTP");   /* (G4OLDTP: test aid, Gauntlet 4's rule) */
        if (arc_ok && (mode == 0 || mode == 3) && arc_tp_go(c, pl)) return;
        if (arc_ok && mode == 1) {                        /* GAUNTLET IV's Quest (user 2026-12-14, Castle floor 9 = Q191:
                                                           "the top-right teleporter will not transport to the top-left"):
                                                           Gauntlet 4's own choice first; it blocks when the cell beyond the
                                                           other transporter, the way the hero walked in, is not plain floor
                                                           (there a NO MAGIC tile 03) -> then the Arcade rule (nearest
                                                           other one, out on any free side) */
            arc_tp_range = 16;                            /* (user 2026-12-16, Q179 = Wind 7F: the far upper-right one sent the
                                                           hero to the upper-left, 18 steps away -- Gauntlet 4's 0x6D92 searches
                                                           16 rings only, so there it does nothing; the fallbacks keep to that) */
            if (mods_zoom_now() > 1000 || mods_pcam()) {  /* ZOOM / player cameras (user 2026-12-14, Q191 again, SEE ENTIRE
                                                           MAP): Gauntlet 4's rule then "goes" but its on-screen check puts
                                                           the hero back on the same transporter for ever -> the Arcade rule
                                                           only, as Arcade/Record do */
                int r = arc_tp_go(c, pl);
                if (getenv("G4TPDBG")) fprintf(stderr, "f%ld quest transporter (zoomed): arcade rule -> %d\n", cur_frame, r);
                if (r) { arc_tp_range = 0; return; }
            }
            arc_tp_range = 0;
            orig_transporter(c);
            if (getenv("G4TPDBG")) fprintf(stderr, "f%ld quest transporter: G4 d0 %X B2 %d\n", cur_frame, c->d[0], rd16(pl + 0xB2));
            if (c->d[0] & 0x8000) return;                 /* (it went) */
            {   int r; arc_tp_range = 16; r = arc_tp_go(c, pl); arc_tp_range = 0;
                if (getenv("G4TPDBG")) fprintf(stderr, "  arcade rule -> %d (box %d: %d %d %d %d)\n", r, tp_box_on[tp_box_p], tp_box[tp_box_p][0], tp_box[tp_box_p][1], tp_box[tp_box_p][2], tp_box[tp_box_p][3]); }
            return;
        }
    }
    if (!g2_active || pl < 0xFF0040 || pl >= 0xFF0040 + 4 * 0x2C4) { orig_transporter(c); return; }
    /* GAUNTLET III (the NES quest; user 2026-11-30: FOREST 34/39 "single impassable teleporters", DUNGEON 47's ring of
       eight): transporters work as on the NES, not as Gauntlet 4's (0x6D92: another one in its screen box whose far side,
       in the hero's direction, is free -- else blocked). NES bank 1 $8520: the nearest OTHER transporter on screen that
       has a free side ($A003: walls, objects and heroes count as taken), else the SAME one; arrival $8444: out on the
       side the hero was walking to, else the next free side (offsets 0, +1, -1, +2, -2, +3, -3, +4 in 45-degree steps,
       table $846F). Ties between equally near ones: the one most in the hero's direction. */
    if (mods_quest_nes() && !rd16(pl + 0xB2) && !rd8(pl + 0x16A)) {
        /* (user 2026-12-08, DUNGEON 50: "no teleporting animation and delay, which would have given the player time to press
           in a direction" -- the hero now goes through Gauntlet 4's own teleport (as 0x6E4A..0x6E64: destination $AE/$B0,
           48-frame countdown $B2, sound, 0x1CC02, 0xF9D0); the side is chosen half-way, in nes_tp_tick) */
        int tx = (int)(c->d[4] & 31), ty = (int)((c->d[5] & 0x3E0) >> 5), p = (int)((pl - 0xFF0040) / 0x2C4);
        int hx = (int16_t)rd16(pl + 2) + 8, hy = (int16_t)rd16(pl + 4) + 8, dx, dy, dir = 0, k, dest, ok = 0;
        wr16(pl + 0x138, 0x2C);                               /* as 0x6D92 (standing on a transporter) */
        dx = tx * 16 + 8 - hx; dy = ty * 16 + 8 - hy;          /* the way the hero walked into it */
        dx = dx > 4 ? 1 : dx < -4 ? -1 : 0; dy = dy > 4 ? 1 : dy < -4 ? -1 : 0;
        for (k = 0; k < 8; k++) if (nes_ddx[k] == dx && nes_ddy[k] == dy) dir = k;
        dest = nes_tp_pick(tx, ty, nes_ddx[dir], nes_ddy[dir], 0, 0);
        for (k = 0; k < 8 && !ok; k++) ok = nes_side(dest & 31, dest >> 5, k) >= 0;
        if (!ok) { c->d[0] &= ~0x8000u; return; }             /* boxed in: blocked, as Gauntlet 4 */
        nes_tp_dir[p] = dir; nes_tp_src[p] = ty * 32 + tx;
        wr16(pl + 0xAE, (uint16_t)(dest & 31)); wr16(pl + 0xB0, (uint16_t)(dest >> 5)); wr16(pl + 0xB2, 0x30);
        c->d[0] |= 0x8000;                                    /* not blocked */
        { M68K save = *c; c->d[1] = 0x30; JSR(c, 0x006E5E, 0x01F616); JSR(c, 0x006E64, 0x01CC02); JSR(c, 0x006E6A, 0x00F9D0);
          save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save; }
        if (getenv("G4MODDEBUG")) fprintf(stderr, "NES transporter (%d,%d) -> (%d,%d): player %d, walked in going %d\n", tx, ty, dest & 31, dest >> 5, p, dir);
        return;
    }
    for (i = 32; i < 1024; i++) if (rd8(0xFFE246 + (uint32_t)i) == 0x13) { n++; me = i; }
    if (n != 1) {
        /* Gauntlet 4's rule first (another transporter in the screen box); when it finds none it BLOCKS, and a
           transporter in a corridor or crossroads walls it off (user 2026-12-02, GII 60: the one at (19,16), the pair
           far up at (24,7)/(26,7)). Then: out of the same one, straight on, else to a side, else back -- the four
           sides only (user: "above, below, or to the sides"). Game state only (lockstep). */
        static const int sx4[4] = {1, 0, -1, 0}, sy4[4] = {0, 1, 0, -1};
        static const int ord4[4] = {0, 1, 3, 2};
        int tx = (int)(c->d[4] & 31), ty = (int)((c->d[5] & 0x3E0) >> 5), p = (int)((pl - 0xFF0040) / 0x2C4);
        int dx = tx * 16 + 8 - ((int16_t)rd16(pl + 2) + 8), dy = ty * 16 + 8 - ((int16_t)rd16(pl + 4) + 8), d4, k;
        orig_transporter(c);
        if ((c->d[0] & 0x8000) || rd8(0xFFE246 + (uint32_t)(ty * 32 + tx)) != 0x13) return;   /* it went somewhere */
        d4 = abs(dx) >= abs(dy) ? (dx >= 0 ? 0 : 2) : (dy >= 0 ? 1 : 3);   /* the way the hero walked into it */
        for (k = 0; k < 4; k++) {
            int d = (d4 + ord4[k]) & 3, x = tx + sx4[d], y = ty + sy4[d], cell;
            if ((!rd8(0xFFE7B6) && (x < 0 || x > 31)) || (!rd8(0xFFE7B7) && (y < 1 || y > 31))) continue;
            x &= 31; y &= 31; cell = y * 32 + x;
            if (!y || rd8(0xFFE246 + (uint32_t)cell) != 0x00 || rd32(0xFFC246 + 4u * (uint32_t)cell)) continue;
            teleport_to[p] = cell + 1;                        /* applied after the next VBlank (as below) */
            c->d[0] |= 0x8000;                                /* not blocked */
            wr16(pl + 0x138, 0x2C);
            { M68K s2 = *c; c->d[1] = 0x30; JSR(c, 0x01EF06, 0x01F616); s2.a[7] = c->a[7]; s2.a[6] = c->a[6]; *c = s2; }   /* G4's transporter sound */
            if (getenv("G4MODDEBUG")) fprintf(stderr, "transporter (%d,%d): none in view, player %d out at (%d,%d)\n", tx, ty, p, x, y);
            return;
        }
        return;                                               /* boxed in: blocked */
    }
    for (i = 0; i < 9; i++) {
        int x = ((me & 31) + i % 3 - 1) & 31, y = ((me >> 5) + i / 3 - 1) & 31, cell = y * 32 + x, e, d;
        if (i == 4 || y == 0 || rd8(0xFFE246 + (uint32_t)cell) != 0x00) continue;
        for (e = 32; e < 1024; e++) {
            int t = rd8(0xFFE246 + (uint32_t)e), dx = (e & 31) - x, dy = (e >> 5) - y;
            if (t != 0x04) continue;                                      /* exits (G2 10/11 -> 04) */
            d = dx * dx + dy * dy;
            if (d < bestd) { bestd = d; best = cell; }
        }
    }
    wr16(pl + 0x138, 0x2C);
    if (getenv("G4MODDEBUG")) fprintf(stderr, "lone transporter: player %d -> cell (%d,%d)\n", (int)((pl - 0xFF0040) / 0x2C4), best & 31, best >> 5);
    if (best >= 0) teleport_to[(pl - 0xFF0040) / 0x2C4] = best + 1;   /* applied after the next VBlank: the
                                                                     movement code writes the position back */
}

/* 0x6E98 (per frame while a hero's teleport countdown $B2 runs; at 0x18 it puts the hero beside $AE/$B0 on the side the
   pad $1F points to (table 0x26C7E; none held = below), clearing any monster there (0x6FDC). GAUNTLET III: half-way the
   side is chosen the NES way -- the direction held now (diagonals too), else the way the hero walked in, then the next
   free side (0, +1, -1, +2, ...) -- a monster there is pushed aside, and $1F is set to that side for the original. */
static void (*orig_tp_tick)(M68K *);
static void nes_tp_tick(M68K *c)
{
    static const int order[8] = {0, 1, -1, 2, -2, 3, -3, 4};
    static const uint8_t side_pad[8] = {13, 14, 11, 7, 9, 5, 10, 6};   /* G4 side 0 S 1 N 2 W 3 E 4 SW 5 SE 6 NW 7 NE -> pad */
    uint32_t pl = c->a[0]; int p = (int)((pl - 0xFF0040) / 0x2C4), k, o = -1, dir, padv, hx = 0, hy = 0, g, keep;
    if (pl < 0xFF0040 || p > 3 || nes_tp_dir[p] < 0 || rd16(pl + 0xB2) != 0x19 || !(mods_quest_nes() || tp_arc[p])) {
        if (pl >= 0xFF0040 && p <= 3 && rd16(pl + 0xB2) <= 0x18) { nes_tp_dir[p] = -1; tp_arc[p] = 0; }
        orig_tp_tick(c); return;
    }
    padv = ~rd8(pl + 0x1F) & 15;                           /* held now (active low): U1 D2 L4 R8 */
    if ((padv & 3) == 1) hy = -1; else if ((padv & 3) == 2) hy = 1;
    if ((padv & 12) == 4) hx = -1; else if ((padv & 12) == 8) hx = 1;
    dir = nes_tp_dir[p];
    if (hx || hy) for (k = 0; k < 8; k++) if (nes_ddx[k] == hx && nes_ddy[k] == hy) dir = k;
    {   int dest = rd16(pl + 0xB0) * 32 + rd16(pl + 0xAE), src = nes_tp_src[p];
        if (hx || hy) {                                    /* held now: it may pick between equally near ones */
            int nd = tp_arc[p] ? (tp_box_p = p, arc_tp_pick(src & 31, src >> 5, nes_ddx[nes_tp_dir[p]], nes_ddy[nes_tp_dir[p]], hx, hy))
                               : nes_tp_pick(src & 31, src >> 5, nes_ddx[nes_tp_dir[p]], nes_ddy[nes_tp_dir[p]], hx, hy), j, ok = 0;
            for (j = 0; j < 8 && !ok && nd >= 0; j++) ok = nes_side(nd & 31, nd >> 5, j) >= 0;
            if (ok && nd != dest) {
                if (getenv("G4MODDEBUG")) fprintf(stderr, "NES transporter: held %d,%d -> (%d,%d) instead of (%d,%d)\n", hx, hy, nd & 31, nd >> 5, dest & 31, dest >> 5);
                dest = nd; wr16(pl + 0xAE, (uint16_t)(dest & 31)); wr16(pl + 0xB0, (uint16_t)(dest >> 5));
            }
        }
        for (k = 0; k < 8 && o < 0; k++) {
            int d = (dir + order[k] + 8) & 7;
            o = nes_side(dest & 31, dest >> 5, d);
            if (o >= 0) dir = d;
        }
        if (o < 0) { orig_tp_tick(c); nes_tp_dir[p] = -1; tp_arc[p] = 0; return; }   /* filled up meanwhile: Gauntlet 4's own choice */
        push_off(o);
        for (g = 0; g < 8; g++)                             /* G4's side numbering (0x6FBC/0x6FCC) */
            if ((int16_t)rd16(0x6FBC + 2 * g) == nes_ddx[dir] && (int16_t)rd16(0x6FCC + 2 * g) == nes_ddy[dir]) break;
        keep = rd8(pl + 0x1F);
        wr8(pl + 0x1F, (uint8_t)((keep & 0xF0) | side_pad[g & 7]));
        {   int t0 = rd8(0xFFE246 + (uint32_t)o);
            orig_tp_tick(c);                                /* (it places the hero and runs the touch check 0x67BE there: an
                                                               item is picked up, a trap set off, an exit taken) */
            if (getenv("G4MODDEBUG")) fprintf(stderr, "NES transporter: landing cell code %02X -> %02X, hero at %d,%d\n", t0, rd8(0xFFE246 + (uint32_t)o),
                (int16_t)rd16(pl + 2), (int16_t)rd16(pl + 4)); }
        wr8(pl + 0x1F, (uint8_t)keep);
        if ((((int16_t)rd16(pl + 4) + 8) >> 4 & 31) * 32 + (((int16_t)rd16(pl + 2) + 8) >> 4 & 31) != o)
            teleport_to[p] = o + 1;                         /* (only if the original settled elsewhere, e.g. a side off screen;
                                                               after the next VBlank, as the other jumps) */
        if (getenv("G4MODDEBUG")) fprintf(stderr, "NES transporter: player %d out at (%d,%d), side %d (held %x)\n", p, o & 31, o >> 5, dir, padv);
    }
    nes_tp_dir[p] = -1; tp_arc[p] = 0;
}

/* 0x6BFE exit touch (A0 = player, D1 = tile code x 4, D4/D5 = cell x / y*32): Gauntlet 4 sends
   exits 05/06 to level 4/8 by setting the level counter to D1 - 0x11. Gauntlet II's "exit to 6"
   (maze 1) is an exit 04 the level file marks; D1 = 0x10 + 6 makes it lead to level 6. */
static void (*orig_exit)(M68K *);
static void exit_touch(M68K *c)
{
    int cell = (int)((c->d[5] & 0x3E0) | (c->d[4] & 31));
    if (g2_active && g2_cell[cell] != 29 && c->a[0] >= 0xFF0040 && c->a[0] < 0xFF0040 + 4 * 0x2C4) {
        int p = (int)((c->a[0] - 0xFF0040) / 0x2C4);
        if (in_room) { if (!room_done) room_exit(p); }
        else if (room_pending < 0 && (getenv("G4SECRETNEXT") || (goal_active() && ((trick_hero == p && trick_timer > 0) || exit_goal_met(p))))) {   /* (G4SECRETNEXT: test aid, any exit) */
            room_pending = p;
            snprintf(banner, sizeof banner, "SECRET TRICK! SECRET ROOM NEXT"); banner_until = cur_frame + 150;
            if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld player %d earns a treasure room (goal %d)\n", cur_frame, p, tr_goal);
        }
    }
    if (g2_active && g2_cell[cell] == 29) {               /* a fake exit: nothing happens */
        if (!fake_cool) {
            snprintf(banner, sizeof banner, "FAKE EXIT"); banner_until = cur_frame + 90;
            {   static uint32_t fooled_rec = 0xFFFFFFFFu;   /* arcade 0x4C46C: "fooled you!" once a maze */
                if (fooled_rec != g2_cell_rec) { fooled_rec = g2_cell_rec; g2_say(134); } }
            if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld fake exit at (%d,%d)\n", cur_frame, cell & 31, cell >> 5);
        }
        fake_cool = 30;
        return;
    }
    if (getenv("G4MODDEBUG")) fprintf(stderr, "exit touch: d1=%X d4=%X d5=%X cell (%d,%d) feature %d\n", c->d[1] & 0xFFFF, c->d[4] & 0xFFFF, c->d[5] & 0xFFFF, cell & 31, cell >> 5, g2_cell[cell]);
    if (g2_active && g2_cell[cell] == 18) { c->d[1] = (c->d[1] & 0xFFFF0000u) | 0x16; g2o_exit6 = 1; }   /* (drawn with
                                                       Gauntlet 4's "EXIT TO 8" tile, code 06: see map_remap) */
    orig_exit(c);
}

/* Reflective shots: Gauntlet 4 already bounces the Wizard's shots off walls (record +$EC, set for
   hero 2 at 0x8406; on a wall 0x88F6 bounces when it is set, counting in +$F2, else the shot dies).
   A hero holding the amulet gets +$EC too (mods_after_vblank); as in Gauntlet II (0x4B4B0, counter
   $9048BE = 4 per shot) such a shot bounces at most 4 times. */
static void (*orig_shot_bounce)(M68K *);
static void shot_bounce(M68K *c)
{
    uint32_t pl = c->a[0];
    if (level_set_g2 && pl >= 0xFF0040 && pl < 0xFF0040 + 4 * 0x2C4) {
        int p = (int)((pl - 0xFF0040) / 0x2C4), bounces = (int16_t)rd16(pl + 0xF2);
        /* end the shot instead of bouncing: after 4 bounces, or when it meets a wall before it has
           moved at all (fired point-blank: Gauntlet 4's bounce would leave it stuck there for ~2 s,
           blocking the next shot) */
        int stop = reflect[p] && p != 2 && (bounces >= 4 || (bounces == 0 && (int16_t)rd16(pl + 0x76) <= 0));
        if (getenv("G4MODDEBUG")) fprintf(stderr, "shot of player %d hits a wall: bounces so far %d%s\n", p, bounces, stop ? " -> ends" : "");
        if (stop) { wr8(pl + 0xEC, 0); orig_shot_bounce(c); wr8(pl + 0xEC, 0xFF); return; }
        if (reflect[p]) g2_fx(44);                       /* shot reflects (sound test 044) */
    }
    orig_shot_bounce(c);
}

/* Super shots (Gauntlet II: 11 per amulet at $905F68, one used per shot 0x537F6; full power and the
   shot flies on through what it destroys, 0x4B000 / 0x4BD94 -- Death excepted). Gauntlet 4 checks
   a hero's shot against the objects around it in 0x8FF0 (A0 = hero, D2/D3 = shot position, A3 = the
   collision grid, +$224 = shot size) and, on a hit, takes the hero's damage from the target's
   health byte +$16 (0x9310), the shot then ending (D1 = -1). With super shots: every monster or
   generator the shot touches gets health 0 first, so the hit destroys it (normal score); those not
   hit get their health back; after a kill the shot carries on (D1 = 0). */
static int is_super_target(uint32_t o)
{
    int t = rd16(o);
    if (!t || o < 0xFF0000) return 0;
    if (t & 0x8000) return 1;                            /* generators */
    t &= 0xFF;
    return t >= 0x04 && t <= 0x14;                       /* monsters; not Death (0x18) or items (0x20+) */
}
static void (*orig_shot_objects)(M68K *);
static void shot_objects_g2(M68K *c);
static void shot_players(uint32_t pl, int sx, int sy, M68K *c)   /* shots between players (see pvp_rule) */
{
    int p = (int)((pl - 0xFF0040) / 0x2C4), q, size = (int16_t)rd16(pl + 0x224);
    for (q = 0; q < 4; q++) {
        uint32_t ql = 0xFF0040 + 0x2C4u * (uint32_t)q; int dx, dy, hp;
        if (q == p || (hp = (int)rd16(ql + 0xB8)) <= 0 || invuln[q]) continue;
        dx = (((int)rd16(ql + 2) - sx) + 256) & 511; dx -= 256;
        dy = (((int)rd16(ql + 4) - sy) + 256) & 511; dy -= 256;
        if (dx >= size || dx <= -16 || dy >= size || dy <= -16) continue;
        tc_hit[q]++;                                   /* secret trick 9 ("DON'T GET HIT") */
        if (pvp_rule & 1) { stun_timer[q] += 40; if (stun_timer[q] > 90) stun_timer[q] = 90; }
        else { hp -= 2; if (hp < 0) hp = 0; wr16(ql + 0xB8, (uint16_t)hp); }
        c->d[1] = 0xFFFFFFFFu;                           /* the shot ends */
        if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld player %d's shot %s player %d\n", cur_frame, p, pvp_rule & 1 ? "stuns" : "hurts", q);
        return;
    }
}
static void shot_objects(M68K *c)
{
    uint32_t pl = c->a[0]; int sx = (int)(c->d[2] & 0x1FF), sy = (int)(c->d[3] & 0x1FF), k;
    shot_objects_g2(c);
    if (level_set_g2 && g2_active && pl >= 0xFF0040 && pl < 0xFF0040 + 4 * 0x2C4)   /* the arcade legend: */
        for (k = 0; k < n_it; k++) {                   /* shooting IT stuns it (and the shot ends) */
            int dx = ((it_obj[k].x + 8 - sx + 256) & 511) - 256, dy = ((it_obj[k].y + 8 - sy + 256) & 511) - 256;
            if (dx > -12 && dx < 12 && dy > -12 && dy < 12) {
                it_obj[k].stun = 120; c->d[1] = 0xFFFFFFFFu;
                if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld IT %d stunned by a shot\n", cur_frame, k);
                break;
            }
        }
    if (pvp_rule && level_set_g2 && g2_active && pl >= 0xFF0040 && pl < 0xFF0040 + 4 * 0x2C4)
        shot_players(pl, sx, sy, c);
}
static void shot_objects_g2(M68K *c)
{
    uint32_t pl = c->a[0], obj[9]; uint8_t hp[9]; int n = 0, k, p, killed = 0;
    if (!level_set_g2 || !g2_active || pl < 0xFF0040 || pl >= 0xFF0040 + 4 * 0x2C4) { orig_shot_objects(c); return; }
    p = (int)((pl - 0xFF0040) / 0x2C4);
    if (super_shots[p] <= 0) {                           /* food shot? (secret trick 5) */
        uint32_t food[9], potion[9]; int nf = 0, np = 0, sx = (int)(c->d[2] & 0x1FF), sy = (int)(c->d[3] & 0x1FF), cx = sx >> 4, cy = sy >> 4;
        for (k = 0; k < 9; k++) {
            int x = (cx + k % 3 - 1) & 31, y = (cy + k / 3 - 1) & 31, code = rd8(0xFFE246 + (uint32_t)(y * 32 + x));
            uint32_t e = rd32(0xFFC246 + 4u * (uint32_t)(y * 32 + x)), o = e & 0xFFFFFF;
            if (e && !(e & 0x80000000u) && rd16(o) == 0x0020 && (code == 0x22 || code == 0x25)) food[nf++] = o;
            if (e && !(e & 0x80000000u) && rd16(o) == 0x0020 && (code == 0x23 || code == 0x24)) potion[np++] = o;
        }
        if (getenv("G4SHOTLOG")) fprintf(stderr, "f%ld shot at (%d,%d): %d food nearby, poison %06X\n", cur_frame, cx, cy, nf, poison_obj);
        orig_shot_objects(c);
        if (poison_obj && poison_gone()) {             /* shot the poison: monsters slowed (GAUNTLET III: see mods_after_vblank) */
            slow_timer = 600;
            snprintf(banner, sizeof banner, "SHOOTING POISON SLOWS MONSTERS"); banner_until = cur_frame + 150;
            if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld poison shot: monsters slowed\n", cur_frame);
            return;
        }
        for (k = 0; k < nf; k++) if (!rd16(food[k])) {
            tc_food_shot[p]++;
            if (cur_frame - g2_hint_said > 2 && !g2_rnd(3, 1)) {   /* (arcade 0x4B964: 1 in 3; not with the hint) */
                if (!g2_rnd(5, 2)) g2_say(36);         /* "someone shot the food" */
                else { g2_say_hero(p); g2_say(113); }   /* "<hero> shot the food" */
            }
        }
        for (k = 0; k < np; k++) if (!rd16(potion[k]) && cur_frame - g2_hint_said > 2) {   /* arcade 0x4BAB2 */
            if (!g2_rnd(4, 3)) g2_say(97);             /* "you just shot the potion" */
            else { g2_say_hero(p); g2_say(118); }       /* "<hero> shot the potion!" */
            break;
        }
        return;
    }
    {
        int sx = (int)(c->d[2] & 0x1FF), sy = (int)(c->d[3] & 0x1FF), size = (int16_t)rd16(pl + 0x224);
        int cx = sx >> 4, cy = sy >> 4;
        for (k = 0; k < 9; k++) {
            int x = (cx + k % 3 - 1) & 31, y = (cy + k / 3 - 1) & 31, dx, dy;
            uint32_t e = rd32(0xFFC246 + 4u * (uint32_t)(y * 32 + x)), o = e & 0xFFFFFF;
            if (!e || (e & 0x80000000u) || !is_super_target(o)) continue;
            dx = (((int)rd16(o + 2) - sx) + 256) & 511; dx -= 256;    /* the game's own test (0x9012) */
            dy = (((int)rd16(o + 4) - sy) + 256) & 511; dy -= 256;
            if (dx >= size || dx <= -16 || dy >= size || dy <= -16) continue;
            obj[n] = o; hp[n] = rd8(o + 0x16); wr8(o + 0x16, 0); n++;
        }
    }
    orig_shot_objects(c);
    for (k = 0; k < n; k++) {
        if (!rd16(obj[k])) killed = 1;                   /* destroyed: its record was freed */
        else wr8(obj[k] + 0x16, hp[k]);                  /* not the one hit: health back */
    }
    if (killed && (c->d[1] & 0xFF)) c->d[1] &= 0xFFFFFF00u; /* the super shot flies on */
}

/* Repulsiveness (Gauntlet II: timer $905F38, 908/1208/608/908 frames by hero; flag 0x200 of
   $9048E0): monsters run from the hero. Gauntlet 4's monster routines (one per kind) each pick the
   nearest hero in the active list $FF0B50 (skipping heroes with +$A6 set) and steer towards it
   (0xAAD0: distance -> direction byte +$18). While such a routine runs for a monster whose nearest
   hero is repulsive, that hero is shown at the point mirrored through the monster, so it steers
   away; the real position is put back at once. */
/* Super sorcerers (Gauntlet II 0x1A, "SHOOT SUPER SORCEROR"): Gauntlet 4 sorcerers (they blink in
   and out) that also throw fireballs. Gauntlet 4's only thrower is the demon (0xC8E4: a free slot of
   the first 4 in the projectile list $FFA834, 0x1C bytes each; direction 0-7 = down up left right,
   down-left down-right up-left up-right; start offset tables 0xC994/0xC9A4, speed 0xC9B4); the
   same is done for a super sorcerer after its own routine, every 90 frames (assumed) when a hero
   is within 8 cells, aimed in the nearest of the 8 directions. */
/* Their look: in the arcade a super sorcerer is the plain sorcerer picture (0x13A2^0x800, colour 11).
   The port gives it a light maroon tint (user's choice, 2026-11-21) so it is just distinguishable:
   the screen boxes of the living super sorcerers, for the host to tint the
   monster pixels inside (display only). World position +2/+4 minus the camera, like 0x1BA06. */
/* The mugger's look (user, 2026-11-22: the arcade's own pictures): while a mugger is out, the host
   draws g2_sprites.bin picture 90 + 3 * direction + frame in a 24x24 box over Gauntlet 4's thief
   (whose sprite is hidden there). Direction from its movement (N NE E SE S SW W NW), walking
   frames 0 1 2 1 while it moves. Returns 1 and the box (x0, y0 on screen) and the picture's pixels. */
static int mugger;                                     /* (used by the thief code below) */
int mods_mugger_box(int *x0, int *y0, const uint8_t **rgba)
{
    static int lastx = -1, lasty = -1, dir = 4, step; static long seen = -1;
    int sx, sy, x, y, k;
    uint32_t t = 0xFFA362;
    if (!mugger || !level_set_g2 || !g2_active || !rd16(t) || cur_frame - play_frame > 600) { lastx = -1; return 0; }
    x = rd16(t + 2); y = rd16(t + 4);
    if (seen != cur_frame) {                           /* once a frame: its direction and walking frame */
        seen = cur_frame;
        if (lastx >= 0 && (x != lastx || y != lasty)) {
            int dx = ((x - lastx + 0x100) & 0x1FF) - 0x100, dy = ((y - lasty + 0x100) & 0x1FF) - 0x100;
            static const int d8[3][3] = {{7, 0, 1}, {6, 4, 2}, {5, 4, 3}};   /* [dy+1][dx+1] */
            dir = d8[(dy > 0) - (dy < 0) + 1][(dx > 0) - (dx < 0) + 1];
            step++;
        }
        lastx = x; lasty = y;
    }
    {   static const int cyc[4] = {0, 1, 2, 1};
        if ((k = g2pic_find(90 + 3 * dir + cyc[(step >> 3) & 3])) < 0) return 0; }
    sx = ((x - (int)rd16(0xFFE740)) & 0x1FF) + TINT_DX;
    sy = ((y - (int)rd16(0xFFE742)) & 0x1FF) + TINT_DY;
    if (sx > 0x180) sx -= 0x200;
    if (sy > 0x180) sy -= 0x200;
    *x0 = sx - 4; *y0 = sy - 8;                         /* 24x24 over its 16x16 square, feet at the bottom */
    *rgba = g2pic[k].px;
    if (getenv("G4THIEFLOG") && cur_frame % 10 == 0 && seen == cur_frame) fprintf(stderr, "f%ld mugger drawn: picture %d at %d,%d\n", cur_frame, g2pic[k].id, *x0, *y0);
    return 1;
}
/* Poisoned food: Gauntlet II's skull flask drawn OVER the food sprite that carries it (G4 food 0x25), so
   the player can see it (user, 2026-11-26; the plane-B overlay alone was hidden under the cider). Screen
   boxes (24x24, centred on the 16x16 square) of the poisoned food in view: GAUNTLET III's list and
   Gauntlet II's extra item. */
int mods_poison_boxes(int *xy, int max, const uint8_t **rgba)
{
    int k, n = 0, pic = g2pic_find(61);
    if (pic < 0 || !level_set_g2 || !g2_active || cur_frame - play_frame > 600) return 0;
    *rgba = g2pic[pic].px;
    for (k = -1; k < n_g3_poison && n < max; k++) {
        uint32_t o = k < 0 ? poison_obj : g3_poison[k].obj; int cell = k < 0 ? poison_cell : g3_poison[k].cell, sx, sy;
        if (!o || cell < 0 || rd16(o) != 0x0020 || (rd32(0xFFC246 + 4u * (uint32_t)cell) & 0xFFFFFF) != o) continue;
        sx = ((((cell & 31) << 4) - (int)rd16(0xFFE740)) & 0x1FF) + TINT_DX;
        sy = ((((cell >> 5) << 4) - (int)rd16(0xFFE742)) & 0x1FF) + TINT_DY;
        if (sx > 0x180) sx -= 0x200;
        if (sy > 0x180) sy -= 0x200;
        if (sx < -24 || sx > 340 || sy < -24 || sy > 240) continue;
        xy[2 * n] = sx - 4; xy[2 * n + 1] = sy - 4; n++;
    }
    return n;
}
int mods_tint_boxes(int *box, int max)
{
    int k, n = 0;
    if (!level_set_g2 || !g2_active || cur_frame - play_frame > 600) return 0;
    for (k = 0; k < n_super && n < max; k++) {
        uint32_t o = super_sorc[k]; int sx, sy;
        if (rd16(o) != 0x0010) continue;               /* gone (the record is now something else) */
        sx = (((int)rd16(o + 2) - (int)rd16(0xFFE740)) & 0x1FF) + TINT_DX;
        sy = (((int)rd16(o + 4) - (int)rd16(0xFFE742)) & 0x1FF) + TINT_DY;
        if (sx > 0x180) sx -= 0x200;
        if (sy > 0x180) sy -= 0x200;
        box[5 * n] = sx - 4; box[5 * n + 1] = sy - 4; box[5 * n + 2] = sx + 28; box[5 * n + 3] = sy + 28;
        box[5 * n + 4] = rd16(o + 0x0A); n++;          /* (+$0A = the attribute word of its sprite) */
    }
    return n;
}
static void find_super_sorcerers(void)
{
    int cell;
    super_found = 1;
    for (cell = 32; cell < 1024; cell++) {
        uint32_t e = rd32(0xFFC246 + 4u * (uint32_t)cell), o = e & 0xFFFFFF;
        if (g2_cell[cell] != 24) continue;
        g2_cell[cell] = 0;
        if (e && !(e & 0x80000000u) && rd16(o) == 0x0010 && n_super < 48) { super_cool[n_super] = 60 + 7 * n_super; super_sorc[n_super++] = o; }
    }
}
/* launch a fireball from (mx,my) at the nearest hero within `range` pixels, starting `push`
   pixels out in its direction (clear of a big thrower); 0 if none was sent */
static int fireball_at_hero(int mx, int my, int range, int push)
{
    static const int dirs[8][2] = {{0, 1}, {0, -1}, {-1, 0}, {1, 0}, {-1, 1}, {1, 1}, {-1, -1}, {1, -1}};
    int p, bestd = 1 << 30, tx = 0, ty = 0, d, slot, best = 0, i;
    uint32_t b;
    for (p = 0; p < 4; p++) {
        uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p; int dx, dy;
        if ((int)rd16(pl + 0xB8) <= 0) continue;
        dx = ((rd16(pl + 2) - mx + 256) & 511) - 256; dy = ((rd16(pl + 4) - my + 256) & 511) - 256;
        d = abs(dx) + abs(dy);
        if (d < bestd) { bestd = d; tx = dx; ty = dy; }
    }
    if (bestd > range) return 0;
    for (slot = 0; slot < 4 && rd8(0xFFA834 + 0x1Cu * (uint32_t)slot); slot++) ;
    if (slot == 4) return 0;
    {   double bestdot = -1e9;                            /* nearest of the 8 directions */
        for (i = 0; i < 8; i++) {
            double l = (dirs[i][0] && dirs[i][1]) ? 1.41421 : 1.0, dot = (dirs[i][0] * tx + dirs[i][1] * ty) / l;
            if (dot > bestdot) { bestdot = dot; best = i; }
        }
    }
    b = 0xFFA834 + 0x1Cu * (uint32_t)slot;                /* as 0xC914-0xC96A */
    wr8(b, 0xFF); wr16(b + 0x12, 0); wr16(b + 0x18, 0x600); wr16(b + 0x16, 0); wr16(b + 2, 0);
    wr16(b + 0x10, (uint16_t)best);
    wr16(b + 4, (uint16_t)(((mx + dirs[best][0] * push + (int16_t)rd16(0xC994 + 2u * (uint32_t)best)) & 0x1FF) << 6));
    wr16(b + 6, (uint16_t)(((my + dirs[best][1] * push + (int16_t)rd16(0xC9A4 + 2u * (uint32_t)best)) & 0x1FF) << 6));
    wr32(b + 8, rd32(0xC9B4 + 4u * (uint32_t)best));
    wr16(b + 0xC, 2); wr16(b + 0xE, 2);
    return slot + 1;                                     /* which slot (the dragon follows its fireball) */
}
static void super_fire(uint32_t mon, int k)
{
    if (super_cool[k] > 0) { super_cool[k]--; return; }
    if (fireball_at_hero(rd16(mon + 2), rd16(mon + 4), 8 * 16, 0)) {
        super_cool[k] = 90;
        if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld super sorcerer %06X fires\n", cur_frame, mon);
    }
}

/* Gauntlet 4's pickup handlers (touch table 0x67F0; A0 = hero): counted for the secret tricks,
   the treasure room and the bonus multiplier. 0: key, 1/2: treasure, 3: food, 4: potion, 5: power potion */
static const uint32_t pickup_fn[6] = {0x00752E, 0x00765C, 0x0076CA, 0x007926, 0x007A5C, 0x007AF4};
static void (*orig_pickup_fn[6])(M68K *);
static int poison_gone(void)                           /* the poison's food object was just taken or shot */
{
    int k;
    for (k = 0; k < n_g3_poison; k++) {                 /* GAUNTLET III: one of its poisoned foods */
        uint32_t o = g3_poison[k].obj; int cell = g3_poison[k].cell;
        if (rd16(o) == 0x0020 && (rd32(0xFFC246 + 4u * (uint32_t)cell) & 0xFFFFFF) == o) continue;
        if (g2_cell[cell] == 26) g2_cell[cell] = 0;
        g3_poison[k] = g3_poison[--n_g3_poison];
        return 1;
    }
    if (!poison_obj || (rd16(poison_obj) == 0x0020 && (rd32(0xFFC246 + 4u * (uint32_t)poison_cell) & 0xFFFFFF) == poison_obj)) return 0;
    if (poison_cell >= 0 && g2_cell[poison_cell] == 26) g2_cell[poison_cell] = 0;
    poison_obj = 0; poison_cell = -1;
    return 1;
}
static void pickup_step(M68K *c, int which)
{
    uint32_t pl = c->a[0];
    uint16_t pw_before[6] = {0}; int pk;
    if (pl >= 0xFF0040 && pl < 0xFF0040 + 4 * 0x2C4) for (pk = 0; pk < 6; pk++) pw_before[pk] = rd16(pl + 0x96 + 2u * (uint32_t)pk);
    int hp_before = (pl >= 0xFF0040 && pl < 0xFF0040 + 4 * 0x2C4) ? (int)rd16(pl + 0xB8) : 0;
    uint32_t hp_full_before = (pl >= 0xFF0040 && pl < 0xFF0040 + 4 * 0x2C4) ? rd32(pl + 0xB6) : 0;
    uint32_t score_before = (pl >= 0xFF0040 && pl < 0xFF0040 + 4 * 0x2C4) ? rd32(pl + 0xC6) : 0;
    int gold_before = (pl >= 0xFF0040 && pl < 0xFF0040 + 4 * 0x2C4) ? rd16(pl + 0x12C) : 0;
    orig_pickup_fn[which](c);
    if (which == 3 && mods_enabled && rd16(0xFFE838) == 0 && pl >= 0xFF0040 && pl < 0xFF0040 + 4 * 0x2C4) {   /* HEARTY FOOD (Arcade) */
        int p = (int)((pl - 0xFF0040) / 0x2C4), lvl = shop_levels(p)[SB_START2] >> 6 & 3;
        int32_t got = (int32_t)rd32(pl + 0xB6) - (int32_t)hp_full_before;
        if (lvl && got > 0) { wr32(pl + 0xB6, (uint32_t)((int32_t)rd32(pl + 0xB6) + got * 10 * lvl / 100));
            if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld shop: player %d hearty food +%d%%: %d -> %d\n", cur_frame, p, 10 * lvl, got, got + got * 10 * lvl / 100); }
    }
    if (mods_quest_nes() && (which == 1 || which == 2) && pl >= 0xFF0040 && pl < 0xFF0040 + 4 * 0x2C4) {
        /* GAUNTLET III: treasure gives 50% more gold (user 2026-11-27: 10%, then 50%; making up for the treasure rooms, which are
           gone). G4's treasure (0x76CA) adds 1-5 + $FFE860 to +$12C; the tenths carry over between pickups. */
        static int tenths[4]; int p = (int)((pl - 0xFF0040) / 0x2C4), got = (int)rd16(pl + 0x12C) - gold_before;
        if (got > 0) {
            tenths[p] += got * 5;                        /* tenths of a coin: +50% */
            if (tenths[p] >= 10) { int add = tenths[p] / 10, g = rd16(pl + 0x12C) + add; tenths[p] %= 10;
                wr16(pl + 0x12C, (uint16_t)(g > 0xFFFF ? 0xFFFF : g)); }
            if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld player %d treasure: +%d gold, tenths %d, gold now %d\n", cur_frame, p, got, tenths[p], rd16(pl + 0x12C));
        }
    }
    if (level_set_g3 && in_room && (which == 1 || which == 2) && pl >= 0xFF0040 && pl < 0xFF0040 + 4 * 0x2C4)
        wr32(pl + 0xC6, score_before);                  /* the Atari's treasure room (0x18F4): only counted, paid at the exit */
    if (which == 3 && level_set_g3 && !mods_quest_nes() && pl >= 0xFF0040 && pl < 0xFF0040 + 4 * 0x2C4 && poison_gone()) {
        /* GAUNTLET III = the Atari game's own poisoned food ($178E -> $4261): no food. A hero with
           power-ups loses one at random (health kept); one without loses a potion if carrying any
           ($18E3) and 100 health ($42A1). Shooting it just destroys it, like food ($4A85). */
        extern int16_t g4_hero_class_tab[4];
        int p = (int)((pl - 0xFF0040) / 0x2C4), have[6], n = 0, k, hp = hp_before;
        int cls = g4_hero_class_tab[p] >= 0 ? g4_hero_class_tab[p] & 3 : p;
        for (k = 0; k < 6; k++) if (rd16(pl + 0x96 + 2u * (uint32_t)k)) have[n++] = k;
        if (n) {                                         /* as G4's thief takes one (0xF1CE): count - 1, then 0x5A8A */
            uint32_t a0 = c->a[0];
            k = have[rd16(0xFFE7E8) % n];
            wr16(pl + 0x96 + 2u * (uint32_t)k, (uint16_t)(rd16(pl + 0x96 + 2u * (uint32_t)k) - 1));
            c->a[0] = pl; JSR(c, 0x0FD020, 0x005A8A); c->a[0] = a0;
        } else {
            if (rd16(pl + 0xCE)) wr16(pl + 0xCE, (uint16_t)(rd16(pl + 0xCE) - 1));
            hp -= 100;
        }
        wr16(pl + 0xB8, (uint16_t)(hp < 0 ? 0 : hp));
        snprintf(banner, sizeof banner, "%s ATE POISONED FOOD", hero_name_tab[cls]); banner_until = cur_frame + 150;
        if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld player %d ate poisoned food: %s (health %d -> %d, potions %d, power-ups %d %d %d %d %d %d)\n", cur_frame, p,
                                          n ? "power-up lost" : "potion + 100 health lost", hp_before, (int)rd16(pl + 0xB8), rd16(pl + 0xCE),
                                          rd16(pl + 0x96), rd16(pl + 0x98), rd16(pl + 0x9A), rd16(pl + 0x9C), rd16(pl + 0x9E), rd16(pl + 0xA0));
        return;
    }
    if (which == 3 && level_set_g2 && (!level_set_g3 || mods_quest_nes()) && pl >= 0xFF0040 && pl < 0xFF0040 + 4 * 0x2C4 && poison_gone()) {
        /* (GAUNTLET III too: the NES's object 46, user 2026-11-29 "Gauntlet II poison") */
        int p = (int)((pl - 0xFF0040) / 0x2C4), hp = hp_before - 50;
        wr16(pl + 0xB8, (uint16_t)(hp < 0 ? 0 : hp));     /* poison: no food, 50 health lost */
        dizzy[p] = 600 + (int)(rd16(0xFFE7E8) % 601);   /* 10-20 seconds (user, Gauntlet II) */
        snprintf(banner, sizeof banner, "POISONED: YOU ARE DIZZY"); banner_until = cur_frame + 150;
        {   /* the arcade (0x51C9C) cries out by hero class (table 0x578DA, the same as at a death), it plays no
               effect here: Warrior 162 or 90, Valkyrie 153, Wizard 160, Elf 157 or 158 (sound test 187/135, 181,
               186, 185/188). Effect 55 belongs to SHOOTING poison (slow_sound_tick). Host rand: sound only. */
            static const short cry[4][2] = {{162, 90}, {153, 153}, {160, 160}, {157, 158}};
            if (!g2_sounds_off()) g2_say(cry[rd16(pl + 0xB4) & 3][rand() & 1]);
        }
        if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld player %d is poisoned\n", cur_frame, p);
        return;
    }
    if (!level_set_g2 || !g2_active || pl < 0xFF0040 || pl >= 0xFF0040 + 4 * 0x2C4) return;
    {
        int p = (int)((pl - 0xFF0040) / 0x2C4);
        if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld player %d picks up %s\n", cur_frame, p, which == 0 ? "a key" : which <= 2 ? "treasure" : which == 3 ? "food" : "a potion");
        switch (which) {
        case 0: case 4: tc_keypot[p]++; break;
        case 1: case 2: tc_treasure[p]++; if (in_room) room_treas[p]++; else treasure_taken(p, cur_frame); break;
        case 5: {                                        /* a power potion: "<hero> now has <power>" (0x4C8F8; sound test
                                                           141 + 145..148, 143, 144) -- counters +$96.. magic, shot
                                                           power, shot speed, fight, armor, speed */
            static const short power_clip[6] = {104, 105, 106, 107, 102, 103};
            for (pk = 0; pk < 6; pk++) if (rd16(pl + 0x96 + 2u * (uint32_t)pk) > pw_before[pk]) {
                g2_say_hero(p); g2_say(100); g2_say(power_clip[pk]); break; }
            tc_keypot[p]++; break; }
        case 3: tc_food[p]++; warn_said[p] = 0;      /* (food: the warning may come again, 0x51D2C) */
            if (food_run[p]) {                           /* 0x51AF2: the same player eats 10 in a row (2+ players):
                                                           "<hero> has eaten all the food, lately" (sound test 159) */
                if (++food_run[p] == 10 && players_in() > 1) { g2_say_hero(p); g2_say(126); }
            } else { memset(food_run, 0, sizeof food_run); food_run[p] = 1; }
            if (dizzy[p]) { dizzy[p] = 0; if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld player %d: food cures the dizziness\n", cur_frame, p); } break;
        }
    }
}
#define PICKUP_WRAP(i) static void pickup_step_##i(M68K *c) { pickup_step(c, i); }
PICKUP_WRAP(0) PICKUP_WRAP(1) PICKUP_WRAP(2) PICKUP_WRAP(3) PICKUP_WRAP(4) PICKUP_WRAP(5)
static void (*const pickup_wrap[6])(M68K *) = {pickup_step_0, pickup_step_1, pickup_step_2, pickup_step_3, pickup_step_4, pickup_step_5};

extern void (*orig_generator)(M68K *); static void generator(M68K *c);
static const uint32_t monster_fn[] = {0x00AA82, 0x00ADE0, 0x00B692, 0x00BFDE, 0x00CB82, 0x00D4DC,
                                      0x00DE46, 0x00F41C, 0x0134D0, 0x013BA6, 0x0145C4};
#define N_MONSTER_FN (sizeof monster_fn / sizeof monster_fn[0])
static void (*orig_monster_fn[N_MONSTER_FN])(M68K *);
static void monster_step_inner(M68K *c, int which);
static void monster_step(M68K *c, int which)
{
    uint32_t mon = c->a[0]; int k;
    uint16_t type = rd16(mon);
    if (monster_fn[which] == 0x00F41C) { orig_monster_fn[which](c); return; }   /* the thief's level set-up,
                                                       not a monster routine */
    if (slow_timer > 0 && (cur_frame & 1) && level_set_g2 && g2_active) return;   /* poison shot: half speed */
    monster_step_inner(c, which);
    if (level_set_g2 && g2_active && (rnd_rule & 0x7F0000) && rd16(mon) == type && mon >= 0xFF0000) {
        /* a fast-monsters random rule (see random_rule): this kind moves twice per frame */
        static const int8_t bit[N_MONSTER_FN] = {-1, 0, 1, 2, 4, 3, 6, -1, -1, -1, -1};   /* ghost grunt demon
                                                       sorcerer lobber Death, by routine */
        int b = bit[which], super = 0;
        if (which == 4) for (k = 0; k < n_super; k++) if (super_sorc[k] == mon) super = 1;
        if (super) b = -1;                              /* (the super sorcerer: never -- 0x4126A, see random_rule) */
        if (b >= 0 && (rnd_rule >> (16 + b)) & 1) {
            uint32_t a0 = c->a[0];                     /* a second step, as if the game called it again */
            c->a[0] = mon;
            monster_step_inner(c, which);
            c->a[0] = a0;
        }
    }
    if (which == 4 && level_set_g2 && g2_active && n_super && rd16(mon) == 0x0010)   /* 0xCB82: sorcerers (type
                                                       0x10; the routine table 0xA89E is indexed by type) */
        for (k = 0; k < n_super; k++) if (super_sorc[k] == mon) { super_fire(mon, k); break; }
}
static void monster_step_inner(M68K *c, int which)
{
    uint32_t mon = c->a[0], best = 0; int k, n, bestd = 0x7FFF, mx, my;
    if (!level_set_g2 || !g2_active || mon < 0xFF0000) { orig_monster_fn[which](c); return; }
    mx = rd16(mon + 2); my = rd16(mon + 4);
    n = (int16_t)rd16(0xFF0B60);
    for (k = 0; k <= n && k < 4; k++) {                  /* the hero this monster would chase */
        uint32_t h = rd32(0xFF0B50 + 4u * (uint32_t)k); int dx, dy, d;
        if (h < 0xFF0040 || h >= 0xFF0040 + 4 * 0x2C4 || rd16(h + 0xA6)) continue;
        dx = (((int)rd16(h + 2) - mx) + 256) & 511; dx -= 256;
        dy = (((int)rd16(h + 4) - my) + 256) & 511; dy -= 256;
        d = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
        if (d <= bestd) { bestd = d; best = h; }
    }
    if (it_player >= 0 && hero_alive(it_player)) {        /* someone is IT: monsters see only that hero */
        uint16_t save[4]; int q;
        for (q = 0; q < 4; q++) {
            uint32_t h = 0xFF0040 + 0x2C4u * (uint32_t)q;
            save[q] = rd16(h + 0xA6);
            if (q != it_player) wr16(h + 0xA6, 1);
        }
        best = 0xFF0040 + 0x2C4u * (uint32_t)it_player;
        if (repulse[it_player] > 0) {
            uint16_t hx = rd16(best + 2), hy = rd16(best + 4);
            wr16(best + 2, (uint16_t)((2 * mx - hx) & 0x1FF)); wr16(best + 4, (uint16_t)((2 * my - hy) & 0x1FF));
            orig_monster_fn[which](c);
            wr16(best + 2, hx); wr16(best + 4, hy);
        } else orig_monster_fn[which](c);
        for (q = 0; q < 4; q++) wr16(0xFF0040 + 0x2C4u * (uint32_t)q + 0xA6, save[q]);
        return;
    }
    if (best && repulse[(best - 0xFF0040) / 0x2C4] > 0) {
        uint16_t hx = rd16(best + 2), hy = rd16(best + 4);
        wr16(best + 2, (uint16_t)((2 * mx - hx) & 0x1FF)); wr16(best + 4, (uint16_t)((2 * my - hy) & 0x1FF));
        orig_monster_fn[which](c);
        wr16(best + 2, hx); wr16(best + 4, hy);
        return;
    }
    orig_monster_fn[which](c);
}
#define MONSTER_WRAP(i) static void monster_step_##i(M68K *c) { monster_step(c, i); }
MONSTER_WRAP(0) MONSTER_WRAP(1) MONSTER_WRAP(2) MONSTER_WRAP(3) MONSTER_WRAP(4) MONSTER_WRAP(5)
MONSTER_WRAP(6) MONSTER_WRAP(7) MONSTER_WRAP(8) MONSTER_WRAP(9) MONSTER_WRAP(10)
static void (*const monster_wrap[N_MONSTER_FN])(M68K *) = {monster_step_0, monster_step_1, monster_step_2,
    monster_step_3, monster_step_4, monster_step_5, monster_step_6, monster_step_7, monster_step_8,
    monster_step_9, monster_step_10};

/* Locked chests (Gauntlet II 0x2F: "SAVE KEYS FOR CLOSED TREASURE CHESTS"). In the map they are
   Gauntlet 4 door cells (they block heroes and shots); the host draws a chest over them. Gauntlet
   4's door bump (0x671A: key count +$CC, opens the whole run of doors through $FFE7F0) is taken
   over for them: with a key, one key is used and the chest opens into treasure, food, a red potion,
   a Death, or rarely a hidden (power) potion. Chances (user's memory): treasure 40, food 25,
   red potion 15, Death 15, hidden potion 5 %, from the game's frame counter. */
static int chest_contents(int cell)
{
    int r = getenv("G4CHEST") ? atoi(getenv("G4CHEST")) : (rd16(0xFFE7E8) * 37 + cell * 11) % 100;   /* G4CHEST: test aid */
    if (r < 40) return 0x1E;                             /* treasure */
    if (r < 65) return 0x22;                             /* food */
    if (r < 80) return 0x24;                             /* red potion */
    if (r < 95) return -1;                               /* Death */
    return 0x26 + (rd16(0xFFE7E8) + cell) % 6;           /* hidden potion (rare): a power-up */
}
/* Create a monster from a Gauntlet 4 map code at a cell, as the level loader does (0x18ED2:
   D0 = code 1tttt f ss, D6/D7 = cell x/y; record from the A6 pool, collision grid, monster lists) */
static void spawn_monster(M68K *c, int cell, int code)
{
    M68K save = *c;
    c->d[0] = (uint32_t)code; c->d[6] = (uint32_t)(cell & 31); c->d[7] = (uint32_t)(cell >> 5);
    JSR(c, 0x0067AC, 0x018ED2);
    save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save;     /* A6: the record pool, see set_cell */
}
static void (*orig_door)(M68K *);
static void door_touch(M68K *c)              /* 0x671A: a hero runs into a door cell (D0 = cell; returns
                                                D1 = 0 passable now, -1 blocked) */
{
    uint32_t pl = c->a[0]; int cell = (int)(c->d[0] & 0x3FF), what;
    if (!level_set_g2 || !g2_active || g2_cell[cell] != 22 || pl < 0xFF0040 || pl >= 0xFF0040 + 4 * 0x2C4) { orig_door(c); return; }
    {   int free_ = mods_quest_nes() && (shop_levels((int)((pl - 0xFF0040) / 0x2C4))[SB_ULT] & 0x40);   /* SHOP "UNLOCKED CHESTS"
                                                           (GAUNTLET III Quest, user 2026-12-08): no key needed, none used */
    if (!free_ && !rd16(pl + 0xCC)) {                                          /* no key: blocked */
        static long said_at = -1000;
        if (cur_frame - said_at > 240) { said_at = cur_frame; g2_say(184); }     /* "this treasure chest is locked"
                                                                                    (sound test 210), at most every 4 s */
        c->d[1] = 0xFFFFFFFFu; return;
    }
    if (!free_) wr16(pl + 0xCC, (uint16_t)(rd16(pl + 0xCC) - 1)); }
    g2_cell[cell] = 0;
    what = g2_aux[cell] ? g2_aux[cell] : chest_contents(cell);   /* GAUNTLET III: the NES chest's own contents */
    g2_aux[cell] = 0;
    if (getenv("G4MODDEBUG")) fprintf(stderr, "chest at (%d,%d) opened: %s\n", cell & 31, cell >> 5, what < 0 ? "DEATH" : "item");
    g2_fx(42);                                           /* chest opens (sound test 042) */
    set_cell(c, cell, what < 0 || what >= 0x80 ? 0x00 : what == 0x7F ? 0x04 : what);
    if (what == 0x7F) g2_cell[cell] = 29;                /* GAUNTLET III: a fake exit in the chest */
    if (what < 0) spawn_monster(c, cell, 0xA8);          /* a Death comes out */
    else if (what >= 0x80) spawn_monster(c, cell, what);
    c->d[1] = 8; JSR(c, 0x0067AC, 0x01F616);              /* the door sound */
    c->d[1] = 0;
}

/* Moveable walls (Gauntlet II 0x03, "TRY PUSHING A WALL"; 0x41C84 -> 0x4280E / 0x4293A): a hero
   stopped square against one while pushing moves it a cell further, if that cell is open floor
   with nothing on it. Holding on keeps pushing. Transportability, if held, goes first (through). */
static void push_wall(M68K *c, int p)
{
    static uint32_t last[4];
    uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p, pos;
    int x = rd16(pl + 2), y = rd16(pl + 4), pad = ~rd8(pl + 0x22) & 0x0F, dx = 0, dy = 0, wall, beyond, cx, cy;
    pos = (uint32_t)x << 16 | (uint32_t)y;
    if (pos != last[p]) { last[p] = pos; return; }              /* only when stopped */
    if (pad & 0x01) dy = -1; else if (pad & 0x02) dy = 1; else if (pad & 0x04) dx = -1; else if (pad & 0x08) dx = 1;
    if (!dx && !dy) return;
    if ((x & 15) || (y & 15)) return;
    cx = x >> 4; cy = y >> 4;
    wall = ((cy + dy) & 31) * 32 + ((cx + dx) & 31);
    beyond = ((cy + 2 * dy) & 31) * 32 + ((cx + 2 * dx) & 31);
    if (g2_cell[wall] != 23 || rd8(0xFFE246 + (uint32_t)wall) != 0x09) return;
    if (beyond < 32 || rd8(0xFFE246 + (uint32_t)beyond) != 0x00 || rd32(0xFFC246 + 4u * (uint32_t)beyond)) return;
    if (g2_cell[beyond]) return;                                /* not onto a stun tile, amulet, ... */
    set_cell(c, wall, 0x00); set_cell(c, beyond, 0x09);
    g2_cell[wall] = 0; g2_cell[beyond] = 23;
    if (getenv("G4MODDEBUG")) fprintf(stderr, "player %d pushes a wall from (%d,%d) to (%d,%d)\n", p, wall & 31, wall >> 5, beyond & 31, beyond >> 5);
    pushes_left--;
    g2_fx(43);                                           /* moving walls (sound test 043) */                                     /* secret trick 0x0F ("BE PUSHY"), judged at the exit */
    if (tr_goal == 0x0A) trick_performed(p, cur_frame);   /* "TRY PUSHING A WALL": at once (0x42846) */
}

/* The dragon (Gauntlet II 0x3C, in 18 mazes; placed only from level 12 on, 0x45E6A; set-up
   0x5496E takes the cell, the one to its right and the two above, all solid 0x8002, 0x462AE;
   "SHOOT DRAGON'S HEAD"). Here: on the first frame of play, when the level count ($FFE760) is 12
   or more, the 2x2 block becomes wall cells with the dragon drawn over them; it breathes a fireball
   at the nearest hero within 10 cells about once a second; shots at its head (the top two cells)
   wear it down -- DRAGON_HITS (14) hits -- and it leaves treasure where it lay. */
static int dragon_block(int k)                         /* k = 0..3: base, right, above, above-right */
{
    int x = dragon.cell & 31, y = dragon.cell >> 5;
    return (((y - (k >> 1)) & 31) * 32) + ((x + (k & 1)) & 31);
}
static void dragon_place(M68K *c)
{
    int i, k;
    dragon.placed = 1;
    for (i = 32; i < 1024; i++) if (g2_cell[i] == 25) break;
    if (i == 1024) return;
    g2_cell[i] = 0;
    if (rd16(0xFFE760) < 12 && !level_my && !getenv("G4DRAGONALWAYS")) return;   /* Gauntlet II: none before level 12
                                                                       (G4DRAGONALWAYS: test aid; MY MAZES: a dragon the player
                                                                       placed is always there -- user 2026-12-14) */
    dragon.cell = i; dragon.hp = DRAGON_HITS; dragon.cool = 0; dragon.breath = 0; dragon_awake = 0; dragon.fb = 0;
    dragon_state = 0; dragon_count = 0; dragon_step = 0; dragon_turn = 0; dragon_stun = 0;
    for (k = 0; k < 4; k++) g2_cell[dragon_block(k)] = 25;   /* marked first: set_cell's redraw then draws floor */
    dragon_walls = 1;
    for (k = 0; k < 4; k++) set_cell(c, dragon_block(k), 0x09);
    {   /* its facing: the side with the most open floor up to 4 cells out from its 2x2 block
           (matches the arcade in the mazes the user checked: 18, 29 E, 36 N, 40, 42 W); ties
           in the order N S W E, swapped in a mirrored maze so the choice mirrors too */
        static const int order[4] = {3, 2, 0, 1};      /* N, S, W, E as facing numbers */
        int x = i & 31, y = i >> 5, f, best = -1, o, kk, side;
        dragon_face = 0;
        for (o = 0; o < 4; o++) {
            int d = 0;
            f = order[o];
            if (g2_mirror & 1) f = f == 0 ? 1 : f == 1 ? 0 : f;
            if (g2_mirror & 2) f = f == 2 ? 3 : f == 3 ? 2 : f;
            for (kk = 1; kk <= 4; kk++) for (side = 0; side < 2; side++) {
                int cx = f == 0 ? x - kk : f == 1 ? x + 1 + kk : x + side;
                int cy = f == 2 ? y + kk : f == 3 ? y - 1 - kk : y - side;
                if (acid_free(cx, cy)) d++;
            }
            if (d > best) { best = d; dragon_face = f; }
        }
    }
    if (getenv("G4MODDEBUG")) fprintf(stderr, "dragon at (%d,%d) facing %c\n", i & 31, i >> 5, "WESN"[dragon_face]);
}
/* The dragon's look (Gauntlet II's frames, g2_sprites.bin), from its state (dragon_tick): asleep
   curled up; waking: curled, half, half, awake (16 frames each, table 0x5D508); awake: the head at
   one of four positions, back or out (breathing), from its breath pattern; turning: half-curled.
   Picture ids per facing (W E S N): head sets 2/20/30/40 (+2 x aim + out), curled 1/11/1/11, half
   10/12/10/12. The arcade's head position p (0-3) is aim p for W/E and 3 - p for S/N (their sets
   run the other way). */
static void dragon_look(int v)                         /* v: pattern value (head position << 1 | out) */
{
    static const int head[4] = {2, 20, 30, 40}, curl[4] = {1, 11, 1, 11}, half[4] = {10, 12, 10, 12};
    int pos = v >> 1;
    dragon_aim = dragon_face >= 2 ? 3 - pos : pos;
    if (dragon_state == 0) dragon_pic = curl[dragon_face];
    else if (dragon_state == 1) dragon_pic = dragon_count >= 48 ? curl[dragon_face] : dragon_count >= 16 ? half[dragon_face] : head[dragon_face] + 2 * dragon_aim;
    else if (dragon_turn > 0) dragon_pic = half[dragon_face];
    else dragon_pic = head[dragon_face] + 2 * dragon_aim + (v & 1);
}

/* The dragon's head is in one square of its 2x2 block, by facing and aim (user, from the arcade
   footage: shots hit only where the head is, and the fire comes from it). Block squares
   (dragon_block): 0 bottom-left, 1 bottom-right, 2 top-left, 3 top-right. West/east: head high
   (aim 0-1) or low (2-3) on that side; south/north: left (0-1) or right (2-3) on that edge. */
static int dragon_head(void)
{
    int low_or_right = dragon_aim >= 2;
    switch (dragon_face) {
    case 0:  return low_or_right ? 0 : 2;              /* west */
    case 1:  return low_or_right ? 1 : 3;              /* east */
    case 2:  return low_or_right ? 1 : 0;              /* south */
    default: return low_or_right ? 3 : 2;              /* north */
    }
}
/* (dragon_intro_done: defined above -- "SHOOT DRAGON'S HEAD", once per game) */
/* Breath patterns (Gauntlet II 0x5D578): 16 steps of 8 frames; each step is head position << 1 |
   breath. One of the five is picked at random each time the dragon wakes (0x5451E). */
static const uint8_t dragon_pats[5][16] = {
    {0, 1, 0, 2, 4, 6, 7, 6, 4, 2, 3, 2, 4, 5, 4, 2}, {0, 2, 4, 6, 7, 5, 3, 1, 0, 2, 4, 6, 7, 5, 3, 1},
    {0, 1, 3, 2, 4, 6, 7, 5, 4, 2, 3, 5, 4, 2, 3, 1}, {0, 2, 4, 7, 5, 3, 4, 7, 4, 2, 1, 0, 2, 4, 5, 2},
    {0, 3, 4, 7, 6, 5, 2, 1, 2, 4, 7, 5, 4, 2, 3, 1}};
/* the nearest living hero as seen from the dragon: offsets from (mx, my), in pixels */
static int dragon_nearest(int mx, int my, int *ox, int *oy)
{
    int p, best = 1 << 30, found = 0;
    for (p = 0; p < 4; p++) {
        uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p; int dx, dy, d;
        if ((int)rd16(pl + 0xB8) <= 0) continue;
        dx = ((((int)rd16(pl + 2) + 8 - mx) + 256) & 511) - 256; dy = ((((int)rd16(pl + 4) + 8 - my) + 256) & 511) - 256;
        d = abs(dx) + abs(dy);
        if (d < best) { best = d; *ox = dx; *oy = dy; found = 1; }
    }
    return found;
}
/* The dragon (Gauntlet II 0x54454, traced 2026-11-22). Asleep, curled up, until a hero comes
   within 4 squares of its 2x2 block (0x549EA, called as heroes move or appear) -- then it wakes
   (49 frames) and stays awake for good. Awake it runs its breath pattern: each 8 frames the
   next step (head position, breath or not); on a breath step it breathes fire (here: at a hero
   within 3 squares, user's footage), and while that hero is in its line of fire it holds the
   pose and keeps breathing (0x545AA). Each 8 frames it also looks for the nearest hero and turns
   to face them (16 frames) if the two squares on that side are open (0x53E4A: up/down if the hero
   is further off that way than sideways, else left/right). Magic stuns it: no fire, 300 frames. */
static void dragon_tick(void)
{
    int x = dragon.cell & 31, y = dragon.cell >> 5, v, cx = (dragon.cell & 31) * 16 + 16, cy = ((dragon.cell >> 5) & 31) * 16;
    if (dragon.cell < 0) return;
    if (dragon.breath > 0) dragon.breath--;
    if (dragon.cool > 0) dragon.cool--;
    if (dragon.fb) {                                   /* its fireball dies away after 3 squares (user) */
        int fx = rd16(dragon.fb + 4) >> 6, fy = rd16(dragon.fb + 6) >> 6;
        int dx = ((fx - dragon.fb_x0 + 256) & 511) - 256, dy = ((fy - dragon.fb_y0 + 256) & 511) - 256;
        if (rd8(dragon.fb) != 0xFF) dragon.fb = 0;
        else if (abs(dx) > 48 || abs(dy) > 48) { wr8(dragon.fb, 0); dragon.fb = 0; }
    }
    if (!dragon_intro_done) {                          /* the arcade's hint, the first time one is in view */
        int ex = (((dragon.cell & 31) * 16 + 8 - (int)rd16(0xFFE740) - 112) + 256 & 511) - 256;
        int ey = ((((dragon.cell >> 5) & 31) * 16 - (int)rd16(0xFFE742) - 112) + 256 & 511) - 256;
        if (ex > -112 && ex < 112 && ey > -112 && ey < 112) {
            dragon_intro_done = 1;
            snprintf(banner, sizeof banner, "SHOOT DRAGON'S HEAD"); banner_until = cur_frame + 240;
        }
    }
    v = dragon_pats[dragon_pat][(dragon_step >> 3) & 15];
    if (dragon_state == 0) {                           /* asleep: a hero within 4 squares of the block wakes it */
        int p;
        for (p = 0; p < 4; p++) {
            uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p; int hx, hy;
            if ((int)rd16(pl + 0xB8) <= 0) continue;
            hx = (((int)rd16(pl + 2) + 8) >> 4) & 31; hy = (((int)rd16(pl + 4) + 8) >> 4) & 31;
            if (((hx - (x - 4)) & 31) <= 9 && ((hy - (y - 5)) & 31) <= 9) {
                dragon_state = 1; dragon_count = 49;
                g2_say(188);                           /* narration: "Dragon" (sound test 213: the dragon wakes) */
                if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld the dragon wakes (hero %d at (%d,%d))\n", cur_frame, p, hx, hy);
                break;
            }
        }
        dragon_look(0); return;
    }
    if (dragon_state == 1) {                           /* waking */
        if (--dragon_count <= 0) { dragon_state = 2; dragon_pat = rd16(0xFFE7E8) % 5; dragon_step = 0; }
        dragon_look(0); return;
    }
    if (dragon_stun > 0) { dragon_stun--; dragon_look(v & ~1); return; }   /* stunned by magic: holds still */
    if (dragon_turn > 0) {                             /* turning */
        if (--dragon_turn == 0) dragon_face = dragon_turn_to;
        dragon_look(v); return;
    }
    if ((dragon_step & 7) == 0) {
        int ox = 0, oy = 0, held = 0;
        if (v & 1) {                                   /* a breath step: fire from the mouth */
            int hc, mx, my;
            static const int out[4][2] = {{-1, 0}, {1, 0}, {0, 1}, {0, -1}};
            dragon_look(v);
            hc = dragon_block(dragon_head());
            mx = (hc & 31) * 16 + 8 + 8 * out[dragon_face][0]; my = (hc >> 5) * 16 + 8 + 8 * out[dragon_face][1];
            if (!dragon.cool) {
                int sl = fireball_at_hero(mx & 0x1FF, my & 0x1FF, 3 * 16 + 8, 8);   /* within 3 squares (user, footage) */
                if (sl) {
                    dragon.fb = 0xFFA834 + 0x1Cu * (uint32_t)(sl - 1); dragon.fb_x0 = mx; dragon.fb_y0 = my;
                    dragon.cool = 8; dragon.breath = 8;
                    if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld the dragon breathes fire\n", cur_frame);
                }
            }
            if (dragon_nearest(mx, my, &ox, &oy)) {    /* the hero in its line of fire: hold the pose */
                int along = dragon_face == 0 ? -ox : dragon_face == 1 ? ox : dragon_face == 2 ? oy : -oy;
                int side = dragon_face >= 2 ? ox : oy;
                held = along >= -8 && along <= 3 * 16 + 8 && abs(side) <= 17;
            }
        }
        if (!held && dragon_nearest(cx, cy, &ox, &oy)) {   /* face the nearest hero, if that side is open */
            int f = abs(ox) < abs(oy) ? (oy > 0 ? 2 : 3) : abs(ox) > abs(oy) ? (ox > 0 ? 1 : 0) : dragon_face;
            int ax = f == 0 ? x - 1 : f == 1 ? x + 2 : x, ay = f == 2 ? y + 1 : f == 3 ? y - 2 : y;
            int bx = f >= 2 ? ax + 1 : ax, by = f >= 2 ? ay : ay - 1;
            if (getenv("G4DRAGONLOG") && f != dragon_face) fprintf(stderr, "f%ld dragon: hero to the %c, squares (%d,%d) %s (%d,%d) %s\n", cur_frame, "WESN"[f], ax & 31, ay & 31, acid_free(ax, ay) ? "open" : "blocked", bx & 31, by & 31, acid_free(bx, by) ? "open" : "blocked");
            if (f != dragon_face && acid_free(ax, ay) && acid_free(bx, by)) {
                dragon_turn = 16; dragon_turn_to = f;
                if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld the dragon turns %c\n", cur_frame, "WESN"[f]);
            }
        }
        if (held) { dragon_look(v); return; }
    }
    dragon_step = (dragon_step + 1) & 127;
    dragon_look(v);
}

static void dragon_hit(M68K *c, int cell, long frame)
{
    int k;
    if (getenv("G4DRAGONLOG") && dragon.cell >= 0) fprintf(stderr, "f%ld shot at (%d,%d), head square (%d,%d)\n", frame, cell & 31, cell >> 5, dragon_block(dragon_head()) & 31, dragon_block(dragon_head()) >> 5);
    if (dragon.cell < 0 || cell != dragon_block(dragon_head())) return;   /* only where its head is now */
    {   static long last; if (frame == last) return; last = frame; }   /* one hit per frame (a shot is
                                                          checked against the cell more than once) */
    /* the arcade counts a head hit only while the dragon breathes fire: awake, not turning, on a breath step of its
       pattern (0x5413A: state & 5 == 0 and step bit 0); other shots at it just stop (0x47DAE), with no sound
       (user 2026-12-05: "copy the arcade") */
    if (dragon_state != 2 || dragon_turn > 0 || !(dragon_pats[dragon_pat][(dragon_step >> 3) & 15] & 1)) {
        if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld dragon: head shot, not breathing -- no hit\n", frame);
        return;
    }
    if (getenv("G4MODDEBUG")) fprintf(stderr, "dragon hit in the head: %d left\n", dragon.hp - 1);
    g2_fx(58);                                           /* (was a random pitch each hit; user 2026-12-07: a different
                                                            pitch only for a hit that overlaps one still sounding) */                   /* its head struck: the pitch changes each time (user;
                                                            sound only -- online play is not affected) */
    if (--dragon.hp > 0) {
        /* a hit makes it switch to another of its 5 fire patterns at random (arcade 0x5419A, traced 2026-12-05):
           pattern rnd(5), from its first step on the first step (this pattern, then the next ones) whose head
           position and breath are the same as now -- so the head does not jump */
        uint8_t now = dragon_pats[dragon_pat][(dragon_step >> 3) & 15]; int tries;
        dragon_pat = rd16(0xFFE7E8) % 5; dragon_step = 0;
        for (tries = 0; tries < 80 && dragon_pats[dragon_pat][(dragon_step >> 3) & 15] != now; tries++) {
            dragon_step += 8;
            if (dragon_step > 0x7F) { dragon_step = 0; dragon_pat = (dragon_pat + 1) % 5; }
        }
        if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld dragon: pattern %d step %d\n", frame, dragon_pat, dragon_step >> 3);
        return;
    }
    for (k = 0; k < 4; k++) { g2_cell[dragon_block(k)] = 0; set_cell(c, dragon_block(k), 0x00); }
    /* it leaves a hidden (power) potion and treasure or cider (user, from the arcade footage) */
    set_cell(c, dragon_block(0), (rd16(0xFFE7E8) & 1) ? 0x1E : 0x25);
    set_cell(c, dragon_block(1), 0x26 + rd16(0xFFE7E8) % 6);
    dragon.fb = 0;
    snprintf(banner, sizeof banner, "THE DRAGON IS SLAIN"); banner_until = frame + 180;
    if (getenv("G4MODDEBUG")) fprintf(stderr, "dragon slain\n");
    dragon.cell = -1;
}

/* Exit rules (Gauntlet II, set up at level start by 0x43D8C(0) when the maze has rule 0x8000 or
   0x4000): of several exits one, picked at random, is real; the others are removed -- or with
   rule 0x40 left as fakes (they look like exits but do nothing: "FAKE EXIT", "FIND REAL EXIT").
   With 0x4000 the real exit moves ("THE EXIT WILL MOVE", 0x5287C): every 300 frames it jumps to
   another of the original spots, index + step (table 0x5B7FC by the number of spots). */
static const uint8_t exit_step[24] = {0, 1, 1, 2, 3, 3, 5, 3, 3, 5, 7, 5, 5, 5, 5, 7, 7, 7, 7, 7, 7, 5, 7, 7};
static void exits_init(M68K *c)
{
    int i, fake = g2_mark[5] == 28;
    exits_done = 1;
    if (g2_mark[3] != 26) return;
    for (i = 32; i < 1024 && n_exits < 256; i++)
        if (rd8(0xFFE246 + (uint32_t)i) == 0x04 && g2_cell[i] != 18) exit_pos[n_exits++] = (short)i;
    if (n_exits < 2) return;
    exit_real = (int)((rd16(0xFFE7E8) * 7 + 3) % n_exits);
    for (i = 0; i < n_exits; i++) {
        if (i == exit_real) continue;
        if (fake) g2_cell[exit_pos[i]] = 29;               /* a fake: stays drawn as an exit */
        else set_cell(c, exit_pos[i], 0x00);
    }
    exit_timer = 300;
    if (getenv("G4MODDEBUG")) fprintf(stderr, "exits: %d spots, real (%d,%d)%s%s\n", n_exits, exit_pos[exit_real] & 31, exit_pos[exit_real] >> 5, fake ? ", others fake" : "", g2_mark[4] == 27 ? ", moving" : "");
}
static void exits_tick(M68K *c)
{
    int k, step, next, cell;
    if (fake_cool > 0) fake_cool--;
    if (exit_real < 0 || g2_mark[4] != 27 || n_exits < 2) return;
    if (--exit_timer > 0) return;
    exit_timer = 300;
    step = exit_step[n_exits < 24 ? n_exits : 23]; if (!step) step = 1;
    for (k = 0; k < n_exits; k++) {                       /* the next free spot by the step */
        next = (exit_real + step * (k + 1)) % n_exits;
        cell = exit_pos[next];
        if (next != exit_real && rd8(0xFFE246 + (uint32_t)cell) == 0x00 && !rd32(0xFFC246 + 4u * (uint32_t)cell)) break;
    }
    if (k == n_exits) return;
    set_cell(c, exit_pos[exit_real], 0x00);
    set_cell(c, cell, 0x04);
    exit_real = next; exit_moves++;
    g2_fx(49);                                           /* moving exit (sound test 049) */
    if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld the exit moves to (%d,%d)\n", cur_frame, cell & 31, cell >> 5);
}

/* 0x3D9A, the camera aim: runs once every frame of play (not in the pause loop or while a hint
   box holds the game) -- the "a maze is being played" tick, with the game's context for set_cell.
   (0x67BE, the heroes' tile routine, is skipped while a hero holds fire, so it cannot be the tick.) */
static void floor_collect(void);
static void (*orig_play_tick)(M68K *);
/* The thief: Gauntlet 4's own (record $FFA362; set up per level by 0xF41C -- only from level 8,
   after the richest hero, with a countdown by level and difficulty -- and run by 0xE654: type 0
   waiting, 0x1C about). Gauntlet II's thief comes back again and again, so in Gauntlet II mode
   the set-up is run once more whenever the thief has been gone (or held back) for 30 seconds. */
/* The mugger (Gauntlet II, traced 2026-11-22): each time a thief is set up (0x4E4D8) it may be a
   mugger instead. Per level, flags 0x10 (a theft happened) and 0x20 (a mugging happened): with no
   mugging yet it is a mugger half the time (random(32) < 16), otherwise -- and in the other half --
   a mugger only if there has been a theft. So: the first is 50/50, after a theft always a mugger,
   after a mugging a thief (unless there was a theft too). A mugger touching a hero takes 100
   health instead of an item (0x4E22A; not below 0) -- "KILL MUGGER TO RECOVER FOOD" -- and shot,
   it drops a bottle of cider (user). The arcade's mugger is also slower, 0x180 against 0x200: see thief_frame. Here it is
   Gauntlet 4's own thief with a mugger flag: its steal (0xF1CE, reached from the contact check
   0xF01C) runs as usual and the hero's items are put back, and its drop (0xFA68) becomes cider. */
static int mugger_loot, thief_flags, thief_flags_level = -1;
static int robber_loot, robber_armed; static long robber_arm_frame;   /* (see robber_hit) */
static void (*orig_thief_setup)(M68K *), (*orig_thief_contact)(M68K *), (*orig_thief_drop)(M68K *);
#define THIEF_ROOM_LEVEL 60                             /* (user 2026-12-04) no thief / mugger in treasure or secret
                                                           rooms before this level (the arcade has none in them at all) */
static void thief_setup(M68K *c)                       /* 0xF41C */
{
    if (in_room && rd16(0xFFE760) < THIEF_ROOM_LEVEL) {  /* the game's own "no thief this level" path (levels 1-7:
                                                           record cleared, $4C held) by showing it level 1 */
        uint16_t lv = rd16(0xFFE760);
        wr16(0xFFE760, 1); orig_thief_setup(c); wr16(0xFFE760, lv);
        mugger = 0;
        if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld thief set up: none (room, level %d)\n", cur_frame, lv);
        return;
    }
    orig_thief_setup(c);
    if (!level_set_g2 || !g2_active) { mugger = 0; return; }
    if (thief_flags_level != rd16(0xFFE760)) { thief_flags_level = rd16(0xFFE760); thief_flags = 0; }
    if (!(thief_flags & 0x20) && rd16(0xFFE7E8) % 32 < 16) mugger = 1;
    else mugger = (thief_flags & 0x10) != 0;
    if (getenv("G4MUGGER")) mugger = atoi(getenv("G4MUGGER"));   /* test aid: 1 always a mugger, 0 never */
    mugger_loot = 0; robber_loot = 0; robber_armed = 0;
    if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld thief set up: %s\n", cur_frame, mugger ? "a MUGGER" : "a thief");
}
/* A robber with loot hits back (Gauntlet II 0x4F742, from its move 0x4EE0A, traced 2026-12-04): once the thief
   or mugger has stolen ($904BA0 bit 1), running into a hero first arms it ($904BB8, $904BBC = 0, +1 a frame) and the
   next contact more than 15 frames later hits: damage by hero (table 0x5B63A: Warrior 6, Valkyrie 5, Wizard 10,
   Elf 8; with the armour power 4, 4, 7, 5), then 1 in 8 a laugh (speech 102-104 = clips 41-43, table 0x5B6EE),
   otherwise effect 30; disarmed. */
static void robber_hit(uint32_t hero)
{
    extern int16_t g4_hero_class_tab[4];
    static const short dmg[2][4] = {{6, 5, 10, 8}, {4, 4, 7, 5}};
    int slot = (int)((hero - 0xFF0040) / 0x2C4), k, hp = (int)rd16(hero + 0xB8);
    if (getenv("G4THIEFLOG")) fprintf(stderr, "f%ld the robber bumps into hero %d (%s)\n", cur_frame, slot, robber_armed ? "armed" : "arming");
    if (!robber_armed) { robber_armed = 1; robber_arm_frame = cur_frame; return; }
    if (cur_frame - robber_arm_frame <= 15) return;
    robber_armed = 0;
    k = g4_hero_class_tab[slot] >= 0 ? g4_hero_class_tab[slot] & 3 : slot;
    hp -= dmg[rd16(hero + 0x9E) != 0][k];                  /* (+$9E: the armour power) */
    wr16(hero + 0xB8, (uint16_t)(hp > 0 ? hp : 0));
    if (getenv("G4ROBBERHIT") || !g2_rnd(8, 40 + (unsigned)slot)) g2_say(41 + (int)g2_rnd(3, 44)); else g2_fx(30);
    if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld the robber hits hero %d (health %d)\n", cur_frame, slot, hp);
}
static void thief_contact(M68K *c)                     /* 0xF01C: the thief meets the object in d1 */
{
    uint32_t t = 0xFFA362, hero = c->d[1] & 0xFFFFFF;
    int steals = (int32_t)c->d[1] < 0 && !rd8(t + 0x4A) && hero >= 0xFF0040 && hero < 0xFF0040 + 4 * 0x2C4;
    static const uint8_t items[9] = {0x96, 0x98, 0x9A, 0x9C, 0x9E, 0xA0, 0xCA, 0xCC, 0xCE};   /* what 0xF1CE takes
                                                     from: power potions +$96.. (by table 0xFBCE), +$CA, keys, potions */
    uint16_t keep[9]; int k;
    if (getenv("G4THIEFLOG")) fprintf(stderr, "f%ld thief contact d1=%08X +4A=%02X loot %d\n", cur_frame, c->d[1], rd8(t + 0x4A), robber_loot);
    if (steals && level_set_g2 && !level_set_g3 && g2_active && (robber_loot || mugger_loot)) {
        /* (fixed 2026-12-05) Gauntlet 4's thief steals at every touch, also while it runs off with its loot; the arcade's
           robber steals once, then hits a hero in its way (robber_hit). The mugger, after its 100 health: nothing. */
        if (robber_loot && (int)rd16(hero + 0xB8) > 0) robber_hit(hero);
        wr8(t + 0x4A, 0xFF); wr8(t + 0x4D, 0xFF);       /* runs off again, as 0xF250/0xF254 set after a theft */
        return;
    }
    if (!steals || !level_set_g2) {
        orig_thief_contact(c);
        if (level_set_g2 && !level_set_g3 && g2_active && robber_loot && (int32_t)c->d[1] < 0
            && hero >= 0xFF0040 && hero < 0xFF0040 + 4 * 0x2C4 && (int)rd16(hero + 0xB8) > 0) robber_hit(hero);
        return;
    }
    robber_loot = 1;
    for (k = 0; k < 9; k++) keep[k] = rd16(hero + items[k]);
    orig_thief_contact(c);
    if (mugger) {
        int hp = (int)rd16(hero + 0xB8);
        for (k = 0; k < 9; k++) wr16(hero + items[k], keep[k]);   /* nothing taken... */
        wr16(hero + 0xB8, (uint16_t)(hp > 100 ? hp - 100 : 0));                       /* ...but 100 health */
        mugger_loot = 1; thief_flags |= 0x20;
        snprintf(banner, sizeof banner, "KILL MUGGER TO RECOVER FOOD"); banner_until = cur_frame + 180;
        if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld the mugger takes 100 health from hero %d\n", cur_frame, (int)((hero - 0xFF0040) / 0x2C4));
        g2_say(39); g2_say(40);                        /* sound test 100/101: the mugger's steal, "you can't catch me" */
    } else { thief_flags |= 0x10; g2_say(37); g2_say(38); }   /* sound test 098/099: the thief's */
}
/* The mugger's speed (Gauntlet II 0x4E552: a mugger moves at 0x180 against the thief's 0x200 --
   three quarters): Gauntlet 4's thief routine 0xE654 (called once a frame from 0xA848: spawn timer,
   chasing, fleeing) is skipped one frame in four while a mugger is out. The frame count is the same
   on every machine, so online play stays in step. */
static void (*orig_thief_frame)(M68K *);
static long thief_jump_until = -1;                    /* see thief_trail: the hero's teleport state is hidden from it */
/* The thief takes the shortest way (user, 2026-11-22: "always the shortest route to get to you, even if it
   means taking a transporter"). Gauntlet 4's thief steps by the footprint grid $FFA3B2: low nibble = the way
   on (a CLEAR bit: 0 up, 1 down, 2 left, 3 right; 0xF5CC writes 0xE/0xD/0xB/0x7), high nibble = the way back.
   While it chases (out, not appearing, nothing stolen), every 8 frames the low nibbles are rewritten as a
   map to its target: a breadth-first search back from the hero over floor cells, where a transporter
   (code 0x13) leads to the free cell beside the closest other transporter (Gauntlet 4 0x6D92 searches
   square rings 1..16; the on-screen check is left out). A thief beside a transporter its map points into
   is carried there. */
static int thief_dest_of(int tcell)                    /* the transporter a transporter sends to: closest other */
{
    int r, x0 = tcell & 31, y0 = tcell >> 5, dx, dy;
    for (r = 1; r <= 16; r++)
        for (dy = -r; dy <= r; dy++) for (dx = -r; dx <= r; dx++) {
            int x = (x0 + dx) & 31, y = (y0 + dy) & 31;
            if ((dx != -r && dx != r && dy != -r && dy != r) || y == 0) continue;
            if (rd8(0xFFE246 + (uint32_t)(y * 32 + x)) == 0x13) return y * 32 + x;
        }
    return -1;
}
static int thief_landing(int dcell)                    /* a free floor cell beside a transporter */
{
    static const int nd[4][2] = {{0, 1}, {1, 0}, {-1, 0}, {0, -1}}; int d;
    for (d = 0; d < 4; d++) {
        int x = (dcell & 31) + nd[d][0], y = (dcell >> 5) + nd[d][1], c;
        if (x < 0 || x > 31 || y < 1 || y > 31) continue;
        c = y * 32 + x;
        if (!rd8(0xFFE246 + (uint32_t)c) && !rd32(0xFFC246 + 4u * (uint32_t)c)) return c;
    }
    return -1;
}
/* (thief_dist: defined above) */
static void thief_route(void)
{
    uint32_t t = 0xFFA362, h = rd32(t + 0x2E) & 0xFFFFFF;
    static short queue[1024]; static int land_of[1024]; int head = 0, tail = 0, k, hc;
    static const int nd[4][2] = {{0, -1}, {0, 1}, {-1, 0}, {1, 0}};   /* up down left right = bits 0 1 2 3 */
    if (h < 0xFF0040 || h >= 0xFF0040 + 4 * 0x2C4) return;
    hc = ((((rd16(h + 4) + 8) & 0x1F0) >> 4) * 32) + (((rd16(h + 2) + 7) & 0x1F0) >> 4);
    for (k = 0; k < 1024; k++) { thief_dist[k] = -1; land_of[k] = -1; }
    for (k = 32; k < 1024; k++)                          /* each transporter: where taking it leaves you */
        if (rd8(0xFFE246 + (uint32_t)k) == 0x13) { int d = thief_dest_of(k); land_of[k] = d >= 0 ? thief_landing(d) : -1; }
    thief_dist[hc] = 0; queue[tail++] = (short)hc;
    while (head < tail) {
        int c = queue[head++], d;
        for (k = 32; k < 1024; k++)                      /* transporters that land here */
            if (land_of[k] == c && thief_dist[k] < 0) { thief_dist[k] = (short)(thief_dist[c] + 1); queue[tail++] = (short)k; }
        if (rd8(0xFFE246 + (uint32_t)c) == 0x13 && c != hc) {   /* a transporter is only entered, not walked across */
            for (d = 0; d < 4; d++) {
                int x = (c & 31) + nd[d][0], y = (c >> 5) + nd[d][1], n;
                if (x < 0 || x > 31 || y < 1 || y > 31) continue;
                n = y * 32 + x;
                if (thief_dist[n] < 0 && !rd8(0xFFE246 + (uint32_t)n)) { thief_dist[n] = (short)(thief_dist[c] + 1); queue[tail++] = (short)n; }
            }
            continue;
        }
        for (d = 0; d < 4; d++) {
            int x = (c & 31) + nd[d][0], y = (c >> 5) + nd[d][1], n, code;
            if (x < 0 || x > 31 || y < 1 || y > 31) continue;
            n = y * 32 + x; code = rd8(0xFFE246 + (uint32_t)n);
            if (thief_dist[n] >= 0 || (code && code != 0x13)) continue;
            if (code == 0x13) continue;                  /* reached only through land_of, above */
            thief_dist[n] = (short)(thief_dist[c] + 1); queue[tail++] = (short)n;
        }
    }
    for (k = 32; k < 1024; k++) {                         /* the way on: towards the nearer neighbour */
        int best = -1, bd = 0x7FFF, d; uint8_t m;
        if (thief_dist[k] <= 0 || rd8(0xFFE246 + (uint32_t)k)) continue;
        for (d = 0; d < 4; d++) {
            int x = (k & 31) + nd[d][0], y = (k >> 5) + nd[d][1], n;
            if (x < 0 || x > 31 || y < 1 || y > 31) continue;
            n = y * 32 + x;
            if (thief_dist[n] >= 0 && thief_dist[n] < bd) { bd = thief_dist[n]; best = d; }
        }
        if (best < 0) continue;
        m = rd8(0xFFA3B2 + (uint32_t)k);
        wr8(0xFFA3B2 + (uint32_t)k, (uint8_t)((m & 0xF0) | (0xF & ~(1 << best))));
    }
}
static void thief_route_frame(void)                    /* after the thief's routine, each frame */
{
    uint32_t t = 0xFFA362; int tc, d;
    static const int nd[4][2] = {{0, -1}, {0, 1}, {-1, 0}, {1, 0}};
    if (!rd16(t) || rd8(t + 0x4C) || rd8(t + 0x4D) || rd16(t + 0x46)) return;   /* not chasing */
    if (cur_frame % 8 == 0) thief_route();
    tc = ((((rd16(t + 4) + 8) & 0x1F0) >> 4) * 32) + (((rd16(t + 2) + 7) & 0x1F0) >> 4);
    {   uint8_t m = rd8(0xFFA3B2 + (uint32_t)tc) & 15;  /* its map says: into a transporter beside it? */
        for (d = 0; d < 4; d++) {
            int x = (tc & 31) + nd[d][0], y = (tc >> 5) + nd[d][1], n, dc, land;
            if (m & (1 << d) || x < 0 || x > 31 || y < 1 || y > 31) continue;
            n = y * 32 + x;
            if (rd8(0xFFE246 + (uint32_t)n) != 0x13 || (dc = thief_dest_of(n)) < 0 || (land = thief_landing(dc)) < 0) continue;
            {   uint32_t slot = rd32(t + 0x12), ns = 0xFFC246 + 4u * (uint32_t)land;
                if (slot >= 0xFFC246 && slot < 0xFFC246 + 4096 && (rd32(slot) & 0xFFFFFF) == t) wr32(slot, 0);
                wr32(ns, t); wr32(t + 0x12, ns);
                wr16(t + 2, (uint16_t)((land & 31) * 16)); wr16(t + 4, (uint16_t)((land >> 5) * 16));
                if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld the thief takes the transporter at (%d,%d) to (%d,%d)\n", cur_frame, n & 31, n >> 5, land & 31, land >> 5);
                thief_route();
            }
            break;
        }
    }
}
static void thief_frame(M68K *c)
{
    if (getenv("G4THIEFLOG") && cur_frame % 10 == 0 && (rd16(0xFFA362) || getenv("G4THIEFLOG")[0] == '2'))
        fprintf(stderr, "f%ld %s type %04X held %02X flee %02X at %d,%d  hero %d,%d\n", cur_frame, mugger ? "mugger" : "thief", rd16(0xFFA362),
                rd8(0xFFA362 + 0x4C), rd8(0xFFA362 + 0x4D), rd16(0xFFA362 + 2), rd16(0xFFA362 + 4), rd16(0xFF0042), rd16(0xFF0044)),
        fprintf(stderr, "      $4A %02X hero+5A %04X +60 %02X $34 %d cellbyte %02X\n", rd8(0xFFA362 + 0x4A), rd16(0xFF0040 + 0x5A), rd8(0xFF0040 + 0x60), (int16_t)rd16(0xFFA362 + 0x34),
                rd8(0xFFA3B2 + (uint32_t)((((rd16(0xFFA362 + 4) + 8) & 0x1F0) << 1) + (((rd16(0xFFA362 + 2) + 7) & 0x1F0) >> 4))));
    if (mugger && level_set_g2 && g2_active && rd16(0xFFA362) && !rd8(0xFFA362 + 0x4C) && (cur_frame & 3) == 3) return;
    if (cur_frame < thief_jump_until && level_set_g2 && g2_active) {   /* just after a teleport: the thief follows on */
        uint32_t h = rd32(0xFFA362 + 0x2E) & 0xFFFFFF; uint16_t st;
        if (h >= 0xFF0040 && h < 0xFF0040 + 4 * 0x2C4) {
            st = rd16(h + 0x5A); wr16(h + 0x5A, 0); wr8(0xFFA362 + 0x4A, 0);
            orig_thief_frame(c);
            wr16(h + 0x5A, st);
            if (level_set_g2 && g2_active) thief_route_frame();
            return;
        }
    }
    orig_thief_frame(c);
    if (level_set_g2 && g2_active) thief_route_frame();
}
static void thief_drop(M68K *c)                        /* 0xFA68: the thief, shot, drops its loot; a mugger
                                                          drops a bottle of cider instead (0x25; user: on
                                                          purpose in the arcade, to punish trigger-happy
                                                          players -- he is meant to be fought hand to hand) */
{
    uint32_t t = 0xFFA362; int x, y, dx, dy; uint8_t before[25];
    if (!mugger_loot) { orig_thief_drop(c); return; }
    x = ((rd16(t + 2) + 7) >> 4) & 31; y = ((rd16(t + 4) + 8) >> 4) & 31;
    for (dy = -2; dy <= 2; dy++) for (dx = -2; dx <= 2; dx++) before[(dy + 2) * 5 + dx + 2] = rd8(0xFFE246 + (uint32_t)(((y + dy) & 31) * 32 + ((x + dx) & 31)));
    orig_thief_drop(c);
    for (dy = -2; dy <= 2; dy++) for (dx = -2; dx <= 2; dx++) {   /* what it dropped becomes food */
        int cell = ((y + dy) & 31) * 32 + ((x + dx) & 31);
        if (rd8(0xFFE246 + (uint32_t)cell) != before[(dy + 2) * 5 + dx + 2] && cell >= 32) { set_cell(c, cell, 0x25); dx = dy = 3; }
    }
    mugger_loot = 0;
    if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld the mugger drops cider\n", cur_frame);
}
static int thief_gone;
static void g4_thief_tick(M68K *c)
{
    uint32_t t = 0xFFA362;
    if (getenv("G4THIEFLOG") && cur_frame % 120 == 0 && !rd16(0xFF0040 + 0xCE)) wr16(0xFF0040 + 0xCE, 3);   /* test: wealth */
    if (getenv("G4THIEFLOG") && cur_frame % 120 == 0)
        fprintf(stderr, "f%ld level %d thief type %04X held %02X countdown %d at %d,%d entry %d,%d\n", cur_frame, rd16(0xFFE760), rd16(t),
                rd8(t + 0x4C), (int16_t)rd16(t + 0x48), rd16(t + 2) >> 4, rd16(t + 4) >> 4, (int16_t)rd16(t + 0x3A), (int16_t)rd16(t + 0x3C));
    if (getenv("G4THIEFLOG") && cur_frame % 120 == 0) {   /* what is on the entry spot (0x5156's tests) */
        int ex = rd16(t + 0x3A), ey = rd16(t + 0x3C), ec = (((ey + 8) >> 4) & 31) * 32 + (((ex + 7) >> 4) & 31);
        fprintf(stderr, "   entry cell (%d,%d): map %02X object %08X\n", ec & 31, ec >> 5, rd8(0xFFE246 + (uint32_t)ec), rd32(0xFFC246 + 4u * (uint32_t)ec));
    }
    {   static int bumps;                                  /* test aid G4ROBBERHIT=1: once the robber has loot, player 1
                                                           bumps into it every 10 frames, 6 times (the laugh is certain) */
        if (getenv("G4ROBBERHIT") && robber_loot && bumps < 6 && cur_frame % 10 == 0) { bumps++; robber_hit(0xFF0040); } }
    {   static int chased;                                 /* test aid G4ROBBERCHASE=1: once the robber has loot, player 1
                                                              is put on its way out (the entry spot, +$3A/+$3C) once: the
                                                              game's own contact decides */
        if (getenv("G4ROBBERCHASE") && robber_loot && !chased && rd16(0xFFA362) && !rd16(0xFFE7EA)) {
            int ex = (int16_t)rd16(0xFFA362 + 0x3A), ey = (int16_t)rd16(0xFFA362 + 0x3C);
            chased = 1; move_hero(0xFF0040, (((ey + 8) >> 4) & 31) * 32 + (((ex + 7) >> 4) & 31));
            if (getenv("G4THIEFLOG")) fprintf(stderr, "f%ld robber chase: hero put on the way out %d,%d\n", cur_frame, ex, ey);
        } }
    if ((in_room && rd16(0xFFE760) < THIEF_ROOM_LEVEL) || rd16(0xFFE760) < 8) { thief_gone = 0; return; }
    if (rd16(t) || !rd8(t + 0x4C)) { thief_gone = 0; return; }   /* about, or counting down */
    if (++thief_gone < 3600) return;                    /* 90 s from one gone to the next one in (user, 2026-11-22:
                                                          the arcade's 60, longer to give players time to breathe):
                                                          60 s here + the 15 x 2 s countdown below */
    thief_gone = 0;
    wr32(t + 0x2E, 0);
    JSR(c, 0x0008F6, 0x00F41C);
    if (rd8(t + 0x4C) && rd32(t + 0x2E)) {               /* Gauntlet 4's dice said no, but there is a
                                                            target: Gauntlet II's thief comes anyway */
        wr8(t + 0x4C, 0); wr8(t + 0x4B, 0);
    }
    if (!rd8(t + 0x4C)) wr16(t + 0x48, 15);             /* always 15 x 2 s, so the wait is the same each time */
    if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld thief set up again: %s, countdown %d\n", cur_frame,
                                      rd8(t + 0x4C) ? "held back" : "coming", (int16_t)rd16(t + 0x48));
}
/* (Battle mode's panel, 0x23BD0 -- not reached in Arcade, whose names come from 0x1F6D0 below.)
   The side panel's hero block (0x23BD0, called per record from 0x23B86 with a2 = the 4-entry
   table 0x23DA4: per hero a name pointer and 12 bytes copied to +$2B8/+$2AC). It reads $B4 once
   for both the panel row (the player: row 5 * $B4 + 5) and the table entry (the hero), so it
   cannot go through class_sites.txt. With character select the routine draws as usual, then the
   chosen hero's name is printed over the row (blanked first: names are centred, 3-8 letters)
   and the hero's 12 bytes copied. */
/* Character select (Arcade and Record mode): on "SELECT PLAYER BY LEVER UP/DOWN" Gauntlet 4's
   up/down (0x1F416 / 0x1F47A, from the pad code 0x1EF02 / 0x1EF10) swaps the controller onto
   the previous / next hero's record (table 0x1DD5A, skipping heroes another controller holds).
   Here the controller keeps its own record (the player: P1 red, P2 blue, P3 yellow, P4 green)
   and up/down steps that player's hero class instead -- any hero, duplicates allowed -- and the
   panel is redrawn (0x1F6D0, whose names follow the class). Quest and Battle keep the original. */
/* Per-hero shot behaviour that the set-up 0x1D64A copies by record position, not by hero (table
   0x328CE, a column per hero): +$7C (0x1 Warrior/Wizard, 0x1000 Valkyrie/Elf; 0x20944 copies it to
   +$78 for the flying shot) and +$8C (shot animation frames mask 0x20938: 0x0F the Warrior's
   spinning axe, 1 the straight shots). With character select they come from the chosen hero. */
static void class_fields(int slot)
{
    extern int16_t g4_hero_class_tab[4];
    uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)slot;
    int k = g4_hero_class_tab[slot] >= 0 ? g4_hero_class_tab[slot] & 3 : slot;
    wr16(pl + 0x7C, rd16(0x0328CE + 0x38 + 2u * (uint32_t)k));
    wr16(pl + 0x8C, rd16(0x0328CE + 0x40 + 2u * (uint32_t)k));
}
static void (*orig_hero_setup)(M68K *);
static void hero_setup(M68K *c)                        /* 0x1D64A */
{
    int p;
    orig_hero_setup(c);
    for (p = 0; p < 4; p++) class_fields(p);
}
static int class_select_mode(void) { uint16_t m = rd16(0xFFE838); return mods_enabled && m <= 3; }   /* (Battle too since 2026-12-16, user) */
static void (*orig_hero_up)(M68K *), (*orig_hero_down)(M68K *);
static void quest_class_name(M68K *c, int slot);
static void hero_step(M68K *c, int dir)
{
    extern int16_t g4_hero_class_tab[4];
    int slot = rd16(c->a[0] + 0xB4) & 3, cur = g4_hero_class_tab[slot] >= 0 ? g4_hero_class_tab[slot] : slot;
    M68K save = *c;
    g4_hero_class_tab[slot] = (int16_t)((cur + dir) & 3);
    class_fields(slot);
    if (rd16(0xFFE838) == 1) quest_class_name(c, slot);   /* Quest: no names in its panel -> our own line */
    else JSR(c, 0x01EF06, 0x01F6D0);                     /* the panel, with the new name */
    save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save;
    if (getenv("G4MODDEBUG")) fprintf(stderr, "player %d chooses hero %d\n", slot + 1, g4_hero_class_tab[slot]);
}
static void quest_class_name(M68K *c, int slot)     /* Quest: the chosen hero's name above the player's GOLD/HEALTH
                                                           line (window row 5 * slot + 5, where Arcade shows it; empty
                                                           in Quest), centred as Arcade's */
{
    extern int16_t g4_hero_class_tab[4];
    static const char *nm[4] = {"WARRIOR", "VALKYRIE", "WIZARD", "ELF"};
    static uint32_t str[4], blank;
    uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)slot;
    int cls = g4_hero_class_tab[slot] >= 0 ? g4_hero_class_tab[slot] & 3 : slot, k;
    M68K save = *c;
    if (!blank) { blank = put_string("          "); for (k = 0; k < 4; k++) str[k] = put_string(nm[k]); }
    for (k = 0; k < 2; k++) {
        c->a[0] = pl; c->a[1] = k ? str[cls] : blank;
        c->d[3] = (uint32_t)(slot * 5 + 5); c->d[2] = (uint32_t)(k ? 35 - (int)strlen(nm[cls]) / 2 : 30);   /* as Arcade's names; left of col 30 is hidden here */ c->d[1] = rd16(pl + 0xD6);
        JSR(c, 0x01EF06, 0x01D0F2);
    }
    save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save;
}
/* The side panel, one hero per frame (0x1BE3A from the vblank code: $FFE7E6 & 3 -> record and row from 0x1BE68).
   Its row 5 * slot + 5 is the status line (special tiles: "SLOW TILE" ...), rewritten every time. In Quest, while
   that player's block says "PUSH STARTn" (the same tests 0x1C13E .. 0x1C5FE make), the chosen hero is put back. */
static int quest_menu_armed;                           /* the QUEST menu / name screen is running */
static unsigned quest_name_on;                         /* the hero names printed on the panel in play (bit per slot) */
void mods_quest_quit(M68K *c)                          /* g4host.cpp: quit from the pause loop -- the play names off */
{
    static uint32_t blank; int slot;
    if (!quest_name_on || rd16(0xFFE838) != 1) { quest_name_on = 0; return; }
    if (!blank) blank = put_string("        ");
    for (slot = 0; slot < 4; slot++) if (quest_name_on >> slot & 1) {
        uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)slot; M68K save = *c;
        c->a[0] = pl; c->a[1] = blank; c->d[1] = rd16(pl + 0xD6); c->d[3] = (uint32_t)(slot * 5 + 5);
        c->d[2] = (uint32_t)((rd8(0xFFE82C) ? 28 : 27) + 4);
        JSR(c, 0x01EF06, 0x01D0F2);
        save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save;
    }
    quest_name_on = 0;
}
static void (*orig_panel_line)(M68K *);
static void panel_line(M68K *c)
{
    int slot = rd16(0xFFE7E6) & 3;
    uint32_t pl = rd32(0x01BE68 + 8u * (uint32_t)slot);
    orig_panel_line(c);
    if (rd16(0xFFE838) != 1 || !class_select_mode() || pl != 0xFF0040 + 0x2C4u * (uint32_t)slot) return;
    if (quest_menu_armed && rd16(pl + 0xD0)) { quest_class_name(c, slot); return; }   /* joined, on the name screen
                                                           (after a return to the QUEST menu the refresh blanks cols 37-38) */
    if (rd16(pl + 0xD0) && !quest_menu_armed && !rd16(pl + 0xDA) && !rd8(pl + 0x165) && !rd8(pl + 0x1A3)) {
        /* in play (user 2026-12-02: only a big "V" was left -- the name screen's VALKYRIE from col 31, the game clears cols
           32-38): the hero on the power-up line, right of the icons. Icons (0x1C13E, table 0x1C124, -1 without $FFE82C):
           magic, shot power, fight, shot speed at cols 27-30, armor 37, speed 38 -- the name in cols 31-38, or 31-36
           (short names) while an armor / speed icon is up */
        extern int16_t g4_hero_class_tab[4];
        static const char *nm[2][4] = {{"WARRIOR", "VALKYRIE", "WIZARD", "ELF"}, {"WARR.", "VALK.", "WIZARD", "ELF"}};
        static uint32_t str[2][4], blank[2];
        int base = rd8(0xFFE82C) ? 28 : 27, cls = g4_hero_class_tab[slot] >= 0 ? g4_hero_class_tab[slot] & 3 : slot, k;
        int sh = rd16(pl + 0x9E) || rd16(pl + 0xA0), w = sh ? 6 : 8, n;
        M68K save = *c;
        if (!blank[0]) { blank[0] = put_string("        "); blank[1] = put_string("      ");
                         for (k = 0; k < 8; k++) str[k >> 2][k & 3] = put_string(nm[k >> 2][k & 3]); }
        static uint32_t nbuf[4];                         /* the player's own name (Quest $16F, length $158; user
                                                           2026-12-09: "supposed to be named TIFFANY"), cut to the room */
        uint32_t txt = str[sh][cls]; int nl = rd16(pl + 0x158);
        if (!nbuf[slot]) nbuf[slot] = put_string("          ");
        n = (int)strlen(nm[sh][cls]);
        if (nl > 0 && nl <= 16) {
            int i; if (nl > w) nl = w;
            for (i = 0; i < nl; i++) { uint8_t ch = rd8(pl + 0x16F + (uint32_t)i); wr8(nbuf[slot] + (uint32_t)i, ch >= 'a' && ch <= 'z' ? (uint8_t)(ch - 32) : ch ? ch : ' '); }
            wr8(nbuf[slot] + (uint32_t)nl, 0); txt = nbuf[slot]; n = nl;
        }
        /* ($FFE79B is not a quit sign here: it stays set through Quest play, which kept this line blank -- only the
           join screen's "V" of VALKYRIE was left. A quit clears the line in mods_quest_quit.) */
        quest_name_on |= 1u << slot;
        for (k = 0; k < 2; k++) {
            c->a[0] = pl; c->a[1] = k ? txt : blank[sh]; c->d[1] = rd16(pl + 0xD6);
            c->d[3] = (uint32_t)(slot * 5 + 5); c->d[2] = (uint32_t)(base + 4 + (k ? (w - n) / 2 : 0));
            JSR(c, 0x01EF06, 0x01D0F2);
        }
        save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save;
        return;
    }
    if (rd16(pl + 0xDA) || rd8(pl + 0x165) || rd8(pl + 0x1A3) || rd16(pl + 0xD0) || !rd16(pl + 0xD4) || !(rd8(0xFFE796) | rd8(pl + 0x61)) || (rd8(0xFFE79B) | rd8(pl + 0x11F))) return;
    quest_class_name(c, slot);
}
/* Quest password decoder (0x12C08; a0 = record, result in Z). The password carries the hero class (2 bits; the
   encoder's read 0x12A70 is a class site, so it writes the CHOSEN hero). The decoder parses into its link frame
   (link a5,#-$80; A3 from A5 downward: 68 bytes, the class word at A5 - 66, $14A at A5 - 68) and, when the class
   differs from the record's $B4, adds 1 to $14A. With character select the password's class simply becomes the
   player's hero (any player may load any hero's password) and the +1 is taken back. */
static void (*orig_pw_decode)(M68K *);
static void pw_decode(M68K *c)
{
    extern int16_t g4_hero_class_tab[4];
    uint32_t pl = c->a[0], frame = c->a[7] - 4;          /* A5 inside = SP at entry - 4 (the pushed A5) */
    int slot = rd16(pl + 0xB4) & 3, cls;
    orig_pw_decode(c);
    if (!c->z || !class_select_mode() || pl < 0xFF0040 || pl >= 0xFF0040 + 4 * 0x2C4) return;
    cls = rd16(frame - 66) & 3;
    if (cls != rd16(pl + 0xB4)) wr16(pl + 0x14A, (uint16_t)(rd16(pl + 0x14A) - 1));
    g4_hero_class_tab[slot] = (int16_t)cls;
    class_fields(slot);
    if (getenv("G4MODDEBUG")) fprintf(stderr, "password: player %d is hero %d\n", slot + 1, cls);
}
/* Record-mode password decoder (system B, 0x18542; a0 = record; result in Z via moveq 0 / 1). Its first field is
   the hero (0x18596, a class site: it must equal the chosen hero, else the password fails without changing the
   record). With character select each hero is tried, the chosen one first; the one that reads becomes the hero. */
static void (*orig_rec_pw_decode)(M68K *);
static void rec_pw_decode(M68K *c)
{
    extern int16_t g4_hero_class_tab[4];
    uint32_t pl = c->a[0]; int slot, k, keep;
    M68K in = *c;
    if (!class_select_mode() || pl < 0xFF0040 || pl >= 0xFF0040 + 4 * 0x2C4) { orig_rec_pw_decode(c); return; }
    slot = rd16(pl + 0xB4) & 3; keep = g4_hero_class_tab[slot];
    for (k = 0; k < 4; k++) {
        int cls = ((keep >= 0 ? keep : slot) + k) & 3;
        *c = in; g4_hero_class_tab[slot] = (int16_t)cls;
        orig_rec_pw_decode(c);
        if (c->z) { class_fields(slot); if (getenv("G4MODDEBUG")) fprintf(stderr, "record password: player %d is hero %d\n", slot + 1, cls); return; }
    }
    g4_hero_class_tab[slot] = (int16_t)keep;
}
/* Leaving the password (user 2026-11-29: "When entering a password, I can't back out and cancel"). The entry screen
   0x11BEC keeps per player: $65 password part on, $1A0 the "Enter password? YES/NO" question on ($19F = YES),
   $60 done, $15E password length, $17F.. the password (30 + 0), $22/$23 pad now/before (low = pressed; B = bit 5;
   0x133DA repeats a held button after 40 frames, then every 6). The game's B in the password (0x12366) takes one
   letter back and, with none left, goes to the NAME; holding B ran on through the name and dropped the player out.
   Now: tap B = one letter back; B on an empty password or B held = the whole password goes and the question comes
   back with NO lit; B (a new press) on the question = back to the name. */
static uint8_t pw_question_grid;                     /* bit per player: the question's letter grid to be redrawn */
static int pw_b_new(uint32_t pl) { return !(rd8(pl + 0x22) & 0x20) && (rd8(pl + 0x23) & 0x20); }
static void (*orig_pw_back)(M68K *);
static void pw_back(M68K *c)                         /* 0x12366, a0 = record */
{
    uint32_t pl = c->a[0]; int k;
    if (!mods_enabled || pl < 0xFF0040 || pl >= 0xFF0040 + 4 * 0x2C4) { orig_pw_back(c); return; }
    if (rd16(pl + 0x15E) && pw_b_new(pl)) { orig_pw_back(c); return; }
    for (k = 0; k < 31; k++) wr8(pl + 0x17F + (uint32_t)k, 0);
    wr16(pl + 0x15E, 0);
    wr8(pl + 0x1A0, 0xFF); wr8(pl + 0x19F, 0); wr8(pl + 0x60, 0);   /* the question, NO lit */
    pw_question_grid |= (uint8_t)(1 << (rd16(pl + 0xB4) & 3));
    { M68K save = *c; c->d[1] = 0x3C; JSR(c, 0x01EF06, 0x01F616); save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save; }   /* the game's "back" sound */
    c->d[5] = 0x20; c->d[1] = 0;
    if (getenv("G4MODDEBUG")) fprintf(stderr, "player %d leaves the password\n", (rd16(pl + 0xB4) & 3) + 1);
}
static void (*orig_pw_question)(M68K *);
static void pw_question(M68K *c)                     /* 0x11E00, a0 = record: one frame of the question */
{
    uint32_t pl = c->a[0]; int bit;
    if (!mods_enabled || pl < 0xFF0040 || pl >= 0xFF0040 + 4 * 0x2C4) { orig_pw_question(c); return; }
    bit = 1 << (rd16(pl + 0xB4) & 3);
    if (rd8(pl + 0x65) && pw_b_new(pl)) {           /* back to the name: as the screen first draws it */
        M68K save = *c;
        wr8(pl + 0x1A0, 0); wr8(pl + 0x65, 0); wr8(pl + 0x60, 0);
        pw_question_grid &= (uint8_t)~bit;
        JSR(c, 0x01EF06, 0x012612); JSR(c, 0x01EF06, 0x0125D6);
        c->d[1] = 0x3C; JSR(c, 0x01EF06, 0x01F616);
        save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save;
        return;
    }
    if (pw_question_grid & bit) {                    /* the name letters on the right, as before the password */
        M68K save = *c;
        pw_question_grid &= (uint8_t)~bit;
        JSR(c, 0x01EF06, 0x013414);
        save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save;
    }
    orig_pw_question(c);
}
/* Quest: back from the name screen to the QUEST menu (user 2026-11-29). The QUEST menu 0x11A04 (New Game / Continue /
   Options; B there already goes back) calls the name screen 0x11BEC, which never returns until the names are done:
   B on an empty name (0x1217A) drops that player out, and with nobody left it waits for Start. Now, when the last
   player drops out, the menu starts again (longjmp back to our 0x11A04 wrapper; it begins by clearing the screen). */
#include <setjmp.h>
static jmp_buf quest_menu_jb;
static void quest_menu(M68K *c)                       /* 0x11A04 (from quest_screen) */
{
    M68K in = *c; int was = quest_menu_armed; jmp_buf keep;
    memcpy(keep, quest_menu_jb, sizeof keep);
    while (setjmp(quest_menu_jb)) {                  /* the last player left the name screen */
        *c = in;
        wr8(0xFFE79B, 0xFF);                             /* (as 0x11B62 after the names: the menu's presses must not
                                                           also choose heroes / join -- user test 2026-12-10) */
        if (getenv("G4MODDEBUG")) fprintf(stderr, "name screen: nobody left -> QUEST menu\n");
    }
    quest_menu_armed = 1;
    orig_quest_screen(c);
    quest_menu_armed = was; memcpy(quest_menu_jb, keep, sizeof keep);
}
static void (*orig_pw_screen)(M68K *);
static void pw_screen(M68K *c)                         /* 0x2E8E: the game-over password screen (Quest) */
{
    if (quest_return) return;                            /* (the Magical Room: straight back to the QUEST menu) */
    orig_pw_screen(c);
}
/* (sv_autojoin: declared with sv_mode, set by the QUEST menu) */
/* LOAD GAME chosen (Quest): player 1 joins on its own */
static void (*orig_pad_frame)(M68K *);
static void pad_frame(M68K *c)                         /* 0x1EEC2 (vblank): the controllers' presses -> handlers */
{
    /* LOAD GAME (user 2026-12-10: straight to the save list): the QUEST menu's "Select player." wait (0x11AF0 loops until
       a record has $D0) -- player 1 joins at once, as their Start would: the join handler 0x1F2F0 with a0 = controller
       1's record ($FFEAFC) and Start (bit 7 of $24) for that call; the list then opens on the name step (pad_read).
       From the synced menu choice, in vblank: the same frame on every copy. */
    orig_pad_frame(c);
    if (sv_autojoin && mods_enabled && sv_mode && rd16(0xFFE838) == 1 && !rd8(0xFFE79B)) {
        int k, any = 0; uint32_t pl = rd32(0xFFEAFC);
        for (k = 0; k < 4; k++) any |= rd16(0xFF0040 + 0x2C4u * (uint32_t)k + 0xD0);
        sv_autojoin = 0;
        if (!any && pl >= 0xFF0040 && pl < 0xFF0040 + 4 * 0x2C4) {
            M68K s2 = *c; uint8_t b24 = rd8(pl + 0x24);
            wr8(pl + 0x24, b24 | 0x80); c->a[0] = pl; JSR(c, 0x0FD020, 0x01F2F0); wr8(pl + 0x24, b24);
            s2.a[7] = c->a[7]; s2.a[6] = c->a[6]; *c = s2;
            if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld load game: player 1 joins (%06X joined %d)\n", cur_frame, pl, rd16(pl + 0xD0));
        }
    }
}
static void (*orig_name_back)(M68K *);
static void name_back(M68K *c)                        /* 0x1217A, a0 = record: B on the name */
{
    int k, left = 0;
    orig_name_back(c);
    if (c->a[0] >= 0xFF0040 && c->a[0] < 0xFF0040 + 4 * 0x2C4 && !rd16(c->a[0] + 0xD0)) sv_done[(c->a[0] - 0xFF0040) / 0x2C4] = 0;
    if (!mods_enabled || !quest_menu_armed || rd16(0xFFE838) != 1 || rd16(c->a[0] + 0xD0)) return;
    for (k = 0; k < 4; k++) left |= rd16(0xFF0040 + 0x2C4u * (uint32_t)k + 0xD0);
    if (!left) longjmp(quest_menu_jb, 1);
}
static void (*orig_name_back_r)(M68K *);
static void name_back_r(M68K *c)                       /* 0x17E70, a0 = record: B on the name (Record) -- a player who
                                                           drops out gets the save list again on rejoining */
{
    orig_name_back_r(c);
    if (c->a[0] >= 0xFF0040 && c->a[0] < 0xFF0040 + 4 * 0x2C4 && !rd16(c->a[0] + 0xD0)) sv_done[(c->a[0] - 0xFF0040) / 0x2C4] = 0;
}

/* Quest CAMP screen (the pause: 0x102B2; user 2026-11-29: a way back to the menu, not by holding Start). Each player
   has a band of window rows 5 * slot + 5 .. + 4 (cols 1-25) showing page $120 of the record: Status1, Status2,
   Equipment, Item, Password (draw table 0x10D30 via 0x10D18, per-frame table 0x10D02 via 0x10CEA, 0x10CB8 clears
   the band). Buttons (0x10482): up 0x10802, down 0x108FC, left 0x10A16, right 0x10B36, A/C 0x1057C, B 0x1049E;
   Start (0x1072E) opens / closes the band; the camp ends when no band is open. Camp frame: -4(a5,d7) band open,
   -8(a5,d7) a page's own select mode (d7 = 3 - slot). Page 5 "Options" is added after Password (Quest only):
   MUSIC / EFFECTS / VOICE (A/C louder, B softer; this computer's settings, numbers drawn by g4host.cpp), SONGS (the
   music set, right column: A next, B back; its name drawn by g4host.cpp) and EXIT TO
   MENU (asks ARE YOU SURE? A:YES first; B, up or down = no), which closes every band and, when the camp ends, does what the pause loop's own quit (A+B+C held + Start,
   0x1FC42) does: $FFE79B set, $FFE874 cleared -> SELECT PLAY. */
#define CAMP_OPT 5
int camp_opt_shown[4];
static int camp_opt_cur[4], camp_exit, camp_quit, camp_sure[4];   /* camp_sure: EXIT TO MENU pressed once, asking
                                                           ARE YOU SURE? (A again = yes; B / up / down = no) */
int mods_take_camp_quit(void) { int q = camp_quit; camp_quit = 0; return q; }
static int camp_opt_mode(void) { return mods_enabled && rd16(0xFFE838) == 1; }
static int camp_slot(M68K *c) { return rd16(c->a[0] + 0xB4) & 3; }
static void camp_print(M68K *c, int col, int row, int pal, uint32_t s)
{
    c->d[1] = (uint32_t)pal; c->d[2] = (uint32_t)col; c->d[3] = (uint32_t)row; c->a[1] = s;
    JSR(c, 0x01EF06, 0x01D0F2);
}
static void camp_opt_cursor(M68K *c, int slot)
{
    static uint32_t arrow, blank;
    uint32_t pl = c->a[0]; int i, row0 = 5 * slot + 5;
    M68K save = *c;
    if (!arrow) { arrow = put_string(">"); blank = put_string(" "); }
    for (i = 0; i < 6; i++)                           /* (items 0-2 and 4 on the left, 3 = SONGS and 5 = ZOOM on the right) */
        camp_print(c, i >= 3 && i != 4 ? 15 : 2, row0 + 1 + (i == 3 ? 0 : i == 4 ? 3 : i == 5 ? 2 : i), rd16(pl + 0xD6), i == camp_opt_cur[slot] ? arrow : blank);
    {   static uint32_t sure, exitl;                  /* the EXIT line: ARE YOU SURE? while asking */
        if (!sure) { sure = put_string("ARE YOU SURE? A:YES"); exitl = put_string("EXIT TO MENU       "); }
        camp_print(c, 3, row0 + 4, camp_sure[slot] ? (int)rd16(pl + 0xD6) : 2, camp_sure[slot] ? sure : exitl);
    }
    save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save;
}
static void camp_opt_page(M68K *c)                    /* the whole page, as 0x10DE6 draws Status2 */
{
    static uint32_t title, lab[4], hint[2], songs, zooml;
    static const char *labs[4] = {"MUSIC", "EFFECTS", "VOICE", "EXIT TO MENU"};
    uint32_t pl = c->a[0]; int slot = camp_slot(c), row0 = 5 * slot + 5, i;
    M68K save = *c;
    if (!title) {
        title = put_string("Options  ");
        for (i = 0; i < 4; i++) lab[i] = put_string(labs[i]);
        hint[0] = put_string("A:+  B:-"); songs = put_string("SONGS"); zooml = put_string("ZOOM");
    }
    c->d[0] = 0; c->d[2] = 1; c->d[4] = 25; c->d[3] = (uint32_t)row0; c->d[5] = (uint32_t)row0 + 4;
    JSR(c, 0x01EF06, 0x01CE64);                       /* clear the band */
    camp_print(c, 1, row0, rd16(pl + 0xD6), pl + 0x16F);   /* the name */
    camp_print(c, 16, row0, 2, title);
    camp_sure[slot] = 0;
    for (i = 0; i < 4; i++) camp_print(c, 3, row0 + 1 + i, 2, lab[i]);
    camp_print(c, 16, row0 + 1, 2, songs);               /* (the set's name under it: g4host.cpp camp_opt_draw) */
    if (mods_zoom_menu(NULL) > 0) camp_print(c, 16, row0 + 3, 2, zooml);   /* (its value: g4host.cpp camp_opt_draw) */
    else camp_print(c, 16, row0 + 3, 2, hint[0]);
    save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save;
    camp_opt_cursor(c, slot);
    camp_opt_shown[slot] = 1;
}
static void (*orig_camp)(M68K *), (*orig_camp_draw)(M68K *), (*orig_camp_tick)(M68K *), (*orig_camp_close)(M68K *);
static void (*orig_camp_left)(M68K *), (*orig_camp_right)(M68K *), (*orig_camp_up)(M68K *), (*orig_camp_down)(M68K *);
static void (*orig_camp_ac)(M68K *), (*orig_camp_b)(M68K *);
static int on_opt(M68K *c) { return camp_opt_mode() && rd16(c->a[0] + 0x120) == CAMP_OPT; }
static void camp(M68K *c)                             /* 0x102B2 */
{
    camp_exit = 0;
    orig_camp(c);
    memset(camp_opt_shown, 0, sizeof camp_opt_shown);
    if (camp_exit) {                                  /* as the pause loop's quit 0x1FC42 */
        camp_exit = 0;
        {   M68K s2 = *c; int p;                      /* a save for every hero first (user 2026-12-10: the GIV tower's
                                                           progress kept): the game's password maker 0x12986 (A0 the
                                                           record, A4 a 64-byte work buffer) -> pw_make_q -> save_store */
            for (p = 0; p < 4; p++) {
                uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p;
                if (!rd16(pl + 0xD0)) continue;
                c->a[7] -= 0x40; c->a[4] = c->a[7]; c->a[0] = pl;
                JSR(c, 0x0FD020, 0x012986);
                if (getenv("G4MODDEBUG")) { char pw[31]; int k; for (k = 0; k < 30; k++) pw[k] = (char)rd8(pl + 0x17F + (uint32_t)k); pw[30] = 0; fprintf(stderr, "camp: password for player %d: %s\n", p, pw); }
                c->a[7] += 0x40;
            }
            s2.a[7] = c->a[7]; s2.a[6] = c->a[6]; *c = s2; }
        wr8(0xFFE79B, 0xFF); wr8(0xFFE874, 0); camp_quit = 1; modesel_direct = 1;   /* + Z = 1 from the pause loop (g4host.cpp pause_loop) */
        if (getenv("G4MODDEBUG")) fprintf(stderr, "camp: EXIT TO MENU\n");
    }
}
static void camp_draw(M68K *c)  { if (on_opt(c)) camp_opt_page(c); else { camp_opt_shown[camp_slot(c)] = 0; orig_camp_draw(c); } }
static void camp_tick(M68K *c)  { if (!on_opt(c)) orig_camp_tick(c); }
static void camp_close(M68K *c) { camp_opt_shown[camp_slot(c)] = 0; orig_camp_close(c); }
static int camp_select(M68K *c) { return rd8(c->a[5] - 8 + (c->d[7] & 0xFFFF)) != 0; }   /* -8(a5,d7) */
static void camp_sound(M68K *c) { M68K save = *c; c->d[1] = 0x3A; JSR(c, 0x01EF06, 0x01F616); save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save; }
static void camp_right(M68K *c)
{
    if (on_opt(c)) { wr16(c->a[0] + 0x120, 4); orig_camp_right(c); return; }    /* 4 -> its wrap to Status1 */
    if (camp_opt_mode() && rd16(c->a[0] + 0x120) == 4 && !camp_select(c)) {
        wr16(c->a[0] + 0x120, CAMP_OPT); camp_opt_page(c); camp_sound(c); return;
    }
    orig_camp_right(c);
}
static void camp_left(M68K *c)                        /* 5 -> 4 is the game's own step */
{
    if (camp_opt_mode() && rd16(c->a[0] + 0x120) == 0 && !camp_select(c)) {
        wr16(c->a[0] + 0x120, CAMP_OPT); camp_opt_page(c); camp_sound(c); return;
    }
    orig_camp_left(c);
}
static int camp_opt_next(int cur, int d)              /* MUSIC EFFECTS VOICE SONGS [ZOOM] EXIT */
{
    static const int with[6] = {0, 1, 2, 3, 5, 4}, without[5] = {0, 1, 2, 3, 4};
    int z = mods_zoom_menu(NULL) > 0, n = z ? 6 : 5, i, k = 0; const int *o = z ? with : without;
    for (i = 0; i < n; i++) if (o[i] == cur) k = i;
    return o[(k + d + n) % n];
}
static void camp_up(M68K *c)
{
    int s = camp_slot(c);
    if (!on_opt(c)) { orig_camp_up(c); return; }
    camp_sure[s] = 0; camp_opt_cur[s] = camp_opt_next(camp_opt_cur[s], -1); camp_opt_cursor(c, s); camp_sound(c);
}
static void camp_down(M68K *c)
{
    int s = camp_slot(c);
    if (!on_opt(c)) { orig_camp_down(c); return; }
    camp_sure[s] = 0; camp_opt_cur[s] = camp_opt_next(camp_opt_cur[s], +1); camp_opt_cursor(c, s); camp_sound(c);
}
static void camp_ac(M68K *c)
{
    int s = camp_slot(c), k;
    if (!on_opt(c)) { orig_camp_ac(c); return; }
    if (camp_opt_cur[s] < 3) { host_volume_step(camp_opt_cur[s], +1); camp_sound(c); return; }
    if (camp_opt_cur[s] == 3) { host_music_set_step(+1); camp_sound(c); return; }
    if (camp_opt_cur[s] == 5) { mods_zoom_step(+1); camp_sound(c); return; }
    if (!camp_sure[s]) { camp_sure[s] = 1; camp_opt_cursor(c, s); camp_sound(c); return; }   /* first press: ask */
    camp_sure[s] = 0;
    for (k = 0; k < 8; k++) wr8(c->a[5] - 8 + (uint32_t)k, 0);   /* every band closes: the camp ends */
    camp_exit = 1;
    { M68K save = *c; c->d[1] = 0x3B; JSR(c, 0x01EF06, 0x01F616); save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save; }
}
static void camp_b(M68K *c)
{
    int s = camp_slot(c);
    if (!on_opt(c)) { orig_camp_b(c); return; }
    if (camp_opt_cur[s] < 3) { host_volume_step(camp_opt_cur[s], -1); camp_sound(c); }
    else if (camp_opt_cur[s] == 3) { host_music_set_step(-1); camp_sound(c); }
    else if (camp_opt_cur[s] == 5) { mods_zoom_step(-1); camp_sound(c); }
    else if (camp_sure[s]) { camp_sure[s] = 0; camp_opt_cursor(c, s); camp_sound(c); }   /* no */
}
static void hero_up(M68K *c)   { if (class_select_mode()) hero_step(c, -1); else orig_hero_up(c); }
static void hero_down(M68K *c) { if (class_select_mode()) hero_step(c, +1); else orig_hero_down(c); }

/* --nomusic (for listening to sound effects and voices): the game's music routine 0x1F664
   (d1 = tune; it asks the sound code at 0xFE010 -> 0xFF524, $FFF004) does nothing. Sound effects
   and Gauntlet 4's voice go to the Z80 through 0xFE014/0xFE018, the Gauntlet II narration
   through the host's voice channel: both still play. */
int mods_no_music;
static void (*orig_sfx_a)(M68K *), (*orig_sfx_b)(M68K *);   /* 0xFE014 / 0xFE018: effects straight to the Z80 */
static void sfx_a(M68K *c)
{
    if (getenv("G4VOICELOG")) fprintf(stderr, "f%ld sound effect %02X (from %06X)\n", cur_frame, (unsigned)(c->d[0] & 0xFF), (unsigned)rd32(c->a[7]));
    if (!extract_music_active) orig_sfx_a(c);
}
/* the other music commands (0x1F69E..0x1F6C6: $FFF00C = 3..7, fades/pauses): not while extracting */
static void (*orig_mcmd[6])(M68K *);
/* The recorded / MP3 music follows them too (callers: 0x1F6A8 at 0x1FBF6 = the pause loop starting,
   0x1F6B2 at 0x1FC4E/0x1FC5A = leaving it; 0x1F69E from the title and menus = fade out; 0x1F694 =
   stop, e.g. leaving a game). */
static void mus_follow(int what);
static void mcmd0(M68K *c) { if (!extract_music_active) { mus_follow(3); orig_mcmd[0](c); } }
static void mcmd1(M68K *c) { if (!extract_music_active) { mus_follow(4); orig_mcmd[1](c); } }
static void mcmd2(M68K *c) { if (!extract_music_active) { mus_follow(5); orig_mcmd[2](c); } }
static void mcmd3(M68K *c) { if (!extract_music_active) { mus_follow(6); orig_mcmd[3](c); } }
static void mcmd4(M68K *c) { if (!extract_music_active) { mus_follow(7); orig_mcmd[4](c); } }
static void mcmd5(M68K *c) { if (!extract_music_active) { mcmd_from = rd32(c->a[7]) & 0xFFFFFF; mus_follow(1); orig_mcmd[5](c); } }   /* 0x1F694: $FFF00C = 1 (stop) */
static void sfx_b(M68K *c) { if (!extract_music_active) orig_sfx_b(c); }
/* 0xFE00C: Gauntlet 4's music sequencer, run by the vblank (it plays the tune on the 68000 and
   writes the sound chip itself). While extracting, the attract loop's mute flag $FFF011 (= not
   $FFE82A, set for its demo) is cleared right before it runs, or a note can be left hanging. */
static void (*orig_music_driver)(M68K *);
static void music_driver(M68K *c) { if (extract_music_active) wr8(0xFFF011, 0); orig_music_driver(c); }
static void (*orig_music)(M68K *);
/* 0xFEA16: the driver starts track $FFF004 (song = $FFF000 table, $FFF028 = the song; each channel's start comes
   from its header, and its jumps add the channel's song base $42(a1) -- channel structs from the list at 0xFEB94).
   An NES tune: $FFF028 = its header (the instruments are found through it), then each channel's start and base =
   its own data, so a channel's loop jump (16 bits) only has to reach within itself. */
#define NES_TRACK0 0x20
static void (*orig_song_start)(M68K *);
static void nes_song_start(M68K *c)
{
    int k = rd8(0xFFF004) - NES_TRACK0, e;
    if (k < 0 || k >= nesm_count) { orig_song_start(c); return; }
    wr32(0xFFF028, nesm_hdr[k]);
    JSR(c, 0x0FF370, 0x0FEA3A);
    for (e = 0; e < 10; e++) { uint32_t a1 = rd32(0x0FEB94 + 8u * (uint32_t)e); wr32(a1 + 4, nesm_ch[k][e]); wr32(a1 + 0x42, nesm_ch[k][e]); }
    if (music_log()) fprintf(music_log(), "f%ld music: NES tune %d (sound %d)\n", cur_frame, k, nesm_id[k]);
}
/* Battle Mode's round music (0x2094: always 0x0F, The SPARK) -> a shuffle of The SPARK and the NES tunes, a new
   one each round, every tune once before any again (not the same twice in a row). The order comes from the game's
   random number $FFE7E4 at round 1, only read, so it is the same on every computer online. */
static int bat_bag[9], bat_n, bat_pos, bat_last = -1;
static unsigned battle_tune(void)
{
    int i;
    if (rd16(0xFFE760) <= 1 || bat_pos >= bat_n) {      /* round 1, or every tune played: a new order */
        uint32_t r = rd16(0xFFE7E4) * 2654435761u + (uint32_t)rd16(0xFFE760);
        if (rd16(0xFFE760) <= 1) bat_last = -1;
        bat_n = nesm_count + 1;
        for (i = 0; i < bat_n; i++) bat_bag[i] = i ? NES_TRACK0 + i - 1 : 0x0F;
        for (i = bat_n - 1; i > 0; i--) { int j, t; r = r * 1103515245u + 12345u; j = (int)((r >> 16) % (uint32_t)(i + 1)); t = bat_bag[i]; bat_bag[i] = bat_bag[j]; bat_bag[j] = t; }
        if (bat_n > 1 && bat_bag[0] == bat_last) { int t = bat_bag[0]; bat_bag[0] = bat_bag[1]; bat_bag[1] = t; }
        bat_pos = 0;
    }
    bat_last = bat_bag[bat_pos++];
    return (unsigned)bat_last;
}
static unsigned g2_fm_tune = 0x0A;                     /* the Gauntlet 4 level tune the game chose at level 1 */
static void music_fm(M68K *c, unsigned track)          /* ask the game's own sound code for a track */
{
    uint32_t d1 = c->d[1];
    c->d[1] = (d1 & ~0xFFFFu) | track; orig_music(c); c->d[1] = d1;
}
/* Music volume 0 = no music (user 2026-12-07: "turning up the music volume, the normal GIV music wasn't playing at all"
   -- the launcher passed --nomusic for 0, so raising the volume in the pause menu brought nothing back). Now the music
   is off while the volume is 0 (or --nomusic, a test option), and the last tune asked for is kept (mus_want): turning
   the volume up starts it, turning it down to 0 stops the game's own (FM) music; play_tick watches for the change.
   Online never (the game's state must not depend on it): everyone hears the game's own music there, as before. */
static int music_off(void) { return !mods_online && (mods_no_music || audio_vol_music == 0); }
static int mus_want_t = -1, mus_want_room = -1;          /* the last tune asked for (track, from) or room kind, -1 none */
static uint32_t mus_want_from;
static int mus_want_t_get(void) { return mus_want_room >= 0 ? 0x100 : mus_want_t; }   /* (a room's tune always loops) */
static int mus_replaying;                                /* (a replay: no new Battle shuffle) */
static void music_room_play(M68K *c, int kind);
static int room_tune;                                    /* the last room's Treasure Room tune (1-4; 0 none yet) */
static void music_core(M68K *c, unsigned t, uint32_t from);
static void music_req(M68K *c)
{
    unsigned t = c->d[1] & 0xFFFF; uint32_t from = rd32(c->a[7]);
    if (extract_music_active) return;                  /* --extract-music: the extractor alone asks */
    if (music_log()) fprintf(music_log(), "f%ld music request %02X (from %06X, mode %d, level %d, allowed %d/%d)\n", cur_frame, t, from, rd16(0xFFE838), rd16(0xFFE760), rd8(0xFFE82A), rd8(0xFFE820));
    music_core(c, t, from);
}
static void music_core(M68K *c, unsigned t, uint32_t from)
{
    uint32_t keep_d1 = c->d[1];
    c->d[1] = (keep_d1 & ~0xFFFFu) | t;
    if (nesm_count && t == 0x0F && from == 0x00209E && rd16(0xFFE838) == 2 && !mus_replaying) {   /* Battle Mode's round: the shuffle
        t = battle_tune(); c->d[1] = (c->d[1] & ~0xFFFFu) | t;
        if (getenv("G4BATTLEKO")) bat_ko_at = cur_frame + 400;   /* test aid: player 2 health 0, 400 frames into each round */
        if (getenv("G4BATTLETUNE")) { t = (unsigned)strtol(getenv("G4BATTLETUNE"), NULL, 16); c->d[1] = (c->d[1] & ~0xFFFFu) | t; }   /* test aid */
        if (music_log()) fprintf(music_log(), "f%ld music: Battle round %d -> track %02X\n", cur_frame, rd16(0xFFE760), t);
    }
    if ((g3_alt_music || getenv("G4G3ALTMUSIC")) && mods_quest_nes() && from == 0x001AA6 && t >= 6 && t <= 0x0A && !mus_replaying) {   /* GIII Music: NES --
                                                           a Labyrinth's tune (0x1AA6: 6 + area) -> NES tune 0x20 + area when
                                                           there is one (nes_music.bin, or this computer's MP3 g4_2X offline) */
        unsigned a = t - 6;
        if ((int)a < nesm_count || (!mods_online && music_slot((int)(NES_TRACK0 + a)))) {
            t = NES_TRACK0 + a; c->d[1] = (c->d[1] & ~0xFFFFu) | t;
            if (music_log()) fprintf(music_log(), "f%ld music: GIII Music NES -> track %02X\n", cur_frame, t);
        }
    }
    if ((level_set_g2 || level_mix) && rd16(0xFFE838) == 0 && (from == 0x0028F4 || from == 0x002C04)) {   /* Gauntlet II, Deeper Dungeons,
                                                           FULL RANDOMIZER: the level tune (level 1, or a new start) -- the rooms
                                                           change from it and back (g2_music_level) */
        g2_fm_tune = t; g2_music_room = room_kind;
    }
    if (t == 0x13 || t == 0x14) mus_want_t = -1;          /* stop: nothing to bring back */
    else { mus_want_t = (int)t; mus_want_from = from; }
    mus_want_room = -1;
    if (music_off()) { c->d[1] = keep_d1; return; }    /* volume 0: kept for later */
    if (!rd8(0xFFE82A) || rd8(0xFFE820)) { orig_music(c); c->d[1] = keep_d1; return; }   /* music off: the game's own checks */
    if (t == 0x14) { music_mp3_stop(); orig_music(c); c->d[1] = keep_d1; return; }       /* stop */
    if (level_set_g2 && !level_set_g3 && from == 0x0028F4) {          /* Gauntlet II: the level music */
        int id = room_kind == 2 ? MUS_G2_TREASURE : room_kind == 1 ? MUS_G2_SECRET : MUS_G2_LEVEL;
        g2_music_room = room_kind; g2_fm_tune = t;
        if (music_mp3(id)) { music_fm(c, 0x14); c->d[1] = keep_d1; return; }
    }
    if (t < 0x100 && music_mp3((int)t)) { music_fm(c, 0x14); c->d[1] = keep_d1; return; }   /* Gauntlet 4 track t as MP3 */
    if (mus_cur >= 0) music_mp3_stop();
    orig_music(c);
    c->d[1] = keep_d1;
}
static void music_volume_watch(M68K *c)                  /* from play_tick: the volume went to 0 or up from 0 */
{
    static int was = -1; int off;
    {   const char *e = getenv("G4MUSVOLAT");               /* test aid: G4MUSVOLAT=frame,volume[,frame,volume...] */
        while (e && *e) { long f = atol(e); const char *q = strchr(e, ','); if (!q) break;
            if (f == cur_frame) audio_vol_music = atoi(q + 1);
            e = strchr(q + 1, ','); if (e) e++; } }
    {   const char *e = getenv("G4MUSCMDAT");               /* test aid: G4MUSCMDAT=frame,command[,...] -- the recorded/MP3
                                                           music follows that game command (3 fade, 6 quieter, 7 full, 1 stop) */
        while (e && *e) { long f = atol(e); const char *q = strchr(e, ','); if (!q) break;
            if (f == cur_frame) mus_follow(atoi(q + 1));
            e = strchr(q + 1, ','); if (e) e++; } }
    off = music_off();
    if (mus_set_changed) {                               /* a new music set: the tune asked for last, from it */
        mus_set_changed = 0;
        if (was >= 0 && !off && !mods_online && rd8(0xFFE82A) && !rd8(0xFFE820)) {
            if (music_log()) fprintf(music_log(), "f%ld music: new set -> %s %X\n", cur_frame, mus_want_room >= 0 ? "room" : "track", mus_want_room >= 0 ? mus_want_room : mus_want_t);
            if (mus_want_room >= 0) music_room_play(c, mus_want_room);
            else if (mus_want_t >= 0) { mus_replaying = 1; music_core(c, (unsigned)mus_want_t, mus_want_from); mus_replaying = 0; }
        }
    }
    if (was >= 0 && off != was && !mods_online) {
        if (off) { if (mus_cur < 0) music_fm(c, 0x14); }   /* the game's own music stops (a recording just goes quiet) */
        else if (!(mus_cur >= 0 && audio_music_playing()) && rd8(0xFFE82A) && !rd8(0xFFE820)) {
            if (music_log()) fprintf(music_log(), "f%ld music: volume up -> %s %X\n", cur_frame, mus_want_room >= 0 ? "room" : "track", mus_want_room >= 0 ? mus_want_room : mus_want_t);
            if (mus_want_room >= 0) music_room_play(c, mus_want_room);
            else if (mus_want_t >= 0) { mus_replaying = 1; music_core(c, (unsigned)mus_want_t, mus_want_from); mus_replaying = 0; }
        }
    }
    was = off;
}
/* Gauntlet II levels: entering or leaving a treasure / secret room changes the music (only then).
   Called at each level start from g2_order_maze's caller with the new room kind. */
static void g2_music_level(M68K *c, int kind)
{
    int was = g2_music_room;
    if (was < 0 || kind == was) return;                  /* no level music started yet, or no change */
    g2_music_room = kind;
    mus_want_room = kind;                                /* (kept for a volume change) */
    if (kind) {                                          /* a room: one of Gauntlet 4's four "Treasure Room" tunes, a different
                                                           one from the last room (user 2026-12-12: "music doesn't shuffle
                                                           between treasure rooms" -- it was always the one for the number
                                                           of players); from the game's random number and the level */
        unsigned x = rd16(0xFFE7E4) ^ (rd16(0xFFE760) * 7u);
        room_tune = room_tune < 1 || room_tune > 4 ? (int)(x % 4u) + 1 : (room_tune - 1 + (int)(x % 3u) + 1) % 4 + 1;
    }
    if (music_off() || !rd8(0xFFE82A) || rd8(0xFFE820)) return;
    music_room_play(c, kind);
}
static void music_room_play(M68K *c, int kind)
{
    int id = kind == 2 ? MUS_G2_TREASURE : kind == 1 ? MUS_G2_SECRET : MUS_G2_LEVEL;
    if (music_mp3(id)) { music_fm(c, 0x14); return; }
    {   /* no file for this one: Gauntlet 4's music -- a treasure / secret room gets its "Treasure Room" for the number of
           players (tracks 1-4, as its own 0x2952), out again the level tune chosen at level 1; played as the game's own
           requests are (music_req: the recording / MP3 if there is one, else the FM driver) */
        int n = (int16_t)rd16(0xFF0B60) + 1;
        unsigned t = kind ? (unsigned)(room_tune >= 1 && room_tune <= 4 ? room_tune : n < 1 ? 1 : n > 4 ? 4 : n) : g2_fm_tune;
        if (music_log()) fprintf(music_log(), "f%ld music: room kind %d -> track %02X\n", cur_frame, kind, t);
        if (music_mp3((int)t)) { music_fm(c, 0x14); return; }
        if (mus_cur >= 0) music_mp3_stop();
        music_fm(c, t);
    }
}

/* Gauntlet II narration at Gauntlet 4's sound requests (0x1F616, d1 = sound; the user's sound
   test, 2026-11-20): 0-3 "<hero> joins" (Gauntlet 4's voice) -> "<colour> <hero>"; 0x11-0x14 the
   low-health beep of player 1-4 (kept) -> once per fall "<colour> <hero> needs food, badly"
   (Gauntlet II phrase 24; said again after health is back above 600). Gauntlet II level set only;
   every other sound is Gauntlet 4's; 0x1F-0x22 hero death -> the Gauntlet II death cry.
   Test aid G4VOICELOG logs the requests. */
/* (warn_said: defined above) */
static void (*orig_hint_box)(M68K *);
static void hint_box(M68K *c)                           /* 0x1D200 (record at 4(sp)): Gauntlet 4's first-time hint boxes =
                                                           Gauntlet II's (texts 0x5A200); its speech table 0x5A280 says
                                                           these (Gauntlet II level set) */
{
    static const uint32_t rec[][3] = {                   /* English, Japanese record -> clip */
        {0x2866A, 0x2869E, 120}, {0x2867A, 0x286AA, 140}, {0x2865E, 0x28692, 124}, {0x28686, 0x286B6, 155},
        {0x272D0, 0x274FC, 156}, {0x0FBD4, 0x0FBEC, 154}};
    uint32_t r = rd32(c->a[7] + 4); unsigned k;
    if (level_set_g2 && !level_set_g3 && g2_active) g2_fx(28);   /* the arcade's message chime (0x4C6EE, end of the
                                                                    message routine 0x4C440) */
    if (level_set_g2 && g2_active)
        for (k = 0; k < sizeof rec / sizeof rec[0]; k++) if (r == rec[k][0] || r == rec[k][1]) { g2_say((int)rec[k][2]); g2_hint_said = cur_frame; break; }
    orig_hint_box(c);
}
static void (*orig_sound_req)(M68K *);
static void sound_req(M68K *c)
{
    int d = (int)(c->d[1] & 0xFFFF), slot;
    uint32_t r = c->a[0] - 0xFF0040u;
    if (extract_music_active) return;
    if (getenv("G4VOICELOG")) fprintf(stderr, "f%ld sound request %02X\n", cur_frame, d);
    if (!level_set_g2) { orig_sound_req(c); return; }
    /* Gauntlet II replaces some of Gauntlet 4's voice lines (joins, death cries) -- without
       g2_speech.bin Gauntlet 4's stay. Online the choice must be the same on every computer
       (it changes what the game's sound code is asked), so there they are always replaced,
       silent for a player without the file. The gameplay below (magic) runs either way. */
    int swap = g2_voice != NULL || mods_online;
    /* Gauntlet II's own effects for Gauntlet 4's per-player / per-hero sounds (traced 2026-12-05 in the arcade
       program; same online rule as the voice, with g2_sfx.bin): exit 0x04-0x07 -> 14-17 by player (0x52EAE, table
       0x5B788), low-health beep 0x11-0x14 -> the heartbeat 24-27 by player (0x46BF2, 0x57942), coin 0x23-0x26 ->
       9-12 by hero (0x48ABC, 0x57952), death 0x1F-0x22 -> the cry + 20-23 by hero (0x46B2A, 0x57932), join ->
       34-37 by player with the name (0x42CBA, 0x57002). Not in GAUNTLET III. */
    int fxs = (g2_fxdata != NULL || mods_online) && !level_set_g3;
    if (d >= 0x04 && d <= 0x07 && fxs) { g2_fx(14 + d - 0x04); return; }
    if (d >= 0x11 && d <= 0x14 && fxs) { g2_fx(24 + d - 0x11); return; }
    if (d >= 0x23 && d <= 0x26 && fxs) { g2_fx(9 + d - 0x23); return; }
    if (d >= 0x35 && d <= 0x38 && fxs) {              /* a hero shoots (0x35 + class, 0x4D02): the arcade's shot (0x53666,
                                                          table 0x5BAD0: Warrior 69, Valkyrie 71, Wizard 70, Elf 72) or
                                                          Gauntlet 4's, at random (user 2026-12-05). The pick comes from
                                                          game state, so every computer online asks the same. */
        static const short shot[4] = {69, 71, 70, 72};
        uint32_t h = ((uint32_t)rd16(0xFFE7E4) << 16 | rd16(0xFFE7E8)) * 2654435761u ^ (uint32_t)d * 40503u;
        if ((h >> 13) & 1) { g2_fx(shot[d - 0x35]); return; }
    }
    if (d <= 3 && swap) {                              /* a player joins: the Gauntlet II voice instead */
        if (r >= 4u * 0x2C4u || r % 0x2C4u) r = c->a[5] - 0xFF0040u;
        slot = (r < 4u * 0x2C4u && r % 0x2C4u == 0) ? (int)(r / 0x2C4u) : d;
        audio_voice_stop();
        {   int q, others = 0;                         /* arcade 0x48766: "welcome!" for the first player in */
            for (q = 0; q < 4; q++) if (q != slot && rd16(0xFF0040 + 0x2C4u * (uint32_t)q + 0xD0)) others = 1;
            if (!others) g2_say(22); }
        g2_say_hero(slot);
        if (fxs) g2_fx(34 + slot);
        return;
    }
    if (d == 0x1D && n_super && magic_frame < 0) {    /* note the living super sorcerers */
        int k; magic_saved_n = 0;
        for (k = 0; k < n_super; k++) {
            uint32_t o = super_sorc[k];
            int ex, ey;
            if (rd16(o) != 0x0010) continue;
            ex = ((rd16(o + 2) + 8 - (int)rd16(0xFFE740) - 112 + 256) & 511) - 256;   /* in view? */
            ey = ((rd16(o + 4) + 8 - (int)rd16(0xFFE742) - 112 + 256) & 511) - 256;
            if (ex < -128 || ex > 128 || ey < -120 || ey > 120) continue;
            magic_saved_cell[magic_saved_n] = (((rd16(o + 4) + 8) >> 4) & 31) * 32 + (((rd16(o + 2) + 8) >> 4) & 31);
            magic_saved_k[magic_saved_n++] = k;
            if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld magic: super sorcerer %d at (%d,%d), hero at (%d,%d)\n", cur_frame, k,
                magic_saved_cell[magic_saved_n - 1] & 31, magic_saved_cell[magic_saved_n - 1] >> 5, (rd16(0xFF0042) + 8) >> 4, (rd16(0xFF0044) + 8) >> 4);
        }
        magic_frame = cur_frame;
    }
    if (d == 0x1D && dragon.cell >= 0) {               /* magic stuns the dragon (arcade legend): no fire */
        int ex = (((dragon.cell & 31) * 16 + 8 - (int)rd16(0xFFE740) - 112) + 256 & 511) - 256;
        int ey = ((((dragon.cell >> 5) & 31) * 16 - (int)rd16(0xFFE742) - 112) + 256 & 511) - 256;
        if (ex > -128 && ex < 128 && ey > -120 && ey < 120) {
            dragon_stun = 300; dragon.breath = 0;
            if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld magic stuns the dragon\n", cur_frame);
        }
    }
    if (d == 0x1D && n_acid) {                         /* magic (the potion sound): acid on screen */
        /* (GameFAQs arcade strategy guide, via the user) magic stuns acid puddles; magic again on a
           stunned puddle destroys it. Stun length assumed: 300 frames (5 s). */
        int i = 0, cx = rd16(0xFFE740) + 112, cy = rd16(0xFFE742) + 112;
        while (i < n_acid) {
            int ex = acid[i].x + 8 - cx, ey = acid[i].y + 8 - cy;           /* distance from the view's centre */
            if (rd8(0xFFE7B6)) ex = ((ex + 256) & 511) - 256;                  /* across the edge only when */
            if (rd8(0xFFE7B7)) ey = ((ey + 256) & 511) - 256;                  /* the maze wraps that way */
            if (ex < -128 || ex > 128 || ey < -120 || ey > 120) { i++; continue; }
            if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld magic: acid %d at (%d,%d) %s\n", cur_frame, i, acid[i].x >> 4, acid[i].y >> 4, acid[i].stun > 0 ? "destroyed" : "stunned");
            if (acid[i].stun > 0) { acid[i] = acid[--n_acid]; continue; }   /* destroyed */
            acid[i].stun = 300; i++;
        }
    }
    if (d >= 0x1F && d <= 0x22 && (swap || fxs)) {    /* a hero dies: the Gauntlet II cry instead (user's sound
                                                          test 185-188: Valkyrie 157, Wizard 160, Warrior 162, Elf 158),
                                                          and its death effect */
        static const short cry[4] = {162, 157, 160, 158};
        if (swap) g2_say(cry[d - 0x1F]);
        if (fxs) g2_fx(20 + d - 0x1F);
        return;
    }
    if (fxs) {                                         /* the arcade's item and hit effects (traced 2026-12-05: pickups
                                                           0x511AC by object type, hits 0x49870, magic 0x470A8) */
        int e = d == 0x08 ? 18                          /* door opens (door 0x0D/0x0E; doors 0x47FFA) */
              : d >= 0x09 && d <= 0x0C ? 19             /* key (type 0x35) */
              : d >= 0x0D && d <= 0x10 ? 13             /* food (0x31/0x32) */
              : d >= 0x15 && d <= 0x18 ? 30             /* a monster hits (0x49884) */
              : d >= 0x19 && d <= 0x1C ? 31             /* a ghost hits (0x49876, kind 0x12) */
              : d == 0x1D ? 29                          /* a magic potion used (0x470A8) */
              : d >= 0x27 && d <= 0x2A ? 38             /* treasure, potions, amulets (0x519C2...) */
              : d == 0x2F ? (mugger ? 45 : 41)          /* the thief / mugger appears (0x4DFCA) */
              : 0;                                      /* (kept: Death 0x2B-0x2E -- silent in the arcade; transporter
                                                           0x30, trap 0x31 -- no arcade effect found; music) */
        if (e) { g2_fx(e); return; }
    }
    orig_sound_req(c);
    /* (the low-health beep 0x11-0x14 stays Gauntlet 4's; the words: g2_low_warn, by the arcade's rules) */
}

/* The panel's hero names (0x1F6D0 prints them per player from fixed print records 0x34A92 +
   26 * player: long, column, row, pointer to the name's picture tiles, then the SCORE/HEALTH line).
   With character select each record's name pointer is the chosen hero's. */
static void (*orig_panel_names)(M68K *);
static void panel_names(M68K *c)
{
    extern int16_t g4_hero_class_tab[4];
    static uint32_t name_ptr[4]; static int saved;
    int p;
    if (!saved) { for (p = 0; p < 4; p++) name_ptr[p] = rd32(0x034A92 + 26u * (uint32_t)p + 8); saved = 1; }
    static uint32_t blank_rec;
    M68K save;
    for (p = 0; p < 4; p++) {
        int k = g4_hero_class_tab[p] >= 0 ? g4_hero_class_tab[p] & 3 : p;
        wr32(0x034A92 + 26u * (uint32_t)p + 8, name_ptr[k]);
    }
    /* blank the name rows first: the names are 2-5 picture tiles wide, so a shorter one would
       leave part of the last one behind (a print record: long, column, row, text; then -1) */
    if (!blank_rec) { uint32_t t = put_string("        "); blank_rec = put_long(0); put_long(0); put_long(t); put_long(0xFFFFFFFFu); }
    save = *c;
    for (p = 0; p < 4; p++) {
        uint32_t r = 0x034A92 + 26u * (uint32_t)p;
        wr32(blank_rec, rd32(r)); wr16(blank_rec + 4, rd16(r + 4)); wr16(blank_rec + 6, rd16(r + 6));
        c->a[7] -= 4; wr32(c->a[7], blank_rec);
        JSR(c, 0x01F7E0, 0x01CCFA);
        c->a[7] += 4;
    }
    save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save;
    orig_panel_names(c);
}
static void (*orig_panel_hero)(M68K *);
static void panel_hero(M68K *c)
{
    extern int16_t g4_hero_class_tab[4];
    uint32_t a0 = c->a[0], ent, a2 = c->a[2];
    int slot = rd16(a0 + 0xB4), cls, k;
    static uint32_t blank;
    M68K save;
    orig_panel_hero(c);
    if (slot < 0 || slot > 3 || g4_hero_class_tab[slot] < 0 || g4_hero_class_tab[slot] == slot) return;
    cls = g4_hero_class_tab[slot] & 3;
    ent = a2 + 16u * (uint32_t)cls;
    for (k = 0; k < 12; k++) { wr8(a0 + 0x2B8 + (uint32_t)k, rd8(ent + 4 + (uint32_t)k)); wr8(a0 + 0x2AC + (uint32_t)k, rd8(ent + 4 + (uint32_t)k)); }
    if (!blank) blank = put_string("        ");
    save = *c;
    for (k = 0; k < 2; k++) {                         /* blank the row, then the hero's name */
        c->a[0] = a0; c->a[1] = k ? rd32(ent) : blank;
        c->d[3] = (uint32_t)(slot * 5 + 5); c->d[2] = 2; c->d[1] = rd16(a0 + 0xD6);
        JSR(c, 0x023C12, 0x01D0F2);
    }
    save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save;
}

/* The thief's trail (0xF5CC(d2 x, d3 y in pixels), called from the hero code 0x5EFA): the thief
   record keeps the hero's last two cells ($3E/$40, $42/$44) and picks a step routine from table
   0xF78E by the move between them -- which must be at most one cell each way (5-bit wrap-safe
   difference). Gauntlet II's transportability (two cells through a wall) and the lone transporter
   jump further: the index then leaves the table and the game jumps into nowhere. So after a
   jump the trail starts again at the new cell. */
static void (*orig_thief_trail)(M68K *);
static void thief_trail(M68K *c)
{
    uint32_t t = 0xFFA362;
    int x = (int)((((c->d[2] & 0xFFFF) + 7) & 0x1F0) >> 4), y = (int)((((c->d[3] & 0xFFFF) + 8) & 0x1F0) >> 4);
    int dx = ((x - (int)rd16(t + 0x3E)) & 31), dy = ((y - (int)rd16(t + 0x40)) & 31);
    if (dx > 16) dx -= 32;
    if (dy > 16) dy -= 32;
    if ((dx < -1 || dx > 1 || dy < -1 || dy > 1) && !getenv("G4NOTRAILFIX")) {
        /* The thief follows through a jump (user, 2026-11-22: as in the arcade). The footprints need steps of
           one cell, so the jump is laid down as a walk: the shortest walkable route from the cell left to the
           cell landed on (floor and pickups, up/down/left/right), each step fed to 0xF5CC as if the hero had
           walked it. No route (a closed-off part of the maze): the trail restarts there and the thief, at its
           end, gives up as before. */
        static short prev[1024]; static short queue[1024];
        int from = (int)(rd16(t + 0x40) & 31) * 32 + (int)(rd16(t + 0x3E) & 31), to = y * 32 + x, head = 0, tail = 0, k, found = 0;
        for (k = 0; k < 1024; k++) prev[k] = -1;
        prev[from] = (short)from; queue[tail++] = (short)from;
        while (head < tail && !found) {
            int cl = queue[head++], cx = cl & 31, cy = cl >> 5, d;
            static const int nd[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            for (d = 0; d < 4; d++) {
                int nx = cx + nd[d][0], ny = cy + nd[d][1], n, code;
                if (nx < 0 || nx > 31 || ny < 1 || ny > 31) continue;
                n = ny * 32 + nx;
                if (prev[n] >= 0) continue;
                code = rd8(0xFFE246 + (uint32_t)n);
                if (n != to && code && !(code >= 0x13 && code <= 0x2F)) continue;   /* walls, doors, exits, ... */
                prev[n] = (short)cl; queue[tail++] = (short)n;
                if (n == to) { found = 1; break; }
            }
        }
        if (found) {
            int path[1024], np = 0, cl; uint32_t d2 = c->d[2], d3 = c->d[3];
            for (cl = to; cl != from && np < 1024; cl = prev[cl]) path[np++] = cl;
            for (k = np - 1; k >= 1; k--) {             /* every cell between: one step each */
                c->d[2] = (c->d[2] & 0xFFFF0000u) | (uint32_t)((path[k] & 31) * 16);
                c->d[3] = (c->d[3] & 0xFFFF0000u) | (uint32_t)((path[k] >> 5) * 16);
                orig_thief_trail(c);
            }
            c->d[2] = d2; c->d[3] = d3;
            wr8(t + 0x4A, 0);                            /* Gauntlet 4 makes a teleport shake the thief off (the hero's
                                                            $5A state sets its give-up flag $4A, 0xE75A): not here */
            thief_jump_until = cur_frame + 180;
            if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld thief trail laid across a jump: (%d,%d) -> (%d,%d), %d steps\n", cur_frame, from & 31, from >> 5, x, y, np);
        } else {
            wr16(t + 0x3E, (uint16_t)x); wr16(t + 0x40, (uint16_t)y); wr16(t + 0x42, (uint16_t)x); wr16(t + 0x44, (uint16_t)y);
            if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld thief trail restarted at (%d,%d) after a jump (no way through)\n", cur_frame, x, y);
        }
    }
    orig_thief_trail(c);
}

/* GAUNTLET III's Vault finale (user 2026-11-28). Gauntlet IV's castle: the dragon on floor 10 dies (0x1486E: $FFE866,
   $FFE864 = 1, the 0x0A walls behind it go, stairs up at (16,1)) -> floor 11, where 0x169A2 (called at the level's
   start, 0x2A44) asks every hero "Will you enter the land of eternal youth?" (0x16AFE: yes/no in +$19F), the heroes
   who said yes fight ($FFE838 = 2 with $FFE78D set, so 0x393E runs 0x16C86 instead of Battle mode's end), and the
   winner gets stairs down in the centre of the ring. Here instead:
   - floor 11 = the Orb chamber: keys (+$CC) and bomb potions (+$CE) are taken; the ring's three side gaps become wall
     and its bottom gap (16,17) a door, which no key can open now; the Sacred Orb (a host-drawn yellow jewel, the
     amulets' placeholder look) lies in the centre (16,14).
   - one hero: "claim your destiny" and the door opens. Two or more: each is asked; nobody yes -> the door opens; any
     yes -> everyone fights (Gauntlet IV's own fight) until one is left: a yes -> takes the Orb at once; a no -> the
     door opens (a second chance).
   - door open: walking onto the Orb -> the level ends as an exit (0x6C74), the Quest ends with ENDING 1 (0x1AA8 ->
     0x164E6, our pages). Shooting it -> it shatters and stairs down appear in the lower-left corner (2,30) ->
     floor 10 again with a fresh Golden Dragon ($FFE866 cleared; the pocket's keys open its door as before) -> when it
     dies, back to the hub -> the merchant's ending talk (0x166EC) -> ENDING 2.
   All texts are the user's dialogue sheet (2026-11-29). */
#define ORB_CELL (14 * 32 + 16)
#define ORB_DOOR (17 * 32 + 16)
#define ORB_EXIT (30 * 32 + 2)
static int orb_yes[4], orb_timer;
static void orb_test_warp(int x, int y)                  /* test aids: player 1 to a cell, the camera with it */
{
    int cx = x * 16 - 0x64, cy = y * 16 - 0x68;
    move_hero(0xFF0040, y * 32 + x);
    if (!rd8(0xFFE7B6)) cx = cx < 5 ? 5 : cx > 0x134 ? 0x134 : cx;
    if (!rd8(0xFFE7B7)) cy = cy < 1 ? 1 : cy > 0x127 ? 0x127 : cy;
    wr16(0xFFE73C, (uint16_t)(cx & 0x1FF)); wr16(0xFFE73E, (uint16_t)(cy & 0x1FF));
    wr16(0xFFE740, (uint16_t)(cx & 0x1FF)); wr16(0xFFE742, (uint16_t)(cy & 0x1FF));
}
static int orb_vault(void)                               /* on the Vault's boss floors (10 or 11) */
{
    return mods_enabled && quest_nes && nq_lab >= 0 && nq_labs[nq_lab].box == 4 && nq_stage >= nq_labs[nq_lab].count - 1
        && rd16(0xFFE842) == 0;
}
static int orb_shown(void)
{
    return orb_vault() && rd16(0xFFE846) == 11 && (orb_state == ORB_SHUT || orb_state == ORB_FIGHT || orb_state == ORB_OPEN);
}
static void dlg_say(M68K *c, uint32_t list);             /* a voice box (top of the screen) with one of our lists */
static void orb_call(M68K *c, uint32_t target)
{
    M68K save = *c; JSR(c, 0x002A4A, target); save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save;
}
static void orb_wait(M68K *c, int frames)                /* 0x17962(frames) */
{
    M68K save = *c; c->a[7] -= 2; wr16(c->a[7], (uint16_t)frames); JSR(c, 0x002A4A, 0x017962); c->a[7] += 2;
    save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save;
}
static void orb_open(M68K *c)
{
    set_cell(c, ORB_DOOR, 0x00);
    { M68K save = *c; c->d[1] = 8; JSR(c, 0x0067AC, 0x01F616); save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save; }   /* the door sound */
    orb_state = ORB_OPEN;
    if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld GAUNTLET III Vault: the door opens\n", cur_frame);
}
/* the level ends as if the hero stepped on an exit cell (the touch code 0x6CFA/0x6CE0 -> 0x6C74): stairs 0 = an
   exit (+$138 = 0x28; on floor 11 and on the hub's bottom row it ends the Quest's stage), -1 = stairs down */
static void orb_leave(M68K *c, uint32_t pl, int cell, int stairs)
{
    M68K save = *c;
    wr16(0xFFE85C, (uint16_t)stairs);
    wr16(pl + 0x138, stairs < 0 ? 0x24 : 0x28);
    c->a[0] = pl; c->d[4] = (uint32_t)(cell & 31); c->d[5] = (uint32_t)cell; c->d[0] = stairs < 0 ? 0x1A : 0x18;
    JSR(c, 0x0067BE, 0x006C74);
    save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save;
    if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld GAUNTLET III Vault: hero %06X leaves at %d,%d\n", cur_frame, pl, cell & 31, cell >> 5);
}
#define DLG_ORB_DESTINY 0x0FB001u                       /* our lists' keys (not Gauntlet IV addresses) */
#define DLG_ORB_ONLYONE 0x0FB002u
#define DLG_ORB_FIGHT   0x0FB003u
#define DLG_ORB_TAKEN   0x0FB004u
#define DLG_ORB_SHOT    0x0FB005u
#define DLG_ORB_RECONSIDER 0x0FB006u                    /* X6: after the question, when anyone said NO (G4 0x16A6E, list 0x2EE34) */
static int orb_heroes, orb_dead;                         /* heroes in the Orb chamber; of them, gone by Morack's end */
static void (*orig_orb_question)(M68K *);
static void orb_question_body(M68K *c);
static void orb_question(M68K *c)                        /* 0x169A2: floor 11 begins */
{
    if (!orb_vault()) { orig_orb_question(c); return; }
    in_talk_loop++; orb_question_body(c); in_talk_loop--;   /* (its boxes and waits run before play: a scene, so the zoomed
                                                           view stays -- user 2026-12-09: "the zooming-in still happens when
                                                           going up to the Orb chamber and the dialogue box pops up") */
}
static void orb_question_body(M68K *c)
{
    int i, n, yes = 0;
    for (i = 0; i < 4; i++) {                            /* keys and bomb potions are taken */
        uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)i;
        wr16(pl + 0xCC, 0); wr16(pl + 0xCE, 0); orb_yes[i] = 0;
    }
    set_cell(c, 11 * 32 + 16, 0x0A); set_cell(c, 14 * 32 + 13, 0x0A); set_cell(c, 14 * 32 + 19, 0x0A);
    set_cell(c, ORB_DOOR, 0x07);
    orb_state = ORB_SHUT; orb_timer = 0;
    wr8(0xFFE78D, 0xFF); wr8(0xFFE8E1, 0); wr16(0xFFE956, 0xFFFF);
    orb_wait(c, 0x3C);
    n = (int16_t)rd16(0xFF0B60) + 1; orb_heroes = n; orb_dead = 0;
    if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld GAUNTLET III Vault: the Orb chamber, %d hero(es)\n", cur_frame, n);
    if (n <= 1) { dlg_say(c, DLG_ORB_DESTINY); orb_call(c, 0x01CE16); orb_open(c); return; }
    dlg_say(c, DLG_ORB_ONLYONE);
    {   static uint32_t q[2]; uint32_t was0 = rd32(0x2F43E), was1 = rd32(0x2F442);   /* the question's two lines */
        if (!q[0]) { q[0] = put_string("Are you here for the"); q[1] = put_string("Sacred Orb?"); }
        wr32(0x2F43E, q[0]); wr32(0x2F442, q[1]);
        for (i = 0; i < n && i < 4; i++) {
            uint32_t pl = rd32(0xFF0B50 + 4u * (uint32_t)i); M68K save = *c;
            if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld GAUNTLET III Vault: asking hero %06X\n", cur_frame, pl);
            c->a[0] = pl; JSR(c, 0x016A08, 0x016AFE);
            save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save;
            if (rd8(pl + 0x19F)) { orb_yes[(pl - 0xFF0040) / 0x2C4] = 1; yes++; }
        }
        wr32(0x2F43E, was0); wr32(0x2F442, was1);
    }
    if (getenv("G4MODDEBUG")) fprintf(stderr, "GAUNTLET III Vault: %d of %d claim the Orb\n", yes, n);
    if (yes < n) { dlg_say(c, DLG_ORB_RECONSIDER); orb_call(c, 0x01CE16); }   /* X6, as Gauntlet IV says it to the NO-sayers */
    if (!yes) { dlg_say(c, DLG_ORB_DESTINY); orb_call(c, 0x01CE16); orb_open(c); return; }
    dlg_say(c, DLG_ORB_FIGHT); orb_call(c, 0x01CE16);                           /* everyone fights, as Gauntlet IV's yes-sayers do (0x16D5E) */
    { M68K save = *c; c->d[1] = 0x0F; JSR(c, 0x002A4A, 0x01F664); save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save; }
    orb_state = ORB_FIGHT; wr16(0xFFE838, 2);
}
static void (*orig_orb_frame)(M68K *);
static void orb_frame(M68K *c) { if (!orb_vault()) orig_orb_frame(c); }   /* 0x16C86: Gauntlet IV's floor-11 logic */
static void (*orig_orb_heir)(M68K *);
static void orb_heir(M68K *c) { if (!mods_quest_nes()) orig_orb_heir(c); }   /* 0x16F24: "an heir has been found" /
                                                           "You fool!" after floor 11 -- not in GAUNTLET III */
static void (*orig_dragon_dead)(M68K *);
static void dragon_dead(M68K *c)                         /* 0x1690A: the castle's dragon has died (texts X0, X2) */
{
    if (orb_vault() && orb_state == ORB_DRAGON2) {       /* Morack's second form beaten: back to the hub */
        orb_state = ORB_DRAGON2_WON; orb_timer = 180;
        orb_dead = orb_heroes - ((int16_t)rd16(0xFF0B60) + 1); if (orb_dead < 0) orb_dead = 0;
        snprintf(banner, sizeof banner, "MORACK IS DEFEATED"); banner_until = cur_frame + 170;
        wr8(0xFFE8E1, 0);
        return;
    }
    in_talk_loop++; orig_dragon_dead(c); in_talk_loop--;   /* (its boxes and the waits between them: a scene, as a talk box --
                                                           the zoomed view and the floors stay; user 2026-12-09) */
}
static void (*orig_merchant_end)(M68K *);
static void (*orig_hub_exit)(M68K *);
static void hub_exit(M68K *c)                            /* 0x6CFA: an exit cell touched (a0 = hero, d5 = cell) */
{
    /* Gauntlet IV: after the castle ($FFE866) the hub's doorways do nothing (no sound), and the Magical Room (row 31)
       opens only after the merchant's ending talk ($FFE867). GAUNTLET III clears $FFE866 for Morack's second form, so
       the same rule from the state (user 2026-12-08: "once you finish the Vault, you should never be able to access
       any of the dungeons ... fake exits (but with no announcer)"). */
    if (mods_quest_nes() && (orb_state == ORB_EPILOGUE || orb_state == ORB_END2) && rd16(0xFFE842) == 1
        && !rd16(c->a[0] + 0x5A) && ((c->d[5] & 0xFFFF) >> 5 != 31 || orb_state != ORB_END2)) {
        static long said; if (getenv("G4MODDEBUG") && cur_frame > said + 60) { said = cur_frame; fprintf(stderr, "f%ld GAUNTLET III hub: doorway %d,%d closed (Vault done)\n", cur_frame, c->d[5] & 31, (c->d[5] & 0xFFFF) >> 5); }
        return; }
    orig_hub_exit(c);
}
static void merchant_end(M68K *c)                        /* 0x166EC: the merchant's talk after the castle */
{
    if (mods_quest_nes() && orb_state == ORB_EPILOGUE)   /* E1 / E3 / E4 by the heroes lost in the finale (Gauntlet IV's own
                                                           pick, 0x55A2, only counts deaths after the dragon with no yes) */
        wr16(0xFFE864, (uint16_t)(orb_dead == 0 ? 1 : orb_dead == 1 ? 3 : 4));
    orig_merchant_end(c);
    if (mods_quest_nes() && orb_state == ORB_EPILOGUE) { orb_state = ORB_END2; g3_ending = 2; orb_timer = 40; }
}
static void orb_tick(M68K *c)                            /* play_tick */
{
    int p;
    if (!mods_enabled || !quest_nes) return;
    if (orb_state == ORB_END2 && rd16(0xFFE842) == 1) {   /* the epilogue told: the heroes walk into the Magical Room
                                                           (the hub's exit row, Gauntlet IV's Quest end) themselves --
                                                           ending 2 then (user 2026-12-08: no jump there; G4ORBEND=1
                                                           test aid: the old jump) */
        uint32_t pl = rd32(0xFF0B50);
        if (!getenv("G4ORBEND")) return;
        if (orb_timer > 0 && --orb_timer == 0 && pl && !rd16(pl + 0x5A)) orb_leave(c, pl, 31 * 32 + ((rd16(pl + 2) + 8) >> 4 & 31), 0);
        else if (!orb_timer) orb_timer = 1;
        return;
    }
    if (orb_state == ORB_EPILOGUE && rd16(0xFFE842) == 1 && getenv("G4ORBEPI")) {   /* test aid: G4ORBEPI=1 -- the
                                                           merchant's talk (0x10296's calls) 1 s into the hub */
        static int n; if (++n == 60) { orb_call(c, 0x0166EC); orb_call(c, 0x01CE16); } }
    if (!orb_vault()) return;
    if (rd16(0xFFE846) == 10 && orb_state == ORB_NONE && rd8(0xFFE866) && getenv("G4ORBSLAY")) {   /* (and after the
                                                           first dragon: player 1 below the stairs behind it, 3 s later) */
        static int n; if (++n == 180) orb_test_warp(16, 3); }
    if (rd16(0xFFE846) == 10 && (orb_state == ORB_DRAGON2 || (orb_state == ORB_NONE && !rd8(0xFFE866))) && getenv("G4ORBSLAY")) {   /* test aid: G4ORBSLAY=1 puts
                                                           player 1 in the arena (16,14), where the dragon shows, and
                                                           starts its death a second later */
        static int n; ++n; if (n == 60) { int wx = 16, wy = 14; if (getenv("G4SLAYAT")) sscanf(getenv("G4SLAYAT"), "%d,%d", &wx, &wy); orb_test_warp(wx, wy); } if (getenv("G4SLAYPH") && (n == 100 || n == 700)) {   /* test aid: the fight's two stages (0x1457A / 0x1459E) */
            wr16(0xFFE942, n == 100 ? 1 : 2); wr16(0xFFE944, 0); wr8(0xFFE946 + (n == 100 ? 0 : 1), 0xFF); }
        if (n == (getenv("G4SLAYN") ? atoi(getenv("G4SLAYN")) : 120) && atoi(getenv("G4ORBSLAY")) == 2) {   /* (=2: the killing hit's own steps, 0x144E4..0x14548) */
            M68K s2 = *c; uint32_t a2 = rd32(0x3572E + 4u * rd16(0xFFE900));
            c->d[1] = 0x40; c->d[3] = 4u * rd16(0xFFE900); c->a[2] = a2; c->a[0] = rd32(0xFFE646 + rd16(a2 + 0x44)); JSR(c, 0x002A4A, 0x021D08);
            c->d[1] = 0x3E; JSR(c, 0x002A4A, 0x01F616); JSR(c, 0x002A4A, 0x0145C4); c->d[1] = 0x11; JSR(c, 0x002A4A, 0x01F664);
            s2.a[7] = c->a[7]; s2.a[6] = c->a[6]; *c = s2; } else if (n == 120) { wr8(0xFFE877, 0xFF); wr16(0xFFE912, 0x40); } }   /* (=2: health 3, the hero shoots it) */   /* (G4ORBSLAY: the dragon's death
                                                           countdown 0x1486E starts 2 s into the floor) */
    if (rd16(0xFFE846) == 10 && orb_state == ORB_DRAGON2 && rd8(0xFFE878) != 0x0F) {   /* the second fight: the four
                                                           crystals stay off (G4 clears them at the first death,
                                                           0x1477C, and turns one back on per health step, 0x14296) */
        wr8(0xFFE878, 0x0F); wr8(0xFFE8E4, 0xFF); }
    if (rd16(0xFFE846) == 10 && getenv("G4DRAGONHP") && cur_frame % 120 == 0)   /* test aid: the castle dragon's health
                                                           and crystals */
        fprintf(stderr, "f%ld dragon hp %d crystals %02X state %d awake %02X dying %02X revive %d logic %02X point %d,%d view %d-%d %d-%d\n", cur_frame, rd16(0xFFE902), rd8(0xFFE878), orb_state, rd8(0xFFE876), rd8(0xFFE877), rd16(0xFFE914), rd8(0xFFE874), (int16_t)rd16(0xFFE8FC), (int16_t)rd16(0xFFE8FE), (int16_t)rd16(0xFFE750), (int16_t)rd16(0xFFE752), (int16_t)rd16(0xFFE754), (int16_t)rd16(0xFFE756));
    if (orb_state == ORB_GONE && getenv("G4ORBWARP2")) {   /* test aid: G4ORBWARP2=x,y after the Orb is shot */
        static int done; int x, y; if (!done && sscanf(getenv("G4ORBWARP2"), "%d,%d", &x, &y) == 2) { done = 1; orb_test_warp(x, y); } }
    if (rd16(0xFFE846) == 10 && orb_state == ORB_DRAGON2_WON && orb_timer > 0) {
        uint32_t pl = rd32(0xFF0B50);
        if (--orb_timer <= 0) {
            if (pl && !rd16(pl + 0x5A)) orb_leave(c, pl, ((rd16(pl + 4) + 8) >> 4 & 31) * 32 + ((rd16(pl + 2) + 8) >> 4 & 31), 0);
            else orb_timer = 1;
        }
        return;
    }
    if (rd16(0xFFE846) != 11) return;
    if (orb_state == ORB_FIGHT) {
        {   static int ko_done;                          /* test aid: G4ORBKO=slot -- that hero's health drops to 1 when
                                                           the fight starts (Gauntlet IV's health loss finishes it) */
            if (getenv("G4ORBKO") && !ko_done) { ko_done = 1; wr16(0xFF0040 + 0x2C4u * (uint32_t)(atoi(getenv("G4ORBKO")) & 3) + 0xB8, 1); } }
        if ((int16_t)rd16(0xFF0B60) > 0) { orb_timer = 0; return; }
        if (!orb_timer) { orb_timer = 120; wr16(0xFFE838, 1); return; }   /* one left: Quest again at once (0x16E00),
                                                           or Gauntlet IV ends the level as a Battle round */
        if (--orb_timer) return;
        {   uint32_t w = rd32(0xFF0B50); int slot = (int)((w - 0xFF0040) / 0x2C4);
            for (p = 0; p < 4; p++) wr8(0xFF0040 + 0x2C4u * (uint32_t)p + 0xEC, 0);
            if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld GAUNTLET III Vault: hero %d won the fight (%s)\n", cur_frame, slot, orb_yes[slot & 3] ? "yes" : "no");
            if (slot >= 0 && slot < 4 && orb_yes[slot]) { orb_state = ORB_TAKEN; dlg_say(c, DLG_ORB_TAKEN); orb_call(c, 0x01CE16); orb_leave(c, w, ORB_CELL, 0); }
            else { dlg_say(c, DLG_ORB_DESTINY); orb_call(c, 0x01CE16); orb_open(c); }
        }
        return;
    }
    if (orb_state != ORB_OPEN) return;
    {   static int warped; int x, y;                     /* test aid: G4ORBWARP=x,y puts player 1 there when the door opens */
        if (getenv("G4ORBWARP") && !warped && sscanf(getenv("G4ORBWARP"), "%d,%d", &x, &y) == 2) { warped = 1; orb_test_warp(x, y); } }
    for (p = 0; p < 4; p++) {
        uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p;
        int x = rd16(pl + 2), y = rd16(pl + 4);
        if ((int)rd16(pl + 0xB8) <= 0) continue;
        if (rd8(pl + 0x69) && (int16_t)rd16(pl + 0x76) >= 1 && abs(((rd16(pl + 0x6C) >> 6) & 0x1FF) - 16 * 16) < 12
            && abs(((rd16(pl + 0x6E) >> 6) & 0x1FF) - 14 * 16) < 12) {   /* shot: the Orb shatters */
            M68K save = *c;
            orb_state = ORB_GONE;
            c->d[1] = 0x31; JSR(c, 0x0067AC, 0x01F616); save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save;
            set_cell(c, ORB_EXIT, 0x1A);
            dlg_say(c, DLG_ORB_SHOT); orb_call(c, 0x01CE16);  /* Morack: X10 */
            snprintf(banner, sizeof banner, "THE SACRED ORB SHATTERS"); banner_until = cur_frame + 180;
            if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld GAUNTLET III Vault: hero %d shot the Orb\n", cur_frame, p);
            return;
        }
        if (((y + 8) >> 4 & 31) * 32 + ((x + 8) >> 4 & 31) == ORB_CELL && !rd16(pl + 0x5A)) {   /* taken */
            orb_state = ORB_TAKEN; dlg_say(c, DLG_ORB_TAKEN); orb_call(c, 0x01CE16); orb_leave(c, pl, ORB_CELL, 0);
            return;
        }
    }
}
/* ------------------------------------------------------------------ MAZE EDITOR (user 2026-12-11: "start building the
   level editor"; Ed Logg's was Atari's in-house tool, not in the boards). Opened from SELECT GAME > MY MAZES > MAZE
   EDITOR: an Arcade game plays the maze being edited (my_test); as its level starts the game is held here (ed_loop, from
   play_tick) and the whole maze is shown zoomed out (zoom_tier_f), with a cursor and the panel's text drawn by
   g4host.cpp (mods_editor_*). Every change rebuilds the maze in place with the game's own level build 0x18D8C, so the
   picture is the real one. TEST PLAY lets the game run (heroes moved to the start); the pause menu's BACK TO EDITOR,
   or reaching an exit (the next level is the same maze), comes back. Controls: d-pad cursor, A put (hold + move:
   paint), B erase, C piece list, START menu (pad byte +$22, active low: 80 Start 40 A 20 C 10 B, 8 right
   4 left 2 down 1 up). Mouse: g4host (mods_editor_mouse). */
static const struct { uint8_t code; const char *name; } ed_pcs[] = {
    {0x00, "FLOOR"}, {0x02, "WALL"}, {0x05, "BREAK WALL"}, {0x04, "SECRET WALL"}, {0x03, "PUSH WALL"}, {0x06, "RANDOM WALL"},
    {0x07, "TRAP WALL 1"}, {0x08, "TRAP WALL 2"}, {0x09, "TRAP WALL 3"}, {0x0A, "TRAP 1"}, {0x0B, "TRAP 2"}, {0x0C, "TRAP 3"},
    {0x0D, "DOOR -"}, {0x0E, "DOOR |"}, {0x0F, "START"}, {0x10, "EXIT"}, {0x11, "EXIT TO 6"}, {0x3E, "TRANSPORTER"},
    {0x3F, "FORCE FIELD"}, {0x01, "STUN TILE"}, {0x35, "KEY"}, {0x2E, "TREASURE"}, {0x2F, "LOCKED CHEST"}, {0x31, "FOOD"},
    {0x32, "FOOD (RANDOM)"}, {0x33, "POTION"}, {0x34, "POTION 2"}, {0x36, "INVISIBLE"}, {0x37, "REPULSIVE"},
    {0x38, "REFLECT SHOT"}, {0x39, "TRANSPORTABLE"}, {0x3A, "SUPER SHOTS"}, {0x3B, "INVULNERABLE"},
    {0x26 ^ 0x40, "EXTRA MAGIC"}, {0x27 ^ 0x40, "SHOT POWER"}, {0x28 ^ 0x40, "SHOT SPEED"}, {0x29 ^ 0x40, "FIGHT POWER"},
    {0x2A ^ 0x40, "EXTRA ARMOR"}, {0x2B ^ 0x40, "EXTRA SPEED"},
    {0x80 ^ 0x40, "GHOST 1"}, {0x81 ^ 0x40, "GHOST 2"}, {0x12, "GHOST 3"}, {0x88 ^ 0x40, "GRUNT 1"}, {0x89 ^ 0x40, "GRUNT 2"},
    {0x13, "GRUNT 3"}, {0x90 ^ 0x40, "DEMON 1"}, {0x91 ^ 0x40, "DEMON 2"}, {0x14, "DEMON 3"}, {0xA0 ^ 0x40, "LOBBER 1"},
    {0xA1 ^ 0x40, "LOBBER 2"}, {0x15, "LOBBER 3"}, {0x98 ^ 0x40, "SORCERER 1"}, {0x99 ^ 0x40, "SORCERER 2"}, {0x16, "SORCERER 3"},
    {0x18, "DEATH"},
    {0x1A, "SUPER SORC."}, {0x19, "ACID PUDDLE"}, {0x1B, "IT"}, {0x3C, "DRAGON"},
    {0x1C, "GHOST GEN 1"}, {0x1D, "GHOST GEN 2"}, {0x1E, "GHOST GEN 3"}, {0x1F, "GRUNT GEN 1"}, {0x20, "GRUNT GEN 2"},
    {0x21, "GRUNT GEN 3"}, {0x22, "DEMON GEN 1"}, {0x23, "DEMON GEN 2"}, {0x24, "DEMON GEN 3"}, {0x25, "LOBBER GEN 1"},
    {0x26, "LOBBER GEN 2"}, {0x27, "LOBBER GEN 3"}, {0x28, "SORC. GEN 1"}, {0x29, "SORC. GEN 2"}, {0x2A, "SORC. GEN 3"}};
#define ED_NPCS ((int)(sizeof ed_pcs / sizeof ed_pcs[0]))
static int ed_x = 2, ed_y = 2, ed_piece = 1, ed_view, ed_sel, ed_dirty, ed_saved_msg;   /* ed_view 0 maze, 1 pieces, 2 menu */
static int ed_mouse_x = -1, ed_mouse_y = -1, ed_mouse_b, ed_mouse_prev;   /* (g4host: the cell under the mouse, buttons) */
/* PIECE PICKER (user 2026-12-14: "the mouse places and erases, so the d-pad selects tiles and objects; the full status window
   shows all placeable objects; the full-map view gives the picker its scale"): the panel is a grid of every piece drawn as
   it looks on the map, at the map's own cell size (g4host ed_panel_draw). The pictures come from a CATALOGUE: the maze is
   briefly rebuilt with every piece on its own cell (ed_catalog; the window is not updated meanwhile), g4host copies each
   cell, then the real maze is rebuilt. D-pad: left/right one piece, up/down one row (ed_cols, from g4host's layout). C
   switches the d-pad to the cursor (A put, B erase: editing with a controller only). */
static const struct { int first; const char *name; } ed_secs[] = {   /* the picker's groups (by ed_pcs order) */
    {0, "WALLS"}, {12, "MAZE"}, {20, "ITEMS"}, {39, "MONSTERS"}, {59, "GENERATORS"}};
/* (GAUNTLET IV PIECES, user 2026-12-16: the six power potions and the weaker monsters -- the Gauntlet II pieces are level-3
   monsters -- are Gauntlet 4 codes the Arcade remap table can hold; stored in mymazes.txt as code ^ 0x40 (always >= 0x40,
   above every Gauntlet II code); g2_custom_record puts them straight into the record.) */
#define ED_NSECS ((int)(sizeof ed_secs / sizeof ed_secs[0]))
static int ed_row[128], ed_col[128], ed_have_pos;         /* each piece's place in the grid (g4host) */
static int ed_cols = 12, ed_curs_mode, ed_cat_req = 1, ed_cat_busy, ed_cat_now, ed_mlx = -1, ed_mly = -1;
static int ed_cat_cell(int k)                            /* piece k's cell in the catalogue (the dragon: its own corner) */
{
    if (ed_pcs[k].code == 0x3C) return 27 * 32 + 26;
    return (2 + 3 * (k / 14)) * 32 + 1 + 2 * (k % 14);
}
static void ed_rebuild(M68K *c);
static void ed_catalog(M68K *c)
{
    MyMaze *m = &my_mz[ed_cur]; static uint8_t keep[1024]; int k, nh = (int16_t)rd16(0xFF0B60) + 1, hc[4];
    uint32_t pl[4];
    if (nh > 4) nh = 4;
    ed_cat_busy = 1;
    if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld editor catalogue\n", cur_frame);
    memcpy(keep, m->map, 1024);
    for (k = 0; k < 1024; k++) m->map[k] = k < 32 ? 0x02 : 0x00;
    for (k = 0; k < ED_NPCS; k++) if (ed_pcs[k].code != 0x0F) m->map[ed_cat_cell(k)] = ed_pcs[k].code;
    ed_rebuild(c);
    for (k = 0; k < nh; k++) {                           /* (the heroes out of the way) */
        pl[k] = rd32(0xFF0B50 + 4u * (uint32_t)k) & 0xFFFFFF;
        hc[k] = ((rd16(pl[k] + 4) >> 4) & 31) * 32 + ((rd16(pl[k] + 2) >> 4) & 31);
        move_hero(pl[k], 30 * 32 + 30 - k);
    }
    for (k = 0; k < 6; k++) { ed_cat_now = k >= 4; JSR(c, 0x0FD020, 0x020496); }   /* (g4host copies the cells: frames 4-5) */
    ed_cat_now = 0;
    memcpy(m->map, keep, 1024);
    ed_rebuild(c);
    for (k = 0; k < nh; k++) move_hero(pl[k], hc[k]);
    ed_cat_busy = 0; ed_cat_req = 0;
}
static const char *ed_piece_name(int code)
{
    int k; for (k = 0; k < ED_NPCS; k++) if (ed_pcs[k].code == code) return ed_pcs[k].name;
    return "?";
}
enum { EDM_TEST, EDM_SAVE, EDM_PREV, EDM_NEXT, EDM_NEW, EDM_NAME, EDM_RULES, EDM_WALL, EDM_WALLC, EDM_FLOOR, EDM_FLOORC, EDM_DEL, EDM_EXIT, EDM_N };
/* NAME / RULES / DELETE MAZE (user 2026-12-16). The rules are Gauntlet II's own maze rules, kept in header bytes 1-4 (the
   rule long, as the arcade's; g2_custom_record turns them into the row-0 markers like the arcade mazes'): ed_view 3 = the
   rules page, 4 = typing the name (keyboard through host_text_*, or the d-pad), 5 = "DELETE MAZE?" NO / YES. */
static const struct { const char *name; uint32_t bit; const char *d1, *d2; } ed_rules[] = {
    {"STUN SHOTS", 0x01, "SHOTS STUN", "OTHER PLAYERS"}, {"HURT SHOTS", 0x02, "SHOTS HURT", "OTHER PLAYERS"},
    {"WRAP SIDES", 0x20, "LEFT EDGE", "MEETS RIGHT"}, {"WRAP UP/DN", 0x10, "TOP EDGE", "MEETS BOTTOM"},
    {"OFF SCREEN", 0x80, "PLAYERS CAN", "GO OFF SCREEN"}, {"HIDE WALLS", 0x800000, "ALL WALLS ARE", "INVISIBLE"},
    {"HIDE TRAPS", 0x80000000u, "TRAP WALLS", "INVISIBLE"}, {"CYCLE WALLS", 0x800, "TRAP WALLS", "COME AND GO"},
    {"EXITS", 0, NULL, NULL}};
#define ED_NRULES ((int)(sizeof ed_rules / sizeof ed_rules[0]))
static const uint32_t ed_exit_val[5] = {0, 0x8000, 0x8040, 0x4000, 0x4040};   /* (0xC040 = the exit bits) */
static const char *const ed_exit_name[5] = {"NORMAL", "ONE REAL", "FAKES", "MOVING", "MOVING+FAKES"};
static const char *const ed_exit_d1[5] = {"ALL EXITS", "ONE WORKS,", "ONE WORKS,", "THE EXIT", "EXIT MOVES,"};
static const char *const ed_exit_d2[5] = {"WORK", "OTHERS GO", "OTHERS FAKE", "MOVES AROUND", "OTHERS FAKE"};   /* (13 letters a line) */
static int ed_rsel, ed_del_sel;
static uint32_t ed_rule_get(const MyMaze *m) { return (uint32_t)m->hdr[1] << 24 | (uint32_t)m->hdr[2] << 16 | (uint32_t)m->hdr[3] << 8 | m->hdr[4]; }
static void ed_rule_set(MyMaze *m, uint32_t r) { m->hdr[1] = (uint8_t)(r >> 24); m->hdr[2] = (uint8_t)(r >> 16); m->hdr[3] = (uint8_t)(r >> 8); m->hdr[4] = (uint8_t)r; }
static int ed_exit_idx(const MyMaze *m) { int k; uint32_t v = ed_rule_get(m) & 0xC040; for (k = 0; k < 5; k++) if (ed_exit_val[k] == v) return k; return 0; }
#define ED_NAME_MAX 12
static const char ed_name_chars[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-!?.";
static void ed_name_clean(const char *in, char *out)    /* capitals, digits and - ! ? . only; 12 at most */
{
    int n = 0;
    for (; *in && n < ED_NAME_MAX; in++) {
        int ch = *in >= 'a' && *in <= 'z' ? *in - 32 : *in;
        if (ch && strchr(ed_name_chars, ch)) out[n++] = (char)ch;
    }
    out[n] = 0;
}
/* The looks by NAME (user 2026-12-14: "show the wall and floor names instead of numbers"). Gauntlet II has no names for
   them: these describe the pictures (each style and colour set looked at in the editor). Wall styles 9-15 repeat 6-8 (6 = 11,
   7 = 12, 8 = 9 10 13 14 15: the same blocks) and floors 9-15 draw nothing, so the menu steps through 0-8 only; a maze saved
   with one of those still shows its name. */
static const char *const ed_wall_names[16] = {"SMOOTH", "SMALL BRICK", "BIG BRICK", "LATTICE", "MOSAIC", "PEBBLE", "ROUGH STONE",
    "BOULDERS", "BUSHES", "BUSHES", "BUSHES", "ROUGH STONE", "BOULDERS", "BUSHES", "BUSHES", "BUSHES"};
static const char *const ed_floor_names[16] = {"FLAGSTONES", "TILES", "GRAVEL", "DIAMONDS", "COBBLESTONE", "PLANKS", "SMALL BRICK",
    "BOARDS", "WOOD GRAIN", "NONE", "NONE", "NONE", "NONE", "NONE", "NONE", "NONE"};
static const char *const ed_wallc_names[16] = {"COPPER", "LILAC", "TEAL", "GREEN", "RED", "ORANGE", "PINK", "DARK GREEN", "SILVER",
    "GOLD", "BLACK", "DARK RED", "PURPLE", "BLUE", "BROWN", "PALE BLUE"};
static const char *const ed_floorc_names[16] = {"GREY", "BROWN", "LAVENDER", "TERRACOTTA", "GREEN", "SLATE BLUE", "OLIVE", "TEAL",
    "PLUM", "GOLD", "MAROON", "DEEP BLUE", "SHADOW", "BLACK", "MAUVE", "MOSSY"};
static int ed_style_step(int v, int dx)                  /* a wall / floor style, one step (0-8; 9-15 count as their twin) */
{
    static const int twin[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 8, 8, 6, 7, 8, 8, 8};
    return (twin[v & 15] + dx + 9) % 9;
}
static void ed_menu_value(int k, char *o, size_t n)      /* the second line of a look item: its name */
{
    const MyMaze *m = &my_mz[ed_cur];
    const char *v = k == EDM_WALL ? ed_wall_names[m->hdr[5] & 15] : k == EDM_WALLC ? ed_wallc_names[m->hdr[6] & 15]
        : k == EDM_FLOOR ? ed_floor_names[m->hdr[5] >> 4] : k == EDM_FLOORC ? ed_floorc_names[m->hdr[6] >> 4] : NULL;
    if (v) snprintf(o, n, "<%s>", v); else o[0] = 0;
}
static void ed_menu_text(int k, char *o, size_t n)
{
    switch (k) {
    case EDM_TEST: snprintf(o, n, "TEST PLAY"); break;
    case EDM_SAVE: snprintf(o, n, "SAVE"); break;
    case EDM_PREV: snprintf(o, n, "PREV MAZE"); break;
    case EDM_NEXT: snprintf(o, n, "NEXT MAZE"); break;
    case EDM_NEW: snprintf(o, n, "NEW MAZE"); break;
    case EDM_NAME: snprintf(o, n, "NAME"); break;
    case EDM_RULES: snprintf(o, n, "RULES"); break;
    case EDM_DEL: snprintf(o, n, "DELETE MAZE"); break;
    case EDM_WALL: snprintf(o, n, "WALLS"); break;
    case EDM_WALLC: snprintf(o, n, "WALL COLOUR"); break;
    case EDM_FLOOR: snprintf(o, n, "FLOOR"); break;
    case EDM_FLOORC: snprintf(o, n, "FLOOR COLOUR"); break;
    default: snprintf(o, n, "SAVE + EXIT"); break;
    }
}
static void ed_rebuild(M68K *c)                          /* the maze being edited, built in place (the real picture) */
{
    M68K s2 = *c;
    my_test = ed_cur + 1;
    my_build(); use_set(3);
    wr32(0xFFE75C, G2_BASE + rd32(G2_BASE + 72 + 4u * (uint32_t)ed_cur));
    snprintf(map_label, sizeof map_label, "MY %d", ed_cur + 1);
    g2_cell_rec = 0; g2_level_features();
    JSR(c, 0x0FD020, 0x018D8C);
    s2.a[7] = c->a[7]; s2.a[6] = c->a[6]; *c = s2;
    dragon_place(c);                                     /* (the dragon shown while editing, curled up: play_tick, which
                                                           places it in play, is held) */
    if (dragon.cell >= 0) dragon_pic = dragon_face & 1 ? 11 : 1;
    s2 = *c;
    floor_collect();
}
static void ed_put(M68K *c, int code)
{
    MyMaze *m = &my_mz[ed_cur]; int i = ed_y * 32 + ed_x, k;
    if (ed_y < 1 || m->map[i] == code) return;           /* (row 0 is always wall) */
    if (code == 0x0F || code == 0x3C) for (k = 0; k < 1024; k++) if (m->map[k] == code) m->map[k] = 0;   /* one start, one dragon */
    m->map[i] = (uint8_t)code; ed_dirty = 1;
    ed_rebuild(c);
}
static void ed_to_start(void)                            /* TEST PLAY: the heroes onto the start */
{
    int k, s = -1;
    for (k = 0; k < 1024; k++) if (my_mz[ed_cur].map[k] == 0x0F) { s = k; break; }
    if (s < 0) return;
    for (k = 0; k <= (int16_t)rd16(0xFF0B60) && k < 4; k++) move_hero(rd32(0xFF0B50 + 4u * (uint32_t)k) & 0xFFFFFF, s);
}
static int ed_hero_in(void)                              /* a hero has joined and is in the maze */
{
    int k;
    extern int host_vdp_reg(int r);
    if ((int16_t)rd16(0xFF0B60) < 0) return 0;
    if ((host_vdp_reg(17) & 0x9F) != 0x9B) return 0;    /* (the maze with its panel on screen: not the level's
                                                           instructions screen, which also runs the play tick) */
    for (k = 0; k < 4; k++) if (rd16(0xFF0040 + 0x2C4u * (uint32_t)k + 0xD0)) return 1;
    return 0;
}
static void ed_loop(M68K *c)
{
    int prev = 0xFF, hold = 0, quit = 0;
    ed_on = 1; ed_view = 0; ed_resume_req = 0; ed_cat_req = 1;
    if (ed_cur >= my_n) ed_cur = my_n - 1;
    ed_rebuild(c);
    while (ed_on) {
        int all = 0, pressed, q, mv = 0, dx = 0, dy = 0;
        if (ed_cat_req) ed_catalog(c);                   /* (the picker's pictures) */
        JSR(c, 0x0FD020, 0x020496);
        floor_frame = cur_frame;                         /* (the host's Gauntlet II floors and walls stay drawn) */
        for (q = 0; q < 4; q++) all |= (uint8_t)~rd8(0xFF0040 + 0x2C4u * (uint32_t)q + 0x22);
        if (getenv("G4EDKEYS")) {                        /* test aid: G4EDKEYS=frame:keys,... (u d l r a b c s) */
            const char *e = getenv("G4EDKEYS");
            while (*e) { long f = atol(e); const char *k = strchr(e, ':'); if (!k) break; k++;
                if (f == cur_frame) for (; *k && *k != ','; k++) all |= *k == 'u' ? 1 : *k == 'd' ? 2 : *k == 'l' ? 4 : *k == 'r' ? 8 : *k == 'a' ? 0x40 : *k == 'b' ? 0x10 : *k == 'c' ? 0x20 : *k == 's' ? 0x80 : 0;
                e = strchr(e, ','); if (!e) break; e++; }
        }
        pressed = all & ~prev; prev = all;
        if (all & 15) { if (pressed & 15) { mv = 1; hold = 0; } else if (++hold > 12 && hold % 3 == 0) mv = 1; } else hold = 0;
        if (mv) { dx = (all & 8) ? 1 : (all & 4) ? -1 : 0; dy = (all & 2) ? 1 : (all & 1) ? -1 : 0; }
        if (ed_saved_msg) ed_saved_msg--;
        if (ed_view == 2) {                       /* the menu */
            MyMaze *m = &my_mz[ed_cur];
            if (mv && dy) ed_sel = (ed_sel + dy + EDM_N) % EDM_N;
            if (mv && dx) {
                int k = ed_sel;
                if (k == EDM_WALL) m->hdr[5] = (uint8_t)((m->hdr[5] & 0xF0) | ed_style_step(m->hdr[5] & 15, dx));
                if (k == EDM_FLOOR) m->hdr[5] = (uint8_t)((m->hdr[5] & 0x0F) | ed_style_step(m->hdr[5] >> 4 > 8 ? 0 : m->hdr[5] >> 4, dx) << 4);
                if (k == EDM_WALLC) m->hdr[6] = (uint8_t)((m->hdr[6] & 0xF0) | ((m->hdr[6] + dx) & 15));
                if (k == EDM_FLOORC) m->hdr[6] = (uint8_t)((m->hdr[6] & 0x0F) | (((m->hdr[6] >> 4) + dx) & 15) << 4);
                if (k >= EDM_WALL && k <= EDM_FLOORC) { ed_dirty = 1; ed_rebuild(c); ed_cat_req = 1; }   /* (the pictures follow the style) */
            }
            if (pressed & 0x10) ed_view = 0;             /* B: back */
            else if (pressed & (0x40 | 0x20 | 0x80)) {
                switch (ed_sel) {
                case EDM_TEST: ed_view = 0; ed_on = 0; break;
                case EDM_SAVE: if (my_save()) { ed_dirty = 0; ed_saved_msg = 120; } ed_view = 0; break;
                case EDM_PREV: case EDM_NEXT: ed_cur = (ed_cur + (ed_sel == EDM_NEXT ? 1 : -1) + my_n) % my_n; ed_rebuild(c); ed_view = 0; break;
                case EDM_NEW:
                    if (my_n < MY_MAX) { char nm[24]; snprintf(nm, sizeof nm, "MAZE %d", my_n + 1); my_blank(&my_mz[my_n], nm); ed_cur = my_n++; ed_dirty = 1; ed_rebuild(c); }
                    ed_view = 0; break;
                case EDM_EXIT: my_save(); ed_dirty = 0; ed_on = 0; quit = 1; break;
                case EDM_NAME: ed_view = 4; host_text_begin_with(my_mz[ed_cur].name); break;
                case EDM_RULES: ed_view = 3; ed_rsel = 0; break;
                case EDM_DEL: ed_view = 5; ed_del_sel = 0; break;
                default: break;
                }
            }
        } else if (ed_view == 3) {                       /* RULES: up/down pick, left/right or A switch, B back */
            MyMaze *m = &my_mz[ed_cur];
            if (mv && dy) ed_rsel = (ed_rsel + dy + ED_NRULES) % ED_NRULES;
            if ((mv && dx) || (pressed & (0x40 | 0x20))) {
                uint32_t r = ed_rule_get(m);
                if (!ed_rules[ed_rsel].bit) {            /* EXITS: the next way */
                    int k = (ed_exit_idx(m) + (dx < 0 ? 4 : 1)) % 5;
                    r = (r & ~0xC040u) | ed_exit_val[k];
                } else {
                    r ^= ed_rules[ed_rsel].bit;
                    if ((r & 3) == 3) r &= ~(ed_rules[ed_rsel].bit ^ 3u);   /* (stun and hurt: one or the other) */
                }
                ed_rule_set(m, r); ed_dirty = 1; ed_rebuild(c);
            }
            if (pressed & (0x10 | 0x80)) { ed_view = 2; ed_sel = EDM_RULES; }
        } else if (ed_view == 4) {                       /* NAME: the keyboard types; d-pad: up/down the last letter, right
                                                           adds one, left takes one away; A / Start done, B back */
            char t[64], u[64]; int st = host_text_state(), l;
            ed_name_clean(host_text(), t); l = (int)strlen(t);
            if (mv && dx > 0 && l < ED_NAME_MAX) { t[l++] = 'A'; t[l] = 0; }
            else if (mv && dx < 0 && l) t[--l] = 0;
            else if (mv && dy) {
                const char *q; int i, nc = (int)strlen(ed_name_chars);
                if (!l) { t[l++] = ' '; t[l] = 0; }
                q = strchr(ed_name_chars, t[l - 1]); i = q ? (int)(q - ed_name_chars) : 0;
                t[l - 1] = ed_name_chars[(i - dy + nc) % nc];    /* (up = A..Z order) */
            }
            snprintf(u, sizeof u, "%s", host_text());
            if (strcmp(u, t)) host_text_set(t);
            if (st > 0 || (pressed & (0x40 | 0x80))) {
                char *e = t + strlen(t); while (e > t && e[-1] == ' ') *--e = 0;
                if (t[0] && strcmp(t, my_mz[ed_cur].name)) { snprintf(my_mz[ed_cur].name, sizeof my_mz[0].name, "%s", t); ed_dirty = 1; }
                host_text_end(); ed_view = 2; ed_sel = EDM_NAME;
            } else if (st < 0 || (pressed & 0x10)) { host_text_end(); ed_view = 2; ed_sel = EDM_NAME; }
        } else if (ed_view == 5) {                       /* DELETE MAZE? NO / YES */
            if (mv && dy) ed_del_sel ^= 1;
            if (pressed & 0x10) { ed_view = 2; ed_sel = EDM_DEL; }
            else if (pressed & (0x40 | 0x20 | 0x80)) {
                if (ed_del_sel) {
                    memmove(&my_mz[ed_cur], &my_mz[ed_cur + 1], sizeof my_mz[0] * (size_t)(my_n - ed_cur - 1));
                    if (--my_n <= 0) { my_blank(&my_mz[0], "MAZE 1"); my_n = 1; }
                    if (ed_cur >= my_n) ed_cur = my_n - 1;
                    ed_dirty = 1; ed_rebuild(c); ed_cat_req = 1; ed_view = 0;
                } else { ed_view = 2; ed_sel = EDM_DEL; }
            }
        } else {                                         /* the maze */
            if (mv && ed_curs_mode) { ed_x = (ed_x + dx + 32) & 31; ed_y = ed_y + dy < 1 ? 31 : ed_y + dy > 31 ? 1 : ed_y + dy; }
            else if (mv) {                               /* the picker: left/right one piece, up/down one row */
                int k = ed_piece + dx + dy * ed_cols;
                if (dy && ed_have_pos) {                 /* (the grid's rows: the piece above / below, nearest column) */
                    int r = ed_row[ed_piece] + dy, j, best = -1;
                    for (j = 0; j < ED_NPCS; j++) if (ed_row[j] == r && (best < 0 || abs(ed_col[j] - ed_col[ed_piece]) < abs(ed_col[best] - ed_col[ed_piece]))) best = j;
                    k = best >= 0 ? best : ed_piece;
                }
                if (dy && (k < 0 || k >= ED_NPCS)) k = ed_piece;   /* (no row there: stay) */
                ed_piece = (k + ED_NPCS) % ED_NPCS;
            }
            if (ed_mouse_x >= 0 && (ed_mouse_b || ed_mouse_x != ed_mlx || ed_mouse_y != ed_mly)) { ed_x = ed_mouse_x; ed_y = ed_mouse_y < 1 ? 1 : ed_mouse_y; }
            ed_mlx = ed_mouse_x; ed_mly = ed_mouse_y;    /* (the mouse moves the cursor when it moves or paints) */
            if ((all & 0x40) && (pressed & 0x40 || (mv && ed_curs_mode))) ed_put(c, ed_pcs[ed_piece].code);
            else if ((all & 0x10) && (pressed & 0x10 || (mv && ed_curs_mode))) ed_put(c, 0x00);
            else if (ed_mouse_b & 1) ed_put(c, ed_pcs[ed_piece].code);   /* (mouse: left paints, right erases) */
            else if (ed_mouse_b & 2) ed_put(c, 0x00);
            if (pressed & 0x20) ed_curs_mode ^= 1;       /* C: the d-pad picks pieces / moves the cursor */
            if (pressed & 0x80) { ed_view = 2; ed_sel = 0; }
        }
    }
    if (quit) { ed_mode = 0; my_test = 0; ed_quit_req = 1; return; }   /* (g4host ends the game: the pause loop's exit) */
    ed_rebuild(c); ed_to_start();                        /* TEST PLAY: from the start, the maze fresh */
}
int mods_editor_on(void) { return ed_on; }
int mods_editor_mode(void) { return ed_mode && level_my; }
/* (user 2026-12-15: "trap walls and secret walls appear indistinguishable" -- in the editor only, g4host tints them:
   1 = secret wall, 2-4 = trap wall group 1-3 (user 2026-12-16: "each trap wall group its own shade"); the catalogue's maze too, so the picker's pictures match) */
int mods_editor_cell_tint(int cell)
{
    int v;
    if (!ed_on || cell < 0 || cell >= 1024) return 0;
    v = my_mz[ed_cur].map[cell];
    if (v >= 0x0A && v <= 0x0C) return 2 + (v - 0x0A);  /* trap floor tiles: the shade of the wall group they open (user 2026-12-16) */
    return v == 0x04 ? 1 : (v >= 0x07 && v <= 0x09) ? 2 + (v - 0x07) : 0;   /* (trap walls: 2, 3, 4 = groups 1, 2, 3) */
}
void mods_editor_resume(void) { if (ed_mode && level_my) ed_resume_req = 1; }
int mods_editor_quit_take(void) { int q = ed_quit_req; ed_quit_req = 0; return q; }
void mods_editor_mouse(int cx, int cy, int buttons) { ed_mouse_x = cx; ed_mouse_y = cy; ed_mouse_b = buttons; }
int mods_editor_cursor(int *x, int *y)
{
    if (!ed_on || ed_view || ed_cat_busy || (!ed_curs_mode && ed_mouse_x < 0)) return 0;   /* (picking: only with the mouse on the maze) */
    *x = ed_x; *y = ed_y; return 1;
}
int mods_editor_pieces(void) { return ED_NPCS; }
int mods_editor_piece_cell(int k, int *big) { *big = ed_pcs[k].code == 0x3C; return ed_cat_cell(k); }   /* (big: the dragon's 2 x 2, cell = its bottom-left) */
int mods_editor_piece_now(void) { return ed_piece; }
int mods_editor_piece_is_start(int k) { return ed_pcs[k].code == 0x0F; }
void mods_editor_pick(int k) { if (ed_on && k >= 0 && k < ED_NPCS) ed_piece = k; }
void mods_editor_set_cols(int n) { if (n > 0) ed_cols = n; }
void mods_editor_set_pos(int k, int row, int col) { if (k >= 0 && k < ED_NPCS && k < 128) { ed_row[k] = row; ed_col[k] = col; ed_have_pos = 1; } }
int mods_editor_section(int k, const char **name)       /* piece k's group, and its name when k starts one (else NULL) */
{
    int i, g = 0;
    for (i = 0; i < ED_NSECS; i++) if (k >= ed_secs[i].first) g = i;
    *name = ed_secs[g].first == k ? ed_secs[g].name : NULL;
    if (*name && g == 0) {                               /* (the walls: their colour by name too -- user 2026-12-14) */
        static char t[32];
        snprintf(t, sizeof t, "%s: %s", ed_secs[0].name, ed_wallc_names[my_mz[ed_cur].hdr[6] & 15]);
        *name = t;
    }
    return g;
}
int mods_editor_catalog_now(void) { return ed_cat_now; }
int mods_editor_catalog_busy(void) { return ed_cat_busy; }
void mods_editor_catalog_request(void) { ed_cat_req = 1; }
int mods_editor_menu_open(void) { return ed_on && ed_view >= 2; }
int mods_editor_lines(char (*l)[16], int max)           /* the panel's text while editing */
{
    int n = 0, k;
#define EL(...) do { if (n < max) snprintf(l[n++], 14, __VA_ARGS__); } while (0)   /* (13 letters: the panel is 104 px) */
    if (!ed_on) return 0;
    EL("MAZE EDITOR"); EL("MAZE %d OF %d", ed_cur + 1, my_n); EL("%.13s", my_mz[ed_cur].name); EL("%s", ed_dirty ? "(NOT SAVED)" : ed_saved_msg ? "SAVED" : "");
    if (ed_view == 2) {
        EL("");
        for (k = 0; k < EDM_N; k++) {
            char t[16]; ed_menu_text(k, t, sizeof t); EL("%c%s", k == ed_sel ? '>' : ' ', t);
            if (k == ed_sel) { ed_menu_value(k, t, sizeof t); if (t[0]) EL(" %s", t); }   /* (the chosen look: its name below;
                                                           the panel has room for one) */
        }
        EL(""); EL("B BACK");
    } else if (ed_view == 3) {
        const MyMaze *m = &my_mz[ed_cur]; uint32_t r = ed_rule_get(m); int x = ed_exit_idx(m);
        EL(""); EL("RULES (*=ON)");
        for (k = 0; k < ED_NRULES; k++) EL("%c%c%s", k == ed_rsel ? '>' : ' ', ed_rules[k].bit && (r & ed_rules[k].bit) ? '*' : ' ', ed_rules[k].name);
        EL("");
        if (ed_rules[ed_rsel].bit) { EL(" <%s>", r & ed_rules[ed_rsel].bit ? "ON" : "OFF"); EL("%s", ed_rules[ed_rsel].d1); EL("%s", ed_rules[ed_rsel].d2); }
        else { EL("<%s>", ed_exit_name[x]); EL("%s", ed_exit_d1[x]); EL("%s", ed_exit_d2[x]); }
        EL(""); EL("A CHANGE"); EL("B BACK");
    } else if (ed_view == 4) {
        static int blink; blink++;
        EL(""); EL("NAME:"); EL("%.12s%s", host_text(), (blink / 20) % 2 ? "-" : ""); EL("");
        EL("TYPE IT, THEN"); EL("ENTER"); EL("ESC: CANCEL"); EL("");
        EL("OR THE D-PAD:"); EL("UP/DN LETTER"); EL("RIGHT ADD"); EL("LEFT REMOVE"); EL("A DONE"); EL("B CANCEL");
    } else if (ed_view == 5) {
        EL(""); EL("DELETE MAZE"); EL("%d?", ed_cur + 1); EL("");
        EL("%cNO", ed_del_sel ? ' ' : '>'); EL("%cYES", ed_del_sel ? '>' : ' ');
        EL(""); EL("A CHOOSE"); EL("B BACK");
    } else {                                             /* (a line "\1": the picker's grid goes there; g4host) */
        EL(">%.12s", ed_pcs[ed_piece].name);
        EL("\1");
        if (ed_curs_mode || ed_mouse_x >= 0) { EL("CELL %d,%d", ed_x, ed_y); EL(" %.12s", ed_piece_name(my_mz[ed_cur].map[ed_y * 32 + ed_x])); }
        else { EL(""); EL(""); }
        if (ed_curs_mode) { EL("D-PAD CURSOR"); EL("A PUT"); EL("B ERASE"); EL("C PICK PIECE"); }
        else { EL("D-PAD PICK"); EL("MOUSE L PUT"); EL("MOUSE R ERASE"); EL("C CURSOR"); }
        EL("START MENU");
    }
#undef EL
    return n;
}

/* START KEY (user 2026-12-12, "DD 116: no keys within the spawn point to open the first door"): on a maze's first play frame,
   the cells player 1 can reach from the start (doors and walls stop it; breakable blocks, items and monsters don't) are
   searched; with no exit, transporter, trap tile or key among them and no key on any hero, a key is put on the nearest free
   floor 2+ cells away. Arcade and Record only, not in rooms or the editor. Game state only (lockstep-safe). */
static void start_key_check(M68K *c)
{
    static uint32_t last_rec; static int last_lv = -1;
    static short dist[1024]; static short q[1024];
    uint32_t rec = rd32(0xFFE75C); int lv = rd16(0xFFE760), m = rd16(0xFFE838), p, keys = 0, h, t, i, sx, sy, best = -1;
    int wx = rd8(0xFFE7B6), wy = rd8(0xFFE7B7);
    if (rec == last_rec && lv == last_lv) return;
    if ((int16_t)rd16(0xFF0B60) < 0) return;             /* (no hero in play yet) */
    last_rec = rec; last_lv = lv;
    if (!mods_enabled || (m != 0 && m != 3) || in_room || ed_on || rd8(0xFFE820)) return;
    for (p = 0; p < 4; p++) { uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p; if (rd16(pl + 0xD0)) keys += rd16(pl + 0xCC); }
    if (keys) return;
    sx = ((rd16(0xFF0042) + 8) >> 4) & 31; sy = ((rd16(0xFF0044) + 8) >> 4) & 31;
    for (i = 0; i < 1024; i++) dist[i] = -1;
    h = t = 0; dist[sy * 32 + sx] = 0; q[t++] = (short)(sy * 32 + sx);
    while (h < t) {
        int cell = q[h++], x = cell & 31, y = cell >> 5, d, k = rd8(0xFFE246 + (uint32_t)cell);
        if ((k >= 0x04 && k <= 0x06) || k == 0x13 || k == 0x14 || k == 0x1B) {
            if (getenv("G4MODDEBUG")) fprintf(stderr, "start key: not needed (%02X at %d,%d)\n", k, x, y);
            return; }
        if (!k && dist[cell] >= 2 && best < 0) best = cell;
        for (d = 0; d < 4; d++) {
            int nx = x + (d == 0) - (d == 1), ny = y + (d == 2) - (d == 3), n, nk;
            if (nx < 0 || nx > 31) { if (!wx) continue; nx &= 31; }
            if (ny < 1 || ny > 31) { if (!wy) continue; ny = ny < 1 ? 31 : 1; }
            n = ny * 32 + nx; if (dist[n] >= 0) continue;
            nk = rd8(0xFFE246 + (uint32_t)n);
            if (nk == 0x07 || nk == 0x08 || (nk >= 0x09 && nk <= 0x12 && nk != 0x10)) continue;
            dist[n] = (short)(dist[cell] + 1); q[t++] = (short)n;
        }
    }
    if (best < 0) return;
    set_cell(c, best, 0x1B);
    if (getenv("G4MODDEBUG")) fprintf(stderr, "start key: placed at %d,%d (start %d,%d)\n", best & 31, best >> 5, sx, sy);
}

/* HORDE MODE (user 2026-12-14: endless monster waves, 1-4 players co-op, best wave kept). Chosen on the BATTLE menu; plays as
   an Arcade game (joining, health, death as Arcade) in one of Gauntlet 4's 13 Battle arenas: their exits become walls and the
   start boxes (0x0E) open. Waves: 5 + 3n monsters, brought in one at a time at open floor 6-13 cells from the nearest hero
   (so they are near the screen and awake), kinds unlocked wave by wave, stronger later; a wave is over when no monster is
   left -> food (a potion every 3rd wave), then the next. */
static int horde_left, horde_state; static long horde_at; static uint32_t horde_rec;   /* (horde_wave: with horde_on) */
static int horde_live(void)                              /* monsters alive (records in the collision grid, type 4-24, not generators) */
{
    int k, n = 0;
    for (k = 0; k < 1024; k++) {
        uint32_t r = rd32(0xFFC246 + 4u * (uint32_t)k);
        if (!r || (r & 0x80000000u)) continue;
        {   uint16_t t = rd16(r & 0xFFFFFF); if (t >= 4 && t <= 24 && !(t & 3)) n++; }
    }
    return n;
}
static uint8_t horde_reach[1024];                       /* the cells a living hero can get to (horde_reach_fill) */
static int horde_walk(int cell)                          /* a hero can stand there: floor, pickups, transporters, doors */
{
    int v = rd8(0xFFE246 + (uint32_t)cell);
    return v == 0 || (v >= 0x01 && v <= 0x03) || v == 0x07 || v == 0x08 || (v >= 0x13 && v <= 0x2F && v != 0x1A);
}
static void horde_reach_fill(void)                       /* user 2026-12-14 (HORDE 12: monsters in the sealed corner rooms):
                                                           walking from every living hero (4 ways; round the edges only where
                                                           the arena wraps, $FFE7B6/7) and through transporters, which send a
                                                           hero to the nearest other one (Chebyshev, as 0x6D92; ties: all) */
{
    static int16_t q[1024]; int h = 0, t = 0, p, k, hw = rd8(0xFFE7B6) != 0, vw = rd8(0xFFE7B7) != 0;
    static const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
    memset(horde_reach, 0, sizeof horde_reach);
    for (p = 0; p < 4; p++) {
        uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p; int cell;
        if (!rd16(pl + 0xD0) || rd8(pl + 0x61) || (int16_t)rd16(pl + 0xB8) <= 0) continue;
        cell = (((rd16(pl + 4) + 8) >> 4) & 31) * 32 + (((rd16(pl + 2) + 8) >> 4) & 31);
        if (!horde_reach[cell]) { horde_reach[cell] = 1; q[t++] = (int16_t)cell; }
    }
    while (h < t) {
        int c2 = q[h++], x = c2 & 31, y = c2 >> 5;
        for (k = 0; k < 4; k++) {
            int nx = x + dx[k], ny = y + dy[k], n;
            if ((nx < 0 || nx > 31) && !hw) continue;
            if ((ny < 0 || ny > 31) && !vw) continue;
            n = (ny & 31) * 32 + (nx & 31);
            if (horde_reach[n] || !horde_walk(n)) continue;
            horde_reach[n] = 1; q[t++] = (int16_t)n;
        }
        if (rd8(0xFFE246 + (uint32_t)c2) == 0x13) {      /* a transporter: on to the nearest other one's open sides */
            int e, bd = 99;
            for (e = 0; e < 1024; e++) if (e != c2 && rd8(0xFFE246 + (uint32_t)e) == 0x13) {
                int ax = abs((e & 31) - x), ay = abs((e >> 5) - y), d3 = ax > ay ? ax : ay; if (d3 < bd) bd = d3; }
            for (e = 0; e < 1024 && bd < 99; e++) if (e != c2 && rd8(0xFFE246 + (uint32_t)e) == 0x13) {
                int ax = abs((e & 31) - x), ay = abs((e >> 5) - y), d3 = ax > ay ? ax : ay;
                if (d3 != bd) continue;
                for (k = 0; k < 4; k++) {
                    int n = (((e >> 5) + dy[k]) & 31) * 32 + (((e & 31) + dx[k]) & 31);
                    if (horde_reach[n] || !horde_walk(n) || rd8(0xFFE246 + (uint32_t)n) == 0x13) continue;
                    horde_reach[n] = 1; q[t++] = (int16_t)n;
                }
            }
        }
    }
}
static int horde_cell(int dmin, int dmax)                /* an open floor cell that far from the nearest hero, inside the game's
                                                           active area $FFE748 (only objects there move: the camera's view
                                                           + 16 px) when it can (-1: none) */
{
    int tries, p, x0 = (rd16(0xFFE748) + 16) >> 4, x1 = (rd16(0xFFE74A) - 16) >> 4, y0 = (rd16(0xFFE74C) + 16) >> 4, y1 = (rd16(0xFFE74E) - 16) >> 4;
    int w = ((x1 - x0) & 31) + 1, h = ((y1 - y0) & 31) + 1;
    for (tries = 0; tries < 300; tries++) {
        int cell = tries < 200 ? (((y0 + horde_rnd(h)) & 31) * 32 + ((x0 + horde_rnd(w)) & 31)) : 32 + horde_rnd(1024 - 64),
            x = cell & 31, y = cell >> 5, near = 99;
        if (y == 0 || y == 31) continue;
        if (x == 0 || x == 31 || rd8(0xFFE246 + (uint32_t)cell) || rd32(0xFFC246 + 4u * (uint32_t)cell) || !horde_reach[cell]) continue;
        for (p = 0; p < 4; p++) {
            uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p; int dx, dy, d;
            if (!rd16(pl + 0xD0) || (int16_t)rd16(pl + 0xB8) <= 0) continue;
            dx = abs(((rd16(pl + 2) + 8) >> 4) - x); dy = abs(((rd16(pl + 4) + 8) >> 4) - y); d = dx > dy ? dx : dy;
            if (d < near) near = d;
        }
        if (near >= dmin && near <= dmax) return cell;
    }
    return -1;
}
static int horde_in_view(int cell)                      /* inside the game's active area $FFE748 (cells) */
{
    int x0 = (rd16(0xFFE748) + 16) >> 4, x1 = (rd16(0xFFE74A) - 16) >> 4, y0 = (rd16(0xFFE74C) + 16) >> 4, y1 = (rd16(0xFFE74E) - 16) >> 4;
    return (((cell & 31) - x0) & 31) <= ((x1 - x0) & 31) && (((cell >> 5) - y0) & 31) <= ((y1 - y0) & 31);
}
static void horde_pull(int stranded_only)                /* monsters waiting outside the view (frozen there: the game moves only
                                                           what is near the camera), or where no hero can get to, come to
                                                           open floor inside it (stranded_only: just the second kind) */
{
    int k, n = 0;
    horde_reach_fill();
    for (k = 0; k < 1024 && n < 4; k++) {
        uint32_t r = rd32(0xFFC246 + 4u * (uint32_t)k), to;
        int cell;
        if (!r || (r & 0x80000000u)) continue;
        {   uint16_t t = rd16(r & 0xFFFFFF); if (t < 4 || t > 24 || (t & 3)) continue; }
        if (stranded_only ? horde_reach[k] : (horde_in_view(k) && horde_reach[k])) continue;
        if ((cell = horde_cell(4, 12)) < 0 || !horde_in_view(cell)) continue;
        r &= 0xFFFFFF; to = 0xFFC246 + 4u * (uint32_t)cell;
        wr32(0xFFC246 + 4u * (uint32_t)k, 0); wr32(to, r);   /* (as 0x18ED2 places one: grid long, +$12 back, pixel position) */
        wr32(r + 0x12, to); wr16(r + 2, (uint16_t)((cell & 31) << 4)); wr16(r + 4, (uint16_t)((cell >> 5) << 4));
        if (getenv("G4HORDELOG")) fprintf(stderr, "f%ld horde: %X from (%d,%d) to (%d,%d)\n", cur_frame, rd16(r), k & 31, k >> 5, cell & 31, cell >> 5);
        n++;
    }
}
static void horde_tick(M68K *c)
{
    uint32_t rec = rd32(0xFFE75C);
    int w;
    horde_clock++;                                       /* (Horde's own frame count, not the host's: identical on every copy
                                                           online; the logs print it as f..) */
    if (rec != horde_rec) {                              /* the arena is new: open it up, wave 1 soon */
        int k;
        horde_rec = rec;
        for (k = 0; k < 1024; k++) {
            int v = rd8(0xFFE246 + (uint32_t)k);
            if (v >= 0x04 && v <= 0x06) set_cell(c, k, 0x09);   /* (exits: walls) */
            else if (v == 0x0E) set_cell(c, k, 0x00);           /* (start boxes: open) */
        }
        horde_wave = 0; horde_state = 2; horde_at = horde_clock + 150;
        if (horde_best) snprintf(banner, sizeof banner, "HORDE MODE  BEST: WAVE %d", horde_best);
        else snprintf(banner, sizeof banner, "HORDE MODE");
        banner_until = cur_frame + 140;
        return;
    }
    w = horde_wave;
    wr16(0xFFE7EC, 0); wr16(0xFFE7EE, 0);                /* (Gauntlet 4's idle rule, 0x3D16: at 0x2C10 frames every wall becomes an
                                                           exit -- never in a horde) */
    if (getenv("G4HORDELOG") && horde_clock % 300 == 0) {
        int k; fprintf(stderr, "f%ld horde: wave %d state %d, %d to come, %d alive; p1 hp %d joined %d; list %d, p1 A6 %d B0 %d; p1 %d,%d;", horde_clock, w, horde_state, horde_left, horde_live(), (int16_t)rd16(0xFF0040 + 0xB8), rd16(0xFF0040 + 0xD0), (int16_t)rd16(0xFFAF14), rd16(0xFF0040 + 0xA6), (int16_t)rd16(0xFF0B60), rd16(0xFF0042) >> 4, rd16(0xFF0044) >> 4); fprintf(stderr, " cam %d,%d rect %d %d %d %d e744 %d %d;", rd16(0xFFE740), rd16(0xFFE742), rd16(0xFFE748), rd16(0xFFE74A), rd16(0xFFE74C), rd16(0xFFE74E), rd16(0xFFE744), rd16(0xFFE746));
        for (k = 0; k < 1024; k++) { uint32_t r = rd32(0xFFC246 + 4u * (uint32_t)k);
            if (r && !(r & 0x80000000u)) { int b; r &= 0xFFFFFF; fprintf(stderr, " %X@%d,%d(%d,%d)", rd16(r), k & 31, k >> 5, rd16(r + 2), rd16(r + 4));
                if (getenv("G4HORDEREC")) { fprintf(stderr, "["); for (b = 0; b < 0x30; b++) fprintf(stderr, "%02X", rd8(r + (uint32_t)b)); fprintf(stderr, "]"); } } }
        fprintf(stderr, "\n");
    }
    if (getenv("G4HORDEMAP") && horde_clock >= atol(getenv("G4HORDEMAP")) && horde_clock % 30 == 0) {   /* test aid: the arena's codes */
        int x, y; fprintf(stderr, "f%ld horde map:\n", horde_clock);
        for (y = 0; y < 32; y++) { for (x = 0; x < 32; x++) fprintf(stderr, "%02X", rd8(0xFFE246 + (uint32_t)(y * 32 + x))); fprintf(stderr, "\n"); }
    }
    if (horde_state == 2) {                              /* between waves */
        if (horde_clock < horde_at) return;
        horde_wave = ++w; horde_left = 5 + 3 * w; if (horde_left > 60) horde_left = 60;
        horde_panel_wave(c);
        horde_state = 0; horde_at = horde_clock + 60;
        snprintf(banner, sizeof banner, "WAVE %d", w); banner_until = cur_frame + 120;
        if (getenv("G4MODDEBUG") || getenv("G4HORDELOG")) fprintf(stderr, "f%ld horde: wave %d, %d monsters\n", horde_clock, w, horde_left);
        return;
    }
    if (horde_state == 0) {                              /* bringing them in */
        int gap = 36 - 2 * w, live;
        if (gap < 10) gap = 10;
        if (horde_clock < horde_at) return;
        live = horde_live();
        if (live >= 26) { horde_at = horde_clock + gap; return; }   /* (a cap: the game's object pool) */
        horde_reach_fill();
        {   int cell = horde_cell(4, 12), kinds = w >= 4 ? 5 : w >= 3 ? 4 : w >= 2 ? 3 : 2, r = horde_rnd(10), lvl, code;
            static const int base[5] = {0x80, 0x88, 0x90, 0xA0, 0x98};   /* ghost grunt demon lobber sorcerer (+ strength 0-2) */
            lvl = w < 3 ? 0 : w < 6 ? (r < 5) : w < 9 ? 1 + (r < 4) : 2;
            code = base[horde_rnd(kinds)] + lvl;
            if (w >= 6 && w % 3 == 0 && horde_left == 5 + 3 * w - 1) code = 0xA8;   /* (a Death every 3rd wave from 6) */
            if (cell >= 0) {
                uint32_t r; int n = (int16_t)rd16(0xFFAF14) + 1;
                spawn_monster(c, cell, code);
                r = rd32(0xFFC246 + 4u * (uint32_t)cell);    /* (into the frame's object list, as a generator's monster
                                                           0xADAE: the list is only refilled as cells scroll into view) */
                if (r && !(r & 0x80000000u) && n < 280) { wr16(0xFFAF14, (uint16_t)n); wr32(0xFFAA64 + 4u * (uint32_t)n, r); }
                if (getenv("G4HORDELOG")) fprintf(stderr, "f%ld horde: %02X at (%d,%d), %d to come, %d alive\n", horde_clock, code, cell & 31, cell >> 5, horde_left - 1, live + 1);
                horde_left--;
            }
        }
        horde_at = horde_clock + gap;
        if (horde_left <= 0) horde_state = 1;
        return;
    }
    {   long hf; int hv;                                 /* test aid: G4HORDEHP=frame,health sets player 1's health then */
        if (getenv("G4HORDEHP") && sscanf(getenv("G4HORDEHP"), "%ld,%d", &hf, &hv) == 2 && cur_frame == hf) wr16(0xFF0040 + 0xB8, (uint16_t)hv); }
    if (getenv("G4HORDECLEAR") && horde_state == 1 && horde_clock % 300 == 0) {   /* test aid: the wave's monsters vanish (records
                                                           not given back to the pool -- tests only) */
        int k; for (k = 0; k < 1024; k++) { uint32_t r = rd32(0xFFC246 + 4u * (uint32_t)k);
            if (r && !(r & 0x80000000u) && rd16(r & 0xFFFFFF) >= 4 && rd16(r & 0xFFFFFF) <= 24) { wr16(r & 0xFFFFFF, 0); wr32(0xFFC246 + 4u * (uint32_t)k, 0); } }
    }
    if (horde_state != 2 && horde_clock % 120 == 60) horde_pull(1);   /* (stranded where no hero can go -- e.g. a hero moved through a
                                                           transporter: at once, every 2 s) */
    if (horde_state == 1 && horde_clock % 15 == 0) {      /* the last ones: brought into view if nothing died for 10 s */
        static int last_live; static long since;
        int live = horde_live();
        if (live != last_live) { last_live = live; since = horde_clock; }
        else if (live && horde_clock - since >= 600) { horde_pull(0); since = horde_clock; }
    }
    if (horde_state == 1 && horde_clock % 15 == 0 && !horde_live()) {   /* the wave is beaten */
        int cell; horde_reach_fill(); cell = horde_cell(2, 8);
        if (w > horde_best) horde_best = w;              /* (written by opt_tick) */
        {   int p; long long pay = 10000LL * w;          /* shop points: 10K x the wave, to each hero still standing */
            for (p = 0; p < 4; p++) { uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p;
                if (rd16(pl + 0xD0) && !rd8(pl + 0x61)) shop_award(p, pay, "horde wave"); } }
        if (cell >= 0) set_cell(c, cell, 0x22);
        if (w % 3 == 0 && (cell = horde_cell(2, 8)) >= 0) set_cell(c, cell, 0x23);
        snprintf(banner, sizeof banner, w >= horde_best && w > 1 ? "NEW BEST: WAVE %d +%dK" : "WAVE %d CLEARED +%dK", w, 10 * w);   /* (27 characters fit) */
        banner_until = cur_frame + 150;
        if (getenv("G4MODDEBUG") || getenv("G4HORDELOG")) fprintf(stderr, "f%ld horde: wave %d cleared\n", horde_clock, w);
        horde_state = 2; horde_at = horde_clock + 210;
    }
}
static void play_tick(M68K *c)
{
    music_volume_watch(c);
    shop_tick(c);                                        /* a hero joined: shop upgrades (Arcade, Quest) */
    if (getenv("G4SHOTSPDLOG") && cur_frame >= atol(getenv("G4SHOTSPDLOG")) && cur_frame < atol(getenv("G4SHOTSPDLOG")) + 40) {
        uint32_t pl = 0xFF0040;                          /* test aid: player 1's shot speed and the projectiles' positions */
        fprintf(stderr, "f%ld shotspd: $2B0 %d $268 %d steps", cur_frame, (int16_t)rd16(pl + 0x2B0), (int16_t)rd16(pl + 0x268));
        for (int k = 0; k < 16; k++) fprintf(stderr, " %d", rd8(pl + 0x35 + (uint32_t)k));
        for (int s = 0; s < 20; s++) { uint32_t q = 0xFFA834 + 0x1Cu * (uint32_t)s; if (rd16(q)) fprintf(stderr, " | s%d %04X %d,%d", s, rd16(q), rd16(q + 2), rd16(q + 4)); }
        fprintf(stderr, "\n");
    }
    floor_frame = cur_frame;
    start_key_check(c);
    {   int p;                                           /* jumps waiting for this frame (transporters, ...): every maze --
                                                           they were only done for Gauntlet II-style mazes, so in Gauntlet
                                                           (G1) mazes a hero stood on a transporter for ever (user 2026-12-12) */
        for (p = 0; p < 4; p++)
            if (teleport_to[p]) {
                if (mods_quest_nes()) push_off(teleport_to[p] - 1);   /* a monster on the landing cell is displaced */
                move_hero(0xFF0040 + 0x2C4u * (uint32_t)p, teleport_to[p] - 1); teleport_to[p] = 0;
            } }
    if (getenv("G4POS2LOG") && cur_frame % 10 == 0) { uint32_t q = 0xFF0040 + 0x2C4; fprintf(stderr, "f%ld p2 %d,%d pad %02X B2 %d 138 %X 5A %d p1 %d,%d box %d %d %d %d cam %d,%d\n", cur_frame,   /* test aid */
        rd16(q + 2), rd16(q + 4), rd8(q + 0x22), rd16(q + 0xB2), rd16(q + 0x138), rd16(q + 0x5A), rd16(0xFF0042), rd16(0xFF0044), rd16(0xFFE750), rd16(0xFFE752), rd16(0xFFE754), rd16(0xFFE756), rd16(0xFFE740), rd16(0xFFE742)); }
    {   const char *w1 = getenv("G4WARP1AT"); int x1, y1;   /* test aid: G4WARP1AT=frame,x,y puts player 1 there (any maze) */
        if (w1 && sscanf(w1, "%*d,%d,%d", &x1, &y1) == 2 && cur_frame == atol(w1)) {
            move_hero(0xFF0040, (y1 & 31) * 32 + (x1 & 31));
            wr16(0xFFE740, (uint16_t)((x1 * 16 - 0x64) & 0x1FF)); wr16(0xFFE742, (uint16_t)((y1 * 16 - 0x68) & 0x1FF));
            {   int cx, cy; if (sscanf(w1, "%*d,%*d,%*d,%d,%d", &cx, &cy) == 2) { wr16(0xFFE740, (uint16_t)cx); wr16(0xFFE742, (uint16_t)cy); } } } }
                                                         /* (,camx,camy: the camera there too) */
    {   const char *w2 = getenv("G4WARP2AT"); int x2, y2;   /* test aid: G4WARP2AT=frame,x,y puts player 2 there */
        if (w2 && sscanf(w2, "%*d,%d,%d", &x2, &y2) == 2 && cur_frame == atol(w2)) move_hero(0xFF0040 + 0x2C4, (y2 & 31) * 32 + (x2 & 31)); }
    if (getenv("G4REDUCETEXT")) { wr8(0xFFE78A, 1); wr8(0xFFE78F, 1); }   /* test aid: Reduce Text on */
    {   long pf; int pc;                                 /* test aid: G4PUTAT=frame,code puts that map code just right of player 1 */
        if (getenv("G4PUTAT") && sscanf(getenv("G4PUTAT"), "%ld,%x", &pf, &pc) == 2 && cur_frame == pf) {
            int x = ((rd16(0xFF0042) + 8) >> 4) & 31, y = ((rd16(0xFF0044) + 8) >> 4) & 31;
            set_cell(c, y * 32 + ((x + 1) & 31), pc); fprintf(stderr, "f%ld G4PUTAT: %02X at (%d,%d)\n", cur_frame, pc, (x + 1) & 31, y); } }
    if (getenv("G4CORNERAT") && cur_frame == atol(getenv("G4CORNERAT"))) {   /* test aid: a corner gap below-right of
                                                           player 1: walls (x+1,y) (x,y+1) (x+2,y+1) (x+1,y+2), open diagonal */
        uint32_t pl = 0xFF0040; int x = ((rd16(pl + 2) + 7) & 0x1F0) >> 4, y = ((rd16(pl + 4) + 8) & 0x1F0) >> 4, k;
        for (k = 1; k <= 6; k++) set_cell(c, (x + k) + 32 * (y + k), 0x00);
        set_cell(c, (x + 1) + 32 * y, 0x09); set_cell(c, x + 32 * (y + 1), 0x09);
        set_cell(c, (x + 2) + 32 * (y + 1), 0x09); set_cell(c, (x + 1) + 32 * (y + 2), 0x09);
        fprintf(stderr, "f%ld corner gap at (%d,%d)-(%d,%d), hero px (%d,%d)\n", cur_frame, x, y, x + 1, y + 1, rd16(pl + 2), rd16(pl + 4));
    }
    if (getenv("G4TILEPUT") && rd16(0xFFE838) == 1 && rd16(0xFFE842) == 0) {    /* test aid: that tile code under player 1 each frame (Quest);
                                                           with G4TILEPUT, player 1 also keeps 3 potions */
        uint32_t pl = 0xFF0040; int x = ((rd16(pl + 2) + 7) & 0x1F0) >> 4, y = (rd16(pl + 4) + 8) & 0x1F0;
        wr8(0xFFE246 + (uint32_t)(x + 2 * y), (uint8_t)atoi(getenv("G4TILEPUT")));
        if (rd16(pl + 0xCE) < 3) wr16(pl + 0xCE, 3);
    }
    if (getenv("G4EDREBUILD") && cur_frame == atol(getenv("G4EDREBUILD")) && level_my) {   /* test aid: MY MAZES maze 1
                                                           changed (a wall line), rebuilt in place (0x18D8C) */
        int k; for (k = 3; k < 28; k++) my_mz[0].map[16 * 32 + k] = 0x02;
        my_mz[0].map[6 * 32 + 6] = 0x31;
        my_build(); wr32(0xFFE75C, G2_BASE + rd32(G2_BASE + 72));
        g2_cell_rec = 0; g2_level_features();
        {   M68K s2 = *c; JSR(c, 0x0FD020, 0x018D8C); s2.a[7] = c->a[7]; s2.a[6] = c->a[6]; *c = s2; }
        fprintf(stderr, "f%ld editor test: maze rebuilt\n", cur_frame);
    }
    if (ed_enter && ed_hero_in()) ed_enter++;           /* (the maze needs a moment on screen after play starts: frozen
                                                           at once, the level's instructions picture stayed up) */
    if (ed_mode && level_my && (ed_enter > 30 || ed_resume_req) && !rd16(0xFFE7EA) && !rd8(0xFFE820) && ed_hero_in()) {   /* MAZE EDITOR */
        ed_enter = 0; ed_loop(c);
        if (!ed_mode) { orig_play_tick(c); return; }
    }
    if (rd16(0xFFE7EA)) { orig_play_tick(c); return; } /* a hint box holds the game (0x958): everything
                                                          waits, as Gauntlet 4's own monsters and thief do */
    play_frame = cur_frame;
    if (getenv("G4RECDUMP") && cur_frame >= atol(getenv("G4RECDUMP"))) {   /* test aid: the monster records in the grid (once) */
        static int done; int k, b; if (done++) goto rec_done; for (k = 0; k < 1024; k++) { uint32_t r = rd32(0xFFC246 + 4u * (uint32_t)k);
            if (!r || (r & 0x80000000u)) continue; r &= 0xFFFFFF;
            fprintf(stderr, "rec %06X @%d,%d: ", r, k & 31, k >> 5); for (b = 0; b < 0x40; b++) fprintf(stderr, "%02X", rd8(r + (uint32_t)b)); fprintf(stderr, "\n"); }
        rec_done:;
    }
    if (horde_on && rd16(0xFFE838) == 0) horde_tick(c);
    floor_collect();                                     /* Gauntlet II floors (mods_floor_px) */
    if (getenv("G4MAPDUMP")) {                           /* test aid: the map ($FFE246) once per level */
        static uint32_t last; uint32_t r = rd32(0xFFE75C) ^ rd16(0xFFE846);
        if (cur_frame % 300 == 0) fprintf(stderr, "f%ld hero %d,%d\n", cur_frame, rd16(0xFF0042) / 16, rd16(0xFF0044) / 16);
        if (r != last) { int x, y; last = r; fprintf(stderr, "map floor %d (hero %d,%d):\n", rd16(0xFFE846), rd16(0xFF0042) / 16, rd16(0xFF0044) / 16);
            for (y = 0; y < 32; y++) { fprintf(stderr, "%2d ", y); for (x = 0; x < 32; x++) fprintf(stderr, "%02X", rd8(0xFFE246 + (uint32_t)(y * 32 + x))); fprintf(stderr, "\n"); }
            if (g2_active) { fprintf(stderr, "extras (g2_cell type; lower case = drawn hidden):\n");   /* (+ the Gauntlet II extras) */
                for (y = 0; y < 32; y++) { fprintf(stderr, "%2d ", y); for (x = 0; x < 32; x++) { int k = y * 32 + x;
                    fprintf(stderr, wall_hidden(k) ? "%02x" : "%02X", g2_cell[k]); } fprintf(stderr, "\n"); } } } }
    if (getenv("G4SAYALL") && cur_frame >= atol(getenv("G4SAYALL")) && (cur_frame - atol(getenv("G4SAYALL"))) % 150 == 0) {
        long n = (cur_frame - atol(getenv("G4SAYALL"))) / 150;   /* test aid: speak phrase n (0x1F616), one every 2.5 s */
        if (n < 0x34) { M68K save = *c; c->a[0] = 0xFF0040; c->d[1] = (uint32_t)n; JSR(c, 0x003DA0, 0x01F616);
                        save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save; fprintf(stderr, "f%ld say %ld\n", cur_frame, n); }
    }
    {   const char *da = getenv("G4DLGAT");              /* test aid: G4DLGAT=frame,list(hex)[,b] shows that dialogue list
                                                           with 0x174E2 (b: 0x17588), as the merchant / crystal code does */
        if (da && cur_frame == atol(da) && strchr(da, ',')) {
            const char *l = strchr(da, ',') + 1; uint32_t list = (uint32_t)strtoul(l, NULL, 16); int b = strchr(l, ',') != NULL;
            M68K save = *c; uint32_t sp = c->a[7];
            c->a[7] -= 2; wr16(c->a[7], b ? 4 : 0x16); c->a[7] -= 2; wr16(c->a[7], 3); c->a[7] -= 2; wr16(c->a[7], 0x12C);
            c->a[7] -= 4; wr32(c->a[7], list);
            JSR(c, 0x003DA0, b ? 0x017588 : 0x0174E2);
            c->a[7] = sp; save.a[6] = c->a[6]; *c = save;
            fprintf(stderr, "f%ld dialogue test %06X done\n", cur_frame, list);
        } }
    if (getenv("G4PWTEST") && cur_frame == atol(getenv("G4PWTEST"))) {   /* test aid: player 1's Quest password made
                                                           (0x12986) as the chosen hero, then read back (0x12C08) with the
                                                           Warrior chosen: the hero should come back from the password */
        extern int16_t g4_hero_class_tab[4]; M68K save = *c; char pw[31]; int k; uint16_t f14a = rd16(0xFF0040 + 0x14A);
        c->a[0] = 0xFF0040; c->a[4] = c->a[7] - 0x400; JSR(c, 0x003DA0, 0x012986);
        for (k = 0; k < 30; k++) pw[k] = (char)rd8(0xFF0040 + 0x17F + (uint32_t)k); pw[30] = 0;
        fprintf(stderr, "pw test: hero %d -> \"%s\" ($14A %d)\n", g4_hero_class_tab[0], pw, f14a);
        g4_hero_class_tab[0] = 0; *c = save;
        c->a[0] = 0xFF0040; c->a[4] = c->a[7] - 0x400; JSR(c, 0x003DA0, 0x012C08);
        fprintf(stderr, "pw test: decode z %d -> hero %d ($14A %d)\n", c->z, g4_hero_class_tab[0], rd16(0xFF0040 + 0x14A));
        if (getenv("G4PWTESTB")) {                       /* the same with the Record-mode password (0x183E6 / 0x18542) */
            g4_hero_class_tab[0] = (int16_t)atoi(getenv("G4PWTESTB")); *c = save;
            c->a[0] = 0xFF0040; c->a[4] = c->a[7] - 0x400; JSR(c, 0x003DA0, 0x0183E6);
            for (k = 0; k < 30; k++) pw[k] = (char)rd8(0xFF0040 + 0x1D3 + (uint32_t)k);
            fprintf(stderr, "pw test B: hero %d -> \"%s\"\n", g4_hero_class_tab[0], pw);
            g4_hero_class_tab[0] = 0; *c = save;
            c->a[0] = 0xFF0040; c->a[4] = c->a[7] - 0x400; JSR(c, 0x003DA0, 0x018542);
            fprintf(stderr, "pw test B: decode z %d -> hero %d\n", c->z, g4_hero_class_tab[0]);
        }
        save.a[7] = c->a[7]; save.a[6] = c->a[6]; *c = save;
    }
    {   const char *fa = getenv("G4FXAT");               /* test aid: G4FXAT=frame,n plays effect n once */
        if (fa && cur_frame == atol(fa) && strchr(fa, ',')) g2_fx(atoi(strchr(fa, ',') + 1)); }
    if (g3_poison_pending && level_set_g3 && g2_active) {   /* GAUNTLET III: its poisoned food (extras 26) */
        int i; g3_poison_pending = 0; n_g3_poison = 0;
        for (i = 32; i < 1024 && n_g3_poison < 64; i++)
            if (g2_cell[i] == 26) {
                uint32_t e = rd32(0xFFC246 + 4u * (uint32_t)i);
                if (e && !(e & 0x80000000u)) { g3_poison[n_g3_poison].obj = e & 0xFFFFFF; g3_poison[n_g3_poison].cell = i; n_g3_poison++; }
            }
        if (getenv("G4MODDEBUG")) {
            fprintf(stderr, "GAUNTLET III: %d poisoned food", n_g3_poison);
            for (i = 0; i < n_g3_poison; i++) fprintf(stderr, " (%d,%d)", g3_poison[i].cell & 31, g3_poison[i].cell >> 5);
            fprintf(stderr, "\n");
        }
    } else if (level_set_g3 && g2_active) {             /* poisoned food shot (or otherwise gone) since the last
                                                           frame: off the list, so the next ordinary food is not
                                                           taken for it (eating is checked at once in pickup_step) */
        int k;
        for (k = 0; k < n_g3_poison; k++) {
            uint32_t o = g3_poison[k].obj; int cell = g3_poison[k].cell;
            if (rd16(o) == 0x0020 && (rd32(0xFFC246 + 4u * (uint32_t)cell) & 0xFFFFFF) == o) continue;
            if (g2_cell[cell] == 26) g2_cell[cell] = 0;
            if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld GAUNTLET III: poisoned food at (%d,%d) gone\n", cur_frame, cell & 31, cell >> 5);
            if (mods_quest_nes()) {                      /* GAUNTLET III (the NES quest): shooting the poison slows the monsters
                                                            for 30 s (user 2026-11-29: "the player is going to need all the help");
                                                            eaten poison never gets here (pickup_step takes it off the list) */
                slow_timer = 1800;
                snprintf(banner, sizeof banner, "SHOOTING POISON SLOWS MONSTERS"); banner_until = cur_frame + 150;
            }
            g3_poison[k--] = g3_poison[--n_g3_poison];
        }
    }
    if (item_pending && level_set_g2 && !level_set_g3 && g2_active && !in_room) {   /* the extra item (see poison_obj) */
        uint32_t r = (uint32_t)rd16(0xFFE7E8) * 31u + rd16(0xFFE7E4);
        item_pending = 0;
        const char *force = getenv("G4EXTRAITEM");     /* test aid: potion / poison, always */
        if ((rd16(0xFFE760) >= 3 && (r % 64) < 24) || force) {
            int poison = force ? force[1] == 'o' && force[2] == 'i' : ((r / 64) % 64) >= 32, k, cell = -1;
            for (k = 0; k < 400 && cell < 0; k++) {
                int t = (int)((r * 7919u + (uint32_t)k * 613u) % 992u) + 32;
                if (!rd8(0xFFE246 + (uint32_t)t) && !rd32(0xFFC246 + 4u * (uint32_t)t) && !g2_cell[t]) cell = t;
            }
            if (cell >= 0) {
                set_cell(c, cell, poison ? 0x25 : 0x23);       /* poison on 0x25: the food shots destroy */
                if (poison) { poison_cell = cell; poison_obj = rd32(0xFFC246 + 4u * (uint32_t)cell) & 0xFFFFFF; g2_cell[cell] = 26; }
                if (getenv("G4MODDEBUG")) fprintf(stderr, "extra item: %s at (%d,%d)\n", poison ? "poison" : "potion", cell & 31, cell >> 5);
            }
        }
    }
    {   const char *t = getenv("G4SLOWAT");               /* test aid: monsters slowed (as by a poison shot) at that frame */
        if (t && cur_frame == atol(t)) slow_timer = 600; }
    if (slow_timer > 0) slow_timer--;
    if (level_set_g2 && g2_active) { slow_sound_tick(); rock_sound_tick(); }
    if (magic_frame >= 0 && cur_frame - magic_frame >= 2) {   /* super sorcerers killed by magic come back */
        int j;
        for (j = 0; j < magic_saved_n; j++) {
            int k = magic_saved_k[j], cell = magic_saved_cell[j];
            uint32_t e;
            if (rd16(super_sorc[k]) == 0x0010) {         /* not killed (e.g. blinked out): stunned all the same */
                if (super_cool[k] < 300) super_cool[k] = 300;
                if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld super sorcerer %d stunned by magic\n", cur_frame, k);
                continue;
            }
            if (rd32(0xFFC246 + 4u * (uint32_t)cell)) continue;   /* the square is taken */
            spawn_monster(c, cell, 0x9A);
            e = rd32(0xFFC246 + 4u * (uint32_t)cell);
            if (e && !(e & 0x80000000u) && rd16(e & 0xFFFFFF) == 0x0010) { super_sorc[k] = e & 0xFFFFFF; super_cool[k] = 300; }
            if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld super sorcerer %d stunned, not killed, by magic\n", cur_frame, k);
        }
        magic_frame = -1;
    }
    if (rule_say && level_set_g3 && g2_active) {        /* GAUNTLET III: the Atari's messages (rule_say is
                                                           cleared by the narration below, which runs too) */
        if (g3_troom) ;                                /* room_tick shows "TREASURE ROOM: nn SECONDS" */
        else if (pvp_rule & 2) snprintf(banner, sizeof banner, "SHOTS NOW HURT OTHER PLAYERS");
        else if (pvp_rule & 1) snprintf(banner, sizeof banner, "SHOTS NOW STUN OTHER PLAYERS");
        if (!g3_troom && pvp_rule) banner_until = cur_frame + 240;
    }
    if (rule_say && level_set_g2 && g2_active) {        /* narration: the maze's rules, once at its start */
        rule_say = 0;
        hpot_due = rd16(0xFFE760) >= 6 && room_kind != 1 && hpot_count == 0;   /* (a hidden potion: see below) */
        if (rd16(0xFFE760) >= 6 && !in_room) {         /* arcade 0x483BA: from level 6, 1 in 8 (rnd(16) > 13) a taunt
                                                           (was: user 2026-11-22, after level 8, 1 in 2) */
            static const short taunt[3] = {17, 14, 32};  /* "try this level now", "try and find the way out",
                                                           "let's see you get out of here" */
            if (g2_rnd(16, 22) > 13) g2_say(taunt[g2_rnd(3, 23)]);
        }
        if (inv_rule) g2_say(179);                     /* "some walls are invisible" */
        if (pvp_rule & 2) g2_say(112);                 /* "your shots now hurt other players" */
        else if (pvp_rule & 1) g2_say(98);             /* "your shots now stun other players" (sound test 140) */
        if (g2_mark[4] == 27) g2_say(180);             /* "exits may move around" (sound test 206) */
    }
    if (hpot_due && level_set_g2 && !level_set_g3 && g2_active) {
        /* HIDDEN POTION (Gauntlet II 0x43F68 / 0x42E9A, traced 2026-12-04): at a maze's start, from level 6, not in a
           secret room, when the countdown $904B7E is 0: object 0x3D (one of 6 power potions, picture 0xA728 + rnd(6) x 4)
           on a random empty square (rnd(0x3E0) + 0x20, then + 0x51 until free), and the countdown = 3 (-1 at the end of
           each normal maze after level 6) -> levels 6, 10, 14, ... The maze-start message (0x4BE24, same condition):
           "FIND THE HIDDEN POTION", said 1 in 4 (sound test 155). Here a Gauntlet 4 power potion 0x26-0x2B. */
        int cell = (int)g2_rnd(0x3E0, 30) + 0x20, tries;
        hpot_due = 0;
        for (tries = 0; tries < 1024; tries++, cell = (cell + 0x51) & 0x3FF)
            if (cell >= 32 && !rd8(0xFFE246 + (uint32_t)cell) && !rd32(0xFFC246 + 4u * (uint32_t)cell) && !g2_cell[cell] && !player_on(cell)) break;
        if (tries < 1024) {
            set_cell(c, cell, 0x26 + (int)g2_rnd(6, 31));
            hpot_count = 3;
            snprintf(banner, sizeof banner, "FIND THE HIDDEN POTION"); banner_until = cur_frame + 240;
            if (!g2_rnd(4, 32)) g2_say(115);
            if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld hidden potion at (%d,%d)\n", cur_frame, cell & 31, cell >> 5);
        }
    }
    if (rnd_msg && level_set_g2 && g2_active) { snprintf(banner, sizeof banner, "%s", rnd_msg); banner_until = cur_frame + 240; rnd_msg = NULL; }
    if (level_set_g2 && g2_active && !super_found) find_super_sorcerers();
    if (level_set_g2 && g2_active && !dragon.placed) dragon_place(c);
    if (level_set_g2 && g2_active) dragon_tick();
    if (getenv("G4DRAGONHIT") && level_set_g2 && g2_active && dragon.cell >= 0 && dragon_state == 2 && cur_frame % 30 == 0)
        dragon_hit(c, dragon_block(dragon_head()), cur_frame);   /* test aid: a head hit every 30 frames once awake */
    if (level_set_g2 && g2_active && !exits_done) exits_init(c);
    if (level_set_g2 && g2_active) exits_tick(c);
    if (level_set_g2 && g2_active && in_room) room_tick(c);
    if (level_set_g2 && g2_active && !level_set_g3) idle_tick(c);
    if (level_set_g3 && g2_active) g3_door_tick(c);
    orb_tick(c);
    if (level_set_g2 && g2_active && !level_set_g3) g4_thief_tick(c);
    if (level_set_g2 && cycle_frame != cur_frame && g2_level_features()) { cycle_frame = cur_frame; cycle_walls(c); random_walls(c); }
    if (drop_item && level_set_g2 && g2_active) {      /* the thief's loot, dropped where it died */
        int cell = drop_item >> 8;
        if (rd8(0xFFE246 + (uint32_t)cell) == 0x00) set_cell(c, cell, drop_item & 0xFF);
        drop_item = 0;
    }
    orig_play_tick(c);
}

static void (*orig_player_tiles)(M68K *);
static void player_tiles(M68K *c)                        /* 0x67BE, per hero: wall pushing */
{
    if (level_set_g2 && g2_active && c->a[0] >= 0xFF0040 && c->a[0] < 0xFF0040 + 4 * 0x2C4) {
        int p = (int)((c->a[0] - 0xFF0040) / 0x2C4);
        if (!stun_timer[p]) push_wall(c, p);
    }
    orig_player_tiles(c);
}

/* The cells mods_overlay_px's features below the wall art can touch this frame (it is asked about every pixel of
   the maze -- zoomed out, 400 million times a second; user 2026-12-01 "GII 6 slow and scratchy"): Gauntlet II cells
   (locked chests also spill onto their neighbours), the exits, the dragon and its fireball, the thief, IT, acid. */
static void busy_box(pxctx_t *C, int x, int y, int w, int h)   /* pixels x..x+w-1, y..y+h-1 of the 512 maze */
{
    int cx, cy;
    for (cy = (y >> 4) - 1; cy <= ((y + h - 1) >> 4) + 1; cy++)
        for (cx = (x >> 4) - 1; cx <= ((x + w - 1) >> 4) + 1; cx++) C->busy[(cy & 31) * 32 + (cx & 31)] = 1;
}
static int busy_off = -1;                                 /* test aid G4BUSYOFF=1: no early-out (compare pictures) */
static void overlay_busy(pxctx_t *C, long frame)
{
    if (busy_off < 0) busy_off = getenv("G4BUSYOFF") != NULL;
    int i, dx, dy;
    C->m_frame = frame + 1;
    memset(C->busy, 0, sizeof C->busy);
    for (i = 0; i < 1024; i++) if (g2_cell[i]) {
        if (g2_cell[i] == 22) { for (dy = -1; dy <= 1; dy++) for (dx = -1; dx <= 1; dx++) C->busy[(((i >> 5) + dy) & 31) * 32 + (((i & 31) + dx) & 31)] = 1; }
        else C->busy[i] = 1;
    }
    for (i = 0; i < n_exits; i++) C->busy[exit_pos[i] & 1023] = 1;
    if (dragon.cell >= 0) busy_box(C, (dragon.cell & 31) * 16, ((dragon.cell >> 5) - 1) * 16, 32, 32);
    if (dragon.fb) busy_box(C, (rd16(dragon.fb + 4) >> 6) - 16, (rd16(dragon.fb + 6) >> 6) - 16, 32, 32);
    if (thief.state == 1 || thief.state == 2) busy_box(C, thief.x, thief.y, 16, 16);
    for (i = 0; i < n_it; i++) busy_box(C, it_obj[i].x - 4, it_obj[i].y - 4, 24, 24);
    for (i = 0; i < n_acid; i++) busy_box(C, acid[i].x - 4, acid[i].y - 4, 24, 24);
}
/* drawn over the maze (plane B world pixel wx, wy in the 512x512 plane); 0 = nothing */
/* Gauntlet II wall styles 0-5: the colour number at (x, y) of a wall cell with neighbour pattern mask (sheet = picture
   180 + style, its table = 186 + style: entry quarter * 256 + mask = the tile's place in the sheet, 16 tiles a row) */
static int wall05_px_at(int pk, int style, int mask, int x, int y, int *sx, int *sy)
{
    static int tk[6] = {-2, -2, -2, -2, -2, -2}, tk_n = -1;
    int q = (y >> 3) * 2 + (x >> 3), e, idx;
    if (tk_n != n_g2pic) { int k; for (k = 0; k < 6; k++) tk[k] = g2pic_find(186 + k); tk_n = n_g2pic; }
    if (tk[style] < 0) return 0;
    e = (q * 256 + (mask & 255)) * 4; idx = g2pic[tk[style]].px[e] | g2pic[tk[style]].px[e + 1] << 8;
    if ((idx >> 4) * 8 >= g2pic[pk].h) return 0;
    *sx = (idx & 15) * 8 + (x & 7); *sy = (idx >> 4) * 8 + (y & 7);
    return g2pic[pk].px[(*sy * 128 + *sx) * 4];
}
/* GRAPHICS PACKS AND THE GAUNTLET II WALLS (styles 0-5; user 2026-12-04 "start on the Gauntlet II walls"): each wall
   pixel names its place in the style's tile sheet, picture 180 + style (128 wide, 16 tiles a row), so a pack's
   g2pic_180.png .. g2pic_185.png (the whole sheet x scale) replaces them. In a palette pack (pack.txt "colours =
   palette") those hold colour numbers (R = number x 17, G = shade) and are coloured with the maze's wall colours
   (mods_wall_colours); in other packs they are drawn as they are. A pack without them gets the sheet enlarged here
   (mods_wall_sheet_up: xBR on the colour numbers since 2026-12-15, user "start on the true HD walls" -- XBLA has none,
   see CLAUDE.md (55); it was Scale2x, as the upscaled pack does for Gauntlet 4's tiles). */
static int wall_colset = -1, wall_pal_pk = -1;
int mods_wall_colours(uint32_t pal[16])
{
    int k;
    if (wall_colset < 0 || wall_pal_pk < 0 || wall_pal_pk >= n_g2pic) return 0;
    for (k = 0; k < 16; k++) {
        const uint8_t *q = g2pic[wall_pal_pk].px + (wall_colset * 16 + k) * 4;
        pal[k] = (uint32_t)q[0] << 16 | (uint32_t)q[1] << 8 | q[2];
    }
    return 1;
}
static void wall_scale2x(const uint8_t *in, int w, int h, uint8_t *out)   /* Scale2x (EPX), edges repeat */
{
    int x, y;
    for (y = 0; y < h; y++) for (x = 0; x < w; x++) {
        uint8_t P = in[y * w + x], A = in[(y > 0 ? y - 1 : y) * w + x], B = in[y * w + (x < w - 1 ? x + 1 : x)],
                C = in[y * w + (x > 0 ? x - 1 : x)], D = in[(y < h - 1 ? y + 1 : y) * w + x];
        uint8_t *o = out + (2 * y) * (2 * w) + 2 * x;
        o[0] = (C == A && C != D && A != B) ? A : P;
        o[1] = (A == B && A != C && B != D) ? B : P;
        o[2 * w] = (D == C && D != B && C != A) ? C : P;
        o[2 * w + 1] = (B == D && B != A && D != C) ? D : P;
    }
}
static inline uint8_t xbr_at(const uint8_t *in, int w, int h, int x, int y, int r, int dx, int dy)
{
    int ex, ey;
    switch (r) { case 0: ex = dx; ey = dy; break; case 1: ex = -dy; ey = dx; break; case 2: ex = -dx; ey = -dy; break; default: ex = dy; ey = -dx; break; }
    x += ex; y += ey; x = x < 0 ? 0 : x >= w ? w - 1 : x; y = y < 0 ? 0 : y >= h ? h - 1 : y;
    return in[y * w + x];
}
/* xBR (Hyllian's level-2 rules, no colour mixing): each pixel's four corners look at a 5x5 window and decide whether an
   edge cuts the corner -- at 45 degrees, shallow or steep -- and the cut part takes the neighbour's colour. Unlike
   Scale2x it follows long slopes, so diagonals come out as straight lines, not 2x2 steps. Colour numbers have no
   colour of their own, so the distance between two numbers (wall_xbr_dist) is the average YUV distance over every
   wall colour set (picture 157); equal numbers = 0. Any output size (2x..8x) at once, by the corners' line shapes. */
static uint16_t wall_xbr_d[16][16]; static int wall_xbr_have;
static void wall_xbr_dist(void)
{
    int pk = g2pic_find(157), a, b, r, rows;
    if (wall_xbr_have) return;
    wall_xbr_have = 1;
    rows = pk >= 0 ? g2pic[pk].h : 0;
    for (a = 0; a < 16; a++) for (b = 0; b < 16; b++) {
        double t = 0;
        if (a == b) { wall_xbr_d[a][b] = 0; continue; }
        if (!rows) { wall_xbr_d[a][b] = 1000; continue; }
        for (r = 0; r < rows; r++) {
            const uint8_t *p = g2pic[pk].px + (r * 16 + a) * 4, *q = g2pic[pk].px + (r * 16 + b) * 4;
            double dr = p[0] - q[0], dg = p[1] - q[1], db = p[2] - q[2];
            double y = .299 * dr + .587 * dg + .114 * db, u = -.169 * dr - .331 * dg + .5 * db, v = .5 * dr - .419 * dg - .081 * db;
            t += 48 * fabs(y) + 7 * fabs(u) + 6 * fabs(v);
        }
        t /= rows; wall_xbr_d[a][b] = (uint16_t)(t < 1 ? 1 : t > 60000 ? 60000 : t);   /* (different numbers never 0) */
    }
}
static void wall_xbr(const uint8_t *in, int w, int h, int n, uint8_t *out)   /* w x h -> wn x hn, edges repeat */
{
    int x, y, r, i, j;
    #define XD(a, b) ((int)wall_xbr_d[(a) & 15][(b) & 15])
    for (y = 0; y < h; y++) for (x = 0; x < w; x++) {
        int kind[4];                                     /* per corner: 0 none, bit0 45 deg, bit1 shallow, bit2 steep */
        uint8_t col[4], E = in[y * w + x];
        for (r = 0; r < 4; r++) {
            /* the window turned so that this corner is the bottom-right one: offset (dx,dy) -> R_r(dx,dy) */
            #define P(dx, dy) xbr_at(in, w, h, x, y, r, dx, dy)
            uint8_t A = P(-1,-1), B = P(0,-1), C = P(1,-1), D = P(-1,0), F = P(1,0), G = P(-1,1), H = P(0,1), I = P(1,1);
            uint8_t C4 = P(2,-1), F4 = P(2,0), I4 = P(2,1), G5 = P(-1,2), H5 = P(0,2), I5 = P(1,2);
            (void)A; (void)C4; (void)G5;
            #undef P
            kind[r] = 0;
            if (E == F || E == H) continue;
            int e = XD(E,C) + XD(E,G) + XD(I,H5) + XD(I,F4) + 4 * XD(H,F);
            int ii = XD(H,D) + XD(H,I5) + XD(F,I4) + XD(F,B) + 4 * XD(E,I);
            if (!(e < ii && ((F != B && H != D) || (E == I && F != I4 && H != I5) || E == G || E == C))) continue;
            col[r] = XD(E,F) <= XD(E,H) ? F : H;
            kind[r] = 1;
            if (2 * XD(F,G) <= XD(H,C) && E != G && D != G) kind[r] |= 2;
            if (XD(F,G) >= 2 * XD(H,C) && E != C && B != C) kind[r] |= 4;
        }
        for (j = 0; j < n; j++) for (i = 0; i < n; i++) {
            double cu = (i + .5) / n - .5, cv = (j + .5) / n - .5; uint8_t v = E;
            for (r = 0; r < 4; r++) {
                double a, b;
                if (!kind[r]) continue;
                switch (r) { case 0: a = cu; b = cv; break;     /* inverse of R_r */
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
const uint8_t *mods_wall_sheet_up(int id, int scale)   /* the sheet of picture id (180-185) x scale, palette format */
{
    /* (asked from every draw thread at once: built under a lock, once per style and scale, and never freed --
       a thread may still be reading it) */
    static std::atomic<uint8_t *> cache[6][9]; static std::mutex mx;
    int k = id - 180, pk, w = 128, h, sc, x, y; uint8_t *a, *b, *out;
    if (k < 0 || k > 5 || scale < 2 || scale > 8) return NULL;
    if ((out = cache[k][scale].load(std::memory_order_acquire))) return out;
    std::lock_guard<std::mutex> lock(mx);
    if ((out = cache[k][scale].load(std::memory_order_acquire))) return out;
    if ((pk = g2pic_find(id)) < 0) return NULL;
    h = g2pic[pk].h;
    a = (uint8_t *)calloc((size_t)w * h * 64, 1); b = (uint8_t *)malloc((size_t)w * h * 64);
    sc = scale;
    if (getenv("G4WALLSCALE2X")) for (sc = 1; sc * 2 <= scale; sc *= 2) ;   /* (test aid: the old Scale2x, to compare) */
    wall_xbr_dist();
    {   int tx, ty;                                      /* tile by tile (its edges repeat): the sheet's neighbours are
                                                           unrelated tiles */
        uint8_t t0[64 * 64], t1[64 * 64];
        for (ty = 0; ty < h / 8; ty++) for (tx = 0; tx < 16; tx++) {
            int ts = 8, i, j;
            for (j = 0; j < 8; j++) for (i = 0; i < 8; i++) t0[j * 8 + i] = g2pic[pk].px[((ty * 8 + j) * w + tx * 8 + i) * 4] & 15;
            if (sc == scale && !getenv("G4WALLSCALE2X")) { wall_xbr(t0, 8, 8, sc, t1); memcpy(t0, t1, (size_t)(64 * sc * sc)); ts = 8 * sc; }
            else while (ts < 8 * sc) { wall_scale2x(t0, ts, ts, t1); memcpy(t0, t1, (size_t)(4 * ts * ts)); ts *= 2; }
            for (j = 0; j < ts; j++) for (i = 0; i < ts; i++) a[(ty * ts + j) * (w * sc) + tx * ts + i] = t0[j * ts + i];
        }
    }
    out = (uint8_t *)malloc((size_t)w * h * scale * scale * 4);
    for (y = 0; y < h * scale; y++) for (x = 0; x < w * scale; x++) {   /* (xBR: sc = scale; the Scale2x test aid: the nearest
                                                           of the 2x/4x picture) */
        uint8_t v = a[(y * sc / scale) * (w * sc) + x * sc / scale], *o = out + ((size_t)y * w * scale + x) * 4;
        o[0] = (uint8_t)(v * 17); o[1] = 128; o[2] = 0; o[3] = 255;
    }
    free(a); free(b);
    if (getenv("G4WALLSHEET")) {                         /* test aid: write the enlarged sheet (grey = colour number) */
        char fn[512]; FILE *f; int i;
        snprintf(fn, sizeof fn, "%s/wallsheet_%d_x%d.pgm", getenv("G4WALLSHEET"), id, scale);
        if ((f = fopen(fn, "wb"))) { fprintf(f, "P5 %d %d 255\n", w * scale, h * scale);
            for (i = 0; i < w * h * scale * scale; i++) fputc(out[4 * i], f); fclose(f); }
    }
    cache[k][scale].store(out, std::memory_order_release);
    return out;
}
/* 16-BIT WALLS (user 2026-12-16: "Gauntlet II's wall textures as a 16-bit GFX update"; chose an auto-shaded remaster,
   walls first, a switch in the options): the Gauntlet II wall art keeps its shapes and colour sets, and each wall cell
   gets Mega Drive-style depth from its 8 neighbours -- light on the sides open to the top and left, shadow on the sides
   open to the bottom and right, 3 pixels deep, and the inside corners. Display only (online-safe). The pause menu's
   WALLS line switches it; saved in launcher.cfg (walls=). Graphics packs get the same shading (mods_pic scale). */
int mods_walls16 = 1;
static long wall16_seen = -1000, cur_frame_px;                       /* the last frame a Gauntlet II wall was drawn (pause menu line) */
int mods_g2_walls_here(long frame) { return frame - wall16_seen < 60; }
static int wall16_shade(int m, int x, int y)          /* m: neighbours NW N NE W E SW S SE = bits 0-7; -> brightness x 256 */
{
    static const int hi[4] = {120, 72, 36, 14}, lo[4] = {-110, -72, -40, -16};
    int s = 256;
    if (!mods_walls16) return 256;
    if (!(m & 0x02) && y < 4) s += hi[y];
    if (!(m & 0x08) && x < 4) s += hi[x];
    if (!(m & 0x40) && y > 11) s += lo[15 - y];
    if (!(m & 0x10) && x > 11) s += lo[15 - x];
    if ((m & 0x0A) == 0x0A && !(m & 0x01) && x < 4 && y < 4) s += hi[x > y ? x : y];   /* inside corners */
    if ((m & 0x50) == 0x50 && !(m & 0x80) && x > 11 && y > 11) s += lo[15 - (x < y ? x : y)];
    return s < 40 ? 40 : s > 480 ? 480 : s;
}
uint32_t mods_shade_rgb(uint32_t c, int s)            /* brightness s / 256: darker = scaled, lighter = scaled + a little
                                                           lift (keeps the colour's hue; towards white turned dark walls grey) */
{
    uint32_t o = 0; int ch;
    if (s == 256) return c;
    for (ch = 16; ch >= 0; ch -= 8) {
        int v = (int)((c >> ch) & 255);
        v = s < 256 ? v * s / 256 : v * s / 256 + (s - 256) / 6;
        o |= (uint32_t)(v > 255 ? 255 : v) << ch;
    }
    return o;
}
static uint32_t wall16_out(pxctx_t *C, int cell, int x, int y, const uint8_t *q)
{
    int s = wall16_shade(C->c_lmask[cell], x, y);
    wall16_seen = cur_frame_px;
    C->pic_scale = s;
    return 0x1000000u | mods_shade_rgb((uint32_t)q[0] << 16 | (uint32_t)q[1] << 8 | q[2], s);
}
static void wall_dump(int pk, int id)                    /* --dump-tiles: the sheet in palette format (a pack's start) */
{
    static uint8_t done[6]; int k = id - 180, i, n; uint8_t *o;
    if (k < 0 || k > 5 || done[k]) return;
    done[k] = 1; n = 128 * g2pic[pk].h; o = (uint8_t *)malloc((size_t)n * 4);
    for (i = 0; i < n; i++) { o[4 * i] = (uint8_t)((g2pic[pk].px[4 * i] & 15) * 17); o[4 * i + 1] = 128; o[4 * i + 2] = 0; o[4 * i + 3] = 255; }
    pack_dump_pic(id, 128, g2pic[pk].h, o); free(o);
}
uint32_t mods_overlay_px(int wx, int wy, long frame, int slot)
{
    pxctx_t *C = &pxc[slot & 15];
    cur_frame_px = frame;
    int f, x = wx & 15, y = wy & 15;
    if (!slot) mods_overlay_calls++;                    /* (main thread only: a counter every zoom helper bumps per pixel
                                                           made 16 threads slower than 1 -- 2026-12-08) */
    C->pic_id = -1; C->pic_scale = 256;
    if (orb_shown() && ((wy >> 4) & 31) * 32 + ((wx >> 4) & 31) == ORB_CELL && (frame - play_frame <= 600 || in_pause_loop || ed_on)) {
        int dx = x * 2 - 15, dy = y * 2 - 15, r = dx * dx + dy * dy;   /* the Sacred Orb: the amulets' placeholder jewel,
                                                                       in yellow (user 2026-11-28) */
        pic_at(C, SH_ORB, x, y);
        if (r <= 100) return 0x1000000u | (r <= 30 ? 0xFFFFFF : 0xFFD020);
        if (r <= 144) return 0x1000000u | 0x202020;
        return 0;
    }
    if (!g2_active) return 0;
    if (frame - play_frame > 600 && !in_pause_loop && !ed_on) return 0;  /* only while a maze is played or edited (hint boxes
                                                                  stop the player logic for a while) */
    {   /* Gauntlet II's own wall art for wall styles 6-15, which Gauntlet IV does not have (g2walls.cpp, g2pics.cpp ids
           130-157): over every plain wall cell. GAUNTLET III: the plan's wall type and colour; the Gauntlet II level
           set: the maze's own (row-0 marker 34) */
        int style = -1, colset = 0;
        if (mods_quest_nes() && nq_lab >= 0 && rd16(0xFFE842) == 0) {
            const nq_stage_t *st = &nq_labs[nq_lab].stage[nq_stage];
            if (st->wall >= 0 && st->wall <= 15 && (st->wall >= 6 || g2pic_find(180) >= 0)) { style = st->wall; colset = st->wall_col & 15; }
        } else if (level_set_g2 && !level_set_g3 && g2_wall_style && ((g2_wall_style & 15) >= 6 || g2pic_find(180) >= 0)) {
            style = g2_wall_style & 15; colset = (g2_wall_style >> 4) & 15; }
        if (style >= 0) {
            int cx = (wx >> 4) & 31, cy = (wy >> 4) & 31, cell = cy * 32 + cx;
              /* per cell, once a frame: its picture or -1 (this
                                                           ran for every pixel of every cell: slow zoomed out) */
            if (C->c_frame[cell] == frame + 1 && C->c_pk[cell] >= -1) {
                int pk = C->c_pk[cell];
                if (pk >= 0 && C->pal_pk >= 0) {
                    int wsx = 0, wsy = 0;
                    int v = style < 6 ? wall05_px_at(pk, style, C->c_mask[cell], x, y, &wsx, &wsy) : g2pic[pk].px[(y * 16 + x) * 4];
                    const uint8_t *q = g2pic[C->pal_pk].px + (colset * 16 + v) * 4;
                    wall_colset = colset; wall_pal_pk = C->pal_pk;
                    if (style >= 6) pic_pk(C, pk, x, y); else pic_at(C, 180 + style, wsx, wsy);
                    return wall16_out(C, cell, x, y, q);
                }
                goto no_wall;
            }
            C->c_frame[cell] = frame + 1; C->c_pk[cell] = -1;
            int wk = rd8(0xFFE246 + (uint32_t)cell);
            if (wk >= 0x09 && wk <= 0x0C && !wall_hidden(cell)) {   /* plain and trap walls (Gauntlet II draws trap
                                                                       walls like the others; user 2026-11-27) */
                int blk, pk, n = 0;
                if (C->pal_pk <= 0) C->pal_pk = g2pic_find(157);   /* (a table look-up: cheap) */
                {   int k = 0, dx, dy, c;                   /* the 8 neighbours (also the 16-bit shading's) */
                    for (dy = -1; dy <= 1; dy++) for (dx = -1; dx <= 1; dx++) {
                        int nc;
                        if (!dx && !dy) continue;
                        nc = (((cy + dy) & 31) * 32) + ((cx + dx) & 31); c = rd8(0xFFE246 + (uint32_t)nc);
                        if (c >= 0x09 && c < 0x13 && !wall_hidden(nc)) n |= 1 << k;
                        k++;
                    }
                    C->c_lmask[cell] = (short)n;
                }
                if (style < 6) {                           /* by the 8 neighbours (g2walls.cpp g2_wall_tables): the
                                                           style's tile sheet 180+ and table 186+ */
                    pk = g2pic_find(180 + style);
                    C->c_pk[cell] = (short)pk; C->c_mask[cell] = (short)n;
                    if (pk >= 0 && C->pal_pk >= 0) {
                        int wsx = 0, wsy = 0, v = wall05_px_at(pk, style, n, x, y, &wsx, &wsy);
                        const uint8_t *q = g2pic[C->pal_pk].px + (colset * 16 + v) * 4;
                        wall_colset = colset; wall_pal_pk = C->pal_pk;
                        pic_at(C, 180 + style, wsx, wsy);
                        if (pack_dumping) wall_dump(pk, 180 + style);
                        return wall16_out(C, cell, x, y, q);
                    }
                    goto no_wall;
                } else if (style == 6 || style == 11) {    /* by the 4 straight neighbours (Gauntlet II's majority pick) */
                    static const int shape[16] = {9, 10, 0, 13, 5, 3, 11, 7, 4, 14, 1, 2, 12, 8, 6, 15};
                    int c; n = 0;
#define WALLAT(xx, yy) (c = rd8(0xFFE246 + (uint32_t)((((yy) & 31) * 32) + ((xx) & 31))), c >= 0x09 && c < 0x13)
                    if (WALLAT(cx, cy - 1)) n |= 1;
                    if (WALLAT(cx + 1, cy)) n |= 2;
                    if (WALLAT(cx, cy + 1)) n |= 4;
                    if (WALLAT(cx - 1, cy)) n |= 8;
#undef WALLAT
                    blk = shape[n];
                } else {                                  /* a textured block picked at random (stable per cell) */
                    unsigned h = (unsigned)cell * 2654435761u; h ^= h >> 15;
                    blk = (style == 7 || style == 12) ? 22 + (int)(h % 5) : 16 + (int)(h % 6);
                }
                pk = g2pic_find(130 + blk);
                C->c_pk[cell] = (short)pk;
                if (pk >= 0 && C->pal_pk >= 0) {
                    int v = g2pic[pk].px[(y * 16 + x) * 4];
                    const uint8_t *q = g2pic[C->pal_pk].px + (colset * 16 + v) * 4;
                    pic_pk(C, pk, x, y);
                    return wall16_out(C, cell, x, y, q);
                }
            }
        }
    }
no_wall:
    if (C->m_frame != frame + 1) overlay_busy(C, frame);    /* the cells anything below may draw on, once a frame */
    if (!C->busy[((wy >> 4) & 31) * 32 + ((wx >> 4) & 31)] && !busy_off) return 0;
    f = g2_cell[((wy >> 4) & 31) * 32 + ((wx >> 4) & 31)];
    if (f && !slot) mods_overlay_hits++;
    if (f == 1) {                                         /* stun tile: a lattice of sparks */
        pic_at(C, SH_STUN, x, y);
        if (x > 1 && x < 14 && y > 1 && y < 14 && ((x + y) & 3) == 0) return 0x1000000u | 0xF0D040u;
        return 0;
    }
    if (exit_real >= 0 && g2_mark[4] == 27 && exit_timer <= 32 && ((frame >> 2) & 1) &&   /* the exit blinks */
        ((wy >> 4) & 31) * 32 + ((wx >> 4) & 31) == exit_pos[exit_real])                  /* before it jumps */
        return 0x1000000u | 0x101010;
    if (dragon.fb) {                                      /* its fireball: a 2x2-square blaze (user, footage) */
        int fx = rd16(dragon.fb + 4) >> 6, fy = rd16(dragon.fb + 6) >> 6;
        int ex = ((wx - fx + 256) & 511) - 256, ey = ((wy - fy + 256) & 511) - 256, r = ex * ex + ey * ey;
        if (ex >= -16 && ex < 16 && ey >= -16 && ey < 16) pic_at(C, SH_FIREBALL, ex + 16, ey + 16);
        if (r <= 15 * 15) {
            int fl = (int)((frame >> 1) + (unsigned)(ex * 7 + ey * 13)) & 3;
            return 0x1000000u | (r <= 36 ? 0xFFF0A0 : r <= 100 ? (fl ? 0xFFD040 : 0xFFF0A0) : (fl & 1 ? 0xFF6010 : 0xE02000));
        }
    }
    if (dragon.cell >= 0 && f == 25) {                   /* the dragon: 32x32 over its block */
        int ox = (dragon.cell & 31) * 16, oy = (((dragon.cell >> 5) - 1) & 31) * 16;
        int ax = (wx - ox) & 0x1FF, ay = (wy - oy) & 0x1FF, ex, ey, flick = (int)(frame >> 2) & 1;
        if (ax < 32 && ay < 32 && g2pic_find(1) >= 0) {     /* Gauntlet II's own dragon pictures */
            int pk = g2pic_find(dragon_pic) >= 0 ? g2pic_find(dragon_pic) : g2pic_find(1);
            const uint8_t *q = g2pic[pk].px + (ay * 32 + ax) * 4;
            pic_pk(C, pk, ax, ay);
            if (dragon.breath) {                          /* fire at the mouth, on the side it faces */
                int along = dragon_face >= 2 ? ax : ay, out = dragon_face == 0 ? ax : dragon_face == 1 ? 31 - ax : dragon_face == 2 ? 31 - ay : ay;
                if (out < 3 && along >= 4 + 7 * dragon_aim && along <= 8 + 7 * dragon_aim) {
                    C->pic_id = -1;                     /* the fire stays on top of a pack's dragon */
                    return 0x1000000u | ((ax + ay + flick) & 1 ? 0xFFD040 : 0xFF6010);
                }
            }
            if (q[3]) {                                  /* darker as it is hurt (user, from the arcade
                                                           footage): bright, dark, very dark red */
                int sc = dragon.hp > DRAGON_HITS * 2 / 3 ? 256 : dragon.hp > DRAGON_HITS / 3 ? 165 : 100;
                C->pic_scale = sc;
                return 0x1000000u | (uint32_t)((q[0] * sc >> 8) << 16 | (q[1] * sc >> 8) << 8 | (q[2] * sc >> 8));
            }
            return 0;                                     /* the floor under it (wall_hidden: dragon_walls) */
        }
        if (ax < 32 && ay < 32) {
            /* head (left, upper), with an eye; body (right, lower); wings; fire when breathing */
            ex = ax - 9; ey = ay - 9;
            if (ex * ex + ey * ey <= 49) {
                if ((ax == 7 || ax == 8) && ay == 7) return 0x1000000u | (flick ? 0xFFFF40 : 0xFF2020);
                return 0x1000000u | (ex * ex + ey * ey <= 20 ? 0x50C040 : 0x2E7A24);
            }
            if (dragon.breath && ax < 5 && ay >= 9 && ay <= 13) return 0x1000000u | ((ax + ay + flick) & 1 ? 0xFFD040 : 0xFF6010);
            ex = ax - 19; ey = (ay - 21) * 4 / 3;
            if (ex * ex + ey * ey <= 121) return 0x1000000u | (ey > 6 ? 0x6ACB50 : (ex * ex + ey * ey <= 40 ? 0x3E9A30 : 0x2E7A24));
            if (ay >= 3 && ay <= 14 && ax >= 16 && ax <= 30 && (ax - 16) >= (14 - ay) * 1)
                return 0x1000000u | ((ax + ay) % 4 ? 0x1E5A18 : 0x2E7A24);           /* wing */
            if (ay >= 26 && (ax == 12 || ax == 13 || ax == 24 || ax == 25)) return 0x1000000u | 0x2E7A24;   /* legs */
            return 0x1000000u | 0x24180E;                                           /* shadowed floor */
        }
    }
    if (thief.state == 1 || thief.state == 2) {          /* the thief: a hooded figure with a sack */
        int ax = ((wx - thief.x) & 0x1FF), ay = ((wy - thief.y) & 0x1FF);
        if (ax < 16 && ay < 16) {
            static const char *fig[16] = {
                "......####......", ".....######.....", "....###..###....", "....##w##w##....",
                ".....######.....", "....########....", "...##########...", "..####.##.####..",
                "..###..##..###..", "......####...ss.", ".....######.ssss", ".....##..##.ssss",
                ".....##..##..ss.", "....###..###....", "....##....##....", "................"};
            char ch = fig[ay][ax];
            if (ch == '#') return 0x1000000u | (thief.mugger ? 0x902020 : 0x403020);
            if (ch == 'w') return 0x1000000u | 0xFFFFFF;
            if (ch == 's') return 0x1000000u | (thief.state == 2 ? 0xE0C040 : 0x806040);
        }
    }
    {                                                     /* IT: a purple orb marked "IT" */
        static const char *glyph[5] = {"###.###", ".#...#.", ".#...#.", ".#...#.", "###..#."};
        int i;
        for (i = 0; i < n_it; i++) {
            int ax = ((wx - it_obj[i].x) & 0x1FF), ay = ((wy - it_obj[i].y) & 0x1FF), ex, ey, r;
            int pk = g2pic_find(170 + (int)(((frame * 7 >> 5) + (unsigned)i * 3) % 8));   /* a picture every 32/7 = 4.6 frames
                                                           (was 8: user 2026-12-02 "75% faster") */   /* Gauntlet II's own IT (8 frames;
                                                           user 2026-12-01: "the original sprite for IT") */
            if (pk >= 0) {                                /* 24x24, centred on its 16x16 square */
                int px2 = (ax + 4) & 0x1FF, py2 = (ay + 4) & 0x1FF; const uint8_t *q;
                if (px2 >= 24 || py2 >= 24) continue;
                q = g2pic[pk].px + (py2 * 24 + px2) * 4;
                pic_pk(C, pk, px2, py2);
                if (q[3]) return 0x1000000u | (uint32_t)(q[0] << 16 | q[1] << 8 | q[2]);
                continue;
            }
            if (ax >= 16 || ay >= 16) continue;
            pic_at(C, SH_IT, ax, ay);
            ex = ax * 2 - 15; ey = ay * 2 - 15; r = ex * ex + ey * ey;
            if (r > 225) continue;
            if (ax >= 4 && ax < 11 && ay >= 5 && ay < 10 && glyph[ay - 5][ax - 4] == '#') return 0x1000000u | 0xFFFFFF;
            return 0x1000000u | (r < 100 ? 0xB040E0 : 0x601880);
        }
    }
    {                                                     /* acid puddles: green bubbling blobs */
        int i;
        for (i = 0; i < n_acid; i++) {
            int ax = ((wx - acid[i].x) & 0x1FF), ay = ((wy - acid[i].y) & 0x1FF), ex, ey, r, pk;
            if (acid[i].stun > 0 && ((frame >> 3) & 1)) continue;   /* stunned by magic: it blinks */
            pk = g2pic_find(50 + (int)(((frame >> 3) + (unsigned)i * 3) % 10));   /* Gauntlet II's own frames */
            if (pk >= 0) {                                /* 24x24, centred on its 16x16 square */
                int px2 = (ax + 4) & 0x1FF, py2 = (ay + 4) & 0x1FF; const uint8_t *q;
                if (px2 >= 24 || py2 >= 24) continue;
                q = g2pic[pk].px + (py2 * 24 + px2) * 4;
                pic_pk(C, pk, px2, py2);
                if (q[3]) return 0x1000000u | (uint32_t)(q[0] << 16 | q[1] << 8 | q[2]);
                continue;
            }
            if (ax >= 16 || ay >= 16) continue;
            ex = ax * 2 - 15; ey = (ay * 2 - 15) * 3 / 2; r = ex * ex + ey * ey;
            if (r > 196) continue;
            if (((ax * 5 + ay * 3 + (int)(frame >> 3)) % 11) == 0) return 0x1000000u | 0xC8FF90;   /* bubbles */
            return 0x1000000u | (r < 80 ? 0x40D020 : 0x208010);
        }
    }
    if (g2pic_find(60) >= 0) {                            /* locked chests: Gauntlet II's picture, 24x24 over
                                                             its door cell (spilling onto the neighbours) */
        int dx, dy, pk = g2pic_find(60);
        for (dy = -1; dy <= 1; dy++) for (dx = -1; dx <= 1; dx++) {
            int ccx = ((wx >> 4) + dx) & 31, ccy = ((wy >> 4) + dy) & 31, cc = ccy * 32 + ccx, lx, ly;
            const uint8_t *q;
            if (g2_cell[cc] != 22 || rd8(0xFFE246 + (uint32_t)cc) != 0x07) continue;
            lx = ((wx - ccx * 16 + 4) & 0x1FF); ly = ((wy - ccy * 16 + 4) & 0x1FF);
            if (lx >= 24 || ly >= 24) continue;
            q = g2pic[pk].px + (ly * 24 + lx) * 4;
            pic_pk(C, pk, lx, ly);
            if (q[3]) return 0x1000000u | (uint32_t)(q[0] << 16 | q[1] << 8 | q[2]);
        }
        if (f == 22) return 0x1000000u | 0x24180E;        /* the door under it: shadowed floor */
    } else if (f == 22 && rd8(0xFFE246 + (uint32_t)(((wy >> 4) & 31) * 32 + ((wx >> 4) & 31))) == 0x07) {   /* locked chest */
        if (x == 0 || x == 15 || y == 0 || y == 15) return 0x1000000u | 0x201008;
        if (y <= 5) return 0x1000000u | (y == 5 ? 0xD0A030 : 0x9A5A20);     /* lid */
        if (x >= 6 && x <= 9 && y >= 6 && y <= 10) return 0x1000000u | ((x == 7 || x == 8) && y == 8 ? 0x202020 : 0xF0D040);
        return 0x1000000u | ((y & 3) == 0 ? 0x6A3A14 : 0x8A4C1C);              /* planks */
    }
    if (f == 18 && getenv("G4EXIT6RAW")) return 0;       /* test aid: the bare tile */
    if (f == 18) pic_at(C, SH_EXIT6, x, y);                  /* (a pack may draw the whole exit-to-6 square) */
    if (f == 18) {                                        /* exit to 6: Gauntlet 4's "EXIT TO 8" tile (code 06,
                                                             black and white; its 8 at x 11-14, y 8-14) made a 6 */
        if (x == 14 && (y == 9 || y == 10)) return 0x1000000u | 0x000000;   /* no upper right stroke */
        if (x == 11 && y == 11) return 0x1000000u | 0xFCFCFC;                /* the 6's middle bar */
        return 0;
    }
    if (f >= 5 && f <= 9 && g2pic_find(120 + f - 5) >= 0) {   /* amulet: Gauntlet II's own picture (codes 37-3B,
                                                             table 0x5868C; 16x16) */
        int pk = g2pic_find(120 + f - 5); const uint8_t *q = g2pic[pk].px + (y * 16 + x) * 4;
        pic_pk(C, pk, x, y);
        if (q[3]) return 0x1000000u | (uint32_t)(q[0] << 16 | q[1] << 8 | q[2]);
        return 0;
    }
    if (f >= 5 && f <= 9) {                                /* amulet without g2_sprites.bin: a jewel in its colour */
        static const uint32_t col[5] = {0x40D040, 0x40A0FF, 0xC060FF, 0xFF5030, 0xFFD020};
        int dx = x * 2 - 15, dy = y * 2 - 15, r = dx * dx + dy * dy;
        pic_at(C, SH_AMULET + f - 5, x, y);
        if (r <= 100) return 0x1000000u | (r <= 30 ? 0xFFFFFF : col[f - 5]);
        if (r <= 144) return 0x1000000u | 0x202020;
        return 0;
    }
    if (f == 26 && g2pic_find(61) >= 0) {                 /* poison: Gauntlet II's skull flask (centre of 24x24) */
        const uint8_t *q = g2pic[g2pic_find(61)].px + ((y + 4) * 24 + x + 4) * 4;
        pic_pk(C, g2pic_find(61), x + 4, y + 4);
        if (q[3]) return 0x1000000u | (uint32_t)(q[0] << 16 | q[1] << 8 | q[2]);
        return 0x1000000u | 0x24180E;
    }
    if (f == 2 && g2pic_find(70) >= 0) {                  /* force-field post: Gauntlet II's own, glowing on
                                                             the sides its beams leave from (0x5BA70[mask]) */
        int cx = (wx >> 4) & 31, cy = (wy >> 4) & 31, mask = 0, pk; const uint8_t *q;
        if (g2_cell[((cy - 1) & 31) * 32 + cx] == 4) mask |= 1;   /* up */
        if (g2_cell[cy * 32 + ((cx + 1) & 31)] == 3) mask |= 2;   /* right */
        if (g2_cell[((cy + 1) & 31) * 32 + cx] == 4) mask |= 4;   /* down */
        if (g2_cell[cy * 32 + ((cx - 1) & 31)] == 3) mask |= 8;   /* left */
        pk = g2pic_find(70 + mask);
        if (pk >= 0) { q = g2pic[pk].px + (y * 16 + x) * 4; pic_pk(C, pk, x, y); return 0x1000000u | (uint32_t)(q[0] << 16 | q[1] << 8 | q[2]); }
    }
    if (f == 3 || f == 4) {                               /* beam square: speckles (see beams_on) */
        uint32_t h = (uint32_t)(wx * 73856093u) ^ (uint32_t)(wy * 19349663u) ^ (uint32_t)((frame >> 1) * 83492791u);
        h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
        pic_at(C, SH_BEAM + (beams_on(frame) ? (beams_red(frame) ? 2 : 0) : 4) + (f == 4), x, y);
        if (beams_on(frame)) {
            if ((h & 7) < 4) return 0x1000000u | (beams_red(frame) ? ((h & 8) ? 0xFF3020u : 0xC01010u) : ((h & 8) ? 0x40FF40u : 0x10B010u));
            return 0x1000000u | 0x0A0A0A;
        }
        return 0x1000000u | ((h & 31) == 0 ? 0x505050u : 0x0A0A0Au);
    }
    return 0;
}

/* Gauntlet II's own floors (user 2026-11-27, after the walls): every floor cell drawn as Gauntlet II draws it --
   g2walls.cpp found the rule by running its maze set-up over all 117 mazes (exact on 68,548 floor cells). Floor
   style f: tiles 0x30 f + 0x11.. (g2_sprites.bin ids 160-168, 48 tiles = 4 blocks of 4 + shadows); a cell takes
   block j (random; here a hash of the cell); walls cast shadows down-left -- from the W, SW and S neighbours (every
   wall kind but the moveable wall), relative to 0x11: top-left  W ? (SW ? 0x1C + j : 0x10 + 2j) : block;
   top-right always the block; bottom-left  SW ? 0x18 + j : W ? (S ? 0x28 + j : 0x11 + 2j) : S ? 0x20 + 2j : block;
   bottom-right  S ? (SW ? 0x2C + j : 0x21 + 2j) : block. Colours: id 169, row = Gauntlet II floor colour set.
   Drawn only where the plane-B tile is one of Gauntlet IV's floor tiles in this room (collected from empty floor
   cells each play frame, floor_collect), so exits, traps, doors and the like keep their own pictures.
   GAUNTLET III: the plan's floor type / colour (boss floors too; the hub: type 2 colour 7); Gauntlet II level set: the maze's own
   (row-0 marker 35). Display only (lockstep-safe). */
int mods_floor_on; uint8_t mods_floor_tiles[256];
static int floor_style = -1, floor_col;
static int floor_caster(int c)
{
    if (c < 0x09 || c >= 0x13) return 0;
    if (inv_rule & 1) return 0;                          /* all walls hidden: no shadows to give them away */
    if ((inv_rule & 2) && c >= 0x0A && c <= 0x0C) return 0;
    return 1;
}
static void floor_collect(void)                          /* this room's floor style, and Gauntlet IV's floor tiles */
{
    int cell, k;
    floor_style = -1;
    if (mods_quest_nes() && rd16(0xFFE842) == 1) { floor_style = 2; floor_col = 7; }   /* the hub (its re-skin: floor type 2,
                                                                                colour 7 in Gauntlet II numbers; user 2026-11-27) */
    else if (mods_quest_nes() && nq_lab >= 0 && rd16(0xFFE842) == 0) {   /* a Labyrinth room or boss floor: the plan's */
        const nq_stage_t *st = &nq_labs[nq_lab].stage[nq_stage];
        if (st->floor <= 8) { floor_style = st->floor; floor_col = st->floor_col & 15; }
    } else if (level_set_g2 && !level_set_g3 && g2_floor_style && (g2_floor_style & 15) <= 8) {
        floor_style = g2_floor_style & 15; floor_col = (g2_floor_style >> 4) & 15;
    }
    if (floor_style < 0 || g2pic_find(160 + floor_style) < 0 || g2pic_find(169) < 0) { mods_floor_on = 0; return; }
    memset(mods_floor_tiles, 0, sizeof mods_floor_tiles);
    for (cell = 32; cell < 1024; cell++) {
        if (rd8(0xFFE246 + (uint32_t)cell) != 0x00) continue;
        for (k = 0; k < 4; k++) {
            unsigned tn = host_plane_b_entry(2 * (cell & 31) + (k & 1), 2 * (cell >> 5) + (k >> 1)) & 0x7FF;
            mods_floor_tiles[tn >> 3] |= (uint8_t)(1u << (tn & 7));
        }
    }
    for (k = 0; k < 3; k++) floor_cram[k] = host_cram(0x35 + k);
    mods_floor_on = 1;
    if (getenv("G4FLOORLOG") && cur_frame >= atol(getenv("G4FLOORLOG")) && cur_frame <= atol(getenv("G4FLOORLOG")) + 6) {   /* test aid */
        int n0 = 0, nother = 0, t0 = -1;
        for (cell = 32; cell < 1024; cell++) if (rd8(0xFFE246 + (uint32_t)cell) == 0x00 && g2_cell[cell] >= 10 && g2_cell[cell] <= 12) {
            unsigned tn = host_plane_b_entry(2 * (cell & 31), 2 * (cell >> 5)) & 0x7FF;
            if (tn == 0) n0++; else { nother++; if (t0 < 0) t0 = (int)tn; }
        }
        fprintf(stderr, "f%ld cycling floor cells: tile0 %d other %d (e.g. %03X)\n", cur_frame, n0, nother, t0);
    }
}
uint32_t mods_floor_px(int wx, int wy, int slot)
{
    pxctx_t *C = &pxc[slot & 15];
    int cx = (wx >> 4) & 31, cy = (wy >> 4) & 31, cell = cy * 32 + cx, qx = (wx >> 3) & 1, qy = (wy >> 3) & 1, i, j, w, sw, sd, pk, pp, v;
    int q = cell * 4 + qy * 2 + qx;
    if (C->q_frame[q] == cur_frame + 1) i = C->q_i[q];
    else {
    unsigned h = (unsigned)cell * 2654435761u; h ^= h >> 15; j = (int)(h & 3);
    w = floor_caster(rd8(0xFFE246 + (uint32_t)(cy * 32 + ((cx - 1) & 31))));
    sw = floor_caster(rd8(0xFFE246 + (uint32_t)((((cy + 1) & 31) * 32) + ((cx - 1) & 31))));
    sd = floor_caster(rd8(0xFFE246 + (uint32_t)((((cy + 1) & 31) * 32) + cx)));
    if (!qy && !qx) i = w ? (sw ? 0x1C + j : 0x10 + 2 * j) : 4 * j;
    else if (!qy) i = 4 * j + 1;
    else if (!qx) i = sw ? 0x18 + j : w ? (sd ? 0x28 + j : 0x11 + 2 * j) : sd ? 0x20 + 2 * j : 4 * j + 2;
    else i = sd ? (sw ? 0x2C + j : 0x21 + 2 * j) : 4 * j + 3;
    C->q_frame[q] = cur_frame + 1; C->q_i[q] = (signed char)i;
    }
    pk = g2pic_find(160 + floor_style); pp = g2pic_find(169);
    if (pk < 0 || pp < 0 || i < 0 || i >= 48) return 0;
    v = g2pic[pk].px[(((i / 8) * 8 + (wy & 7)) * 64 + (i % 8) * 8 + (wx & 7)) * 4];
    {   const uint8_t *q = g2pic[pp].px + (floor_col * 16 + v) * 4;
        return 0x1000000u | (uint32_t)q[0] << 16 | (uint32_t)q[1] << 8 | q[2]; }
}

/* 0x52BE player damage (A0 = player record; the frame's damage piled up in +$C0): an
   invulnerable player takes none */
static void (*orig_damage)(M68K *);
static void player_damage(M68K *c)
{
    uint32_t pl = c->a[0];
    if (level_set_g2 && pl >= 0xFF0040 && pl < 0xFF0040 + 4 * 0x2C4) {
        int p = (int)((pl - 0xFF0040) / 0x2C4);
        if (invuln[p] > 0) { wr16(pl + 0xC0, 0); return; }
        if (rd16(pl + 0xC0)) tc_inv[p] = 0;                /* hurt (goal 8) */
    }
    if (mods_enabled && rd16(0xFFE838) == 0 && pl >= 0xFF0040 && pl < 0xFF0040 + 4 * 0x2C4 && !((pl - 0xFF0040) % 0x2C4)
        && !shop_levels((int)((pl - 0xFF0040) / 0x2C4))[SB_NODRAIN] && (shop_levels((int)((pl - 0xFF0040) / 0x2C4))[SB_START2] & 3)) {
        /* SHOP "SLOWER DRAIN" (Arcade, user 2026-12-17): of the frames that drain without damage, 1 in 4 (25%) or 1 in 2
           (50%) keeps its health. The count is per player and runs the same on every online copy. */
        static unsigned drained[4]; int p = (int)((pl - 0xFF0040) / 0x2C4), lvl = shop_levels(p)[SB_START2] & 3;
        int32_t hp0 = (int32_t)rd32(pl + 0xB6); int hurt = rd16(pl + 0xC0) != 0;
        orig_damage(c);
        if (!hurt && (int32_t)rd32(pl + 0xB6) < hp0 && ++drained[p] % (lvl == 1 ? 4 : 2) == 0) wr32(pl + 0xB6, (uint32_t)hp0);
        return;
    }
    if (mods_enabled && rd16(0xFFE838) == 0 && pl >= 0xFF0040 && pl < 0xFF0040 + 4 * 0x2C4 && !((pl - 0xFF0040) % 0x2C4)
        && shop_levels((int)((pl - 0xFF0040) / 0x2C4))[SB_NODRAIN]) {   /* SHOP "NO HEALTH DRAIN" (Arcade): 0x52BE takes
                                                           the time drain d5 + the damage $C0; a frame without damage keeps its health */
        int32_t hp0 = (int32_t)rd32(pl + 0xB6); int hurt = rd16(pl + 0xC0) != 0;
        orig_damage(c);
        if (!hurt && (int32_t)rd32(pl + 0xB6) < hp0) wr32(pl + 0xB6, (uint32_t)hp0);
        return;
    }
    orig_damage(c);
}
/* SHOP GAUNTLET IV items (Quest, GAUNTLET IV only; per hero). Floor tiles: each tower has one special tile, whose
   touch handler 0x68A2 sets $138 = (area + 1) * 4 unless the tower is cleared ($FFE869 / $16D bit) or the hero
   wears its ring: SLOW Earth ($16A FLOAT RING), SLIP Water ($16B FIGHT RING), DAMAGE Fire ($16C HEAL RING; $16C also
   stops the health drain, 0x52EE), STREAM Wind ($EC MIRROR RING -- also bouncing shots), CONFUSE Castle ($29E DEFEND
   ORB, set when picked up at 0x7914); NO SHOT 0x6BEE ($138 = $18) and NO MAGIC 0x6BF6 ($1C) everywhere. The rings'
   flags are rebuilt from the equipment (0x12FAA..). Shop: HEAL RING = $16C kept set every frame (shop_tick);
   immunities = the tile's handler skipped for that hero (no side effects of the real rings); NO CONFUSE is offered
   once the DEFEND ORB has been held (profile "defend_orb"). */
static int g4_item(uint32_t pl, int bit)                 /* does this hero own that GAUNTLET IV item? */
{
    int p;
    if (!mods_enabled || rd16(0xFFE838) != 1 || mods_quest_nes() || pl < 0xFF0040 || pl >= 0xFF0040 + 4 * 0x2C4 || (pl - 0xFF0040) % 0x2C4) return 0;
    p = (int)((pl - 0xFF0040) / 0x2C4);
    if (getenv("G4G4ITEMS")) return atoi(getenv("G4G4ITEMS")) & bit;   /* test aid: pretend these items are owned */
    return shop_levels(p)[SB_G4 + shop_class(p)] & bit;
}
static void tile_log(M68K *c, const char *what)
{
    if (getenv("G4TILELOG")) fprintf(stderr, "f%ld tile %s: hero %06X area %d, $138 = %d\n", cur_frame, what, c->a[0], rd16(0xFFE844), rd16(c->a[0] + 0x138));
}
static void (*orig_tile_special)(M68K *), (*orig_tile_noshot)(M68K *), (*orig_tile_nomagic)(M68K *);
static void tile_special(M68K *c)                        /* 0x68A2: a tower's special tile */
{
    uint16_t area = rd16(0xFFE844);
    if ((area == 3 && g4_item(c->a[0], G4U_STREAM)) || (area == 4 && g4_item(c->a[0], G4U_CONFUSE))
        || (area == 0 && g4_item(c->a[0], G4U_SLOW)) || (area == 1 && g4_item(c->a[0], G4U_SLIP))) { tile_log(c, "skipped"); return; }
    orig_tile_special(c);
    tile_log(c, "special");
}
static void tile_noshot(M68K *c) { if (g4_item(c->a[0], G4U_NOSHOT)) { tile_log(c, "no-shot skipped"); return; } orig_tile_noshot(c); tile_log(c, "no-shot"); }  /* 0x6BEE */
static void tile_nomagic(M68K *c) { if (g4_item(c->a[0], G4U_NOMAGIC)) { tile_log(c, "no-magic skipped"); return; } orig_tile_nomagic(c); tile_log(c, "no-magic"); }  /* 0x6BF6 */
/* The tile handlers above only set $138; the real NO SHOT / NO MAGIC checks are in the fire routine 0x4C0C (0x4C6E:
   map byte under the hero == 2 -> "can't shoot" sound 0x34) and the potion routine 0x4D12 (0x4D5A: == 3 -> no magic),
   both reading (a4 + cell) with the cell from the hero's position +7/+8 (user 2026-12-09: the shop items did nothing).
   For a hero who owns the item, that byte reads as floor for the one call, then is put back. */
static void (*orig_hero_fire)(M68K *), (*orig_hero_magic)(M68K *);
static void tile_hidden_call(M68K *c, void (*fn)(M68K *), int bit, uint8_t code)
{
    uint32_t a = 0; uint8_t old = 0;
    if (g4_item(c->a[0], bit)) {
        int x = ((rd16(c->a[0] + 2) + 7) & 0x1F0) >> 4, y = (rd16(c->a[0] + 4) + 8) & 0x1F0;
        a = c->a[4] + (uint32_t)(x + 2 * y);
        old = rd8(a);
        if (old == code) { wr8(a, 0); tile_log(c, code == 2 ? "no-shot ignored" : "no-magic ignored"); } else a = 0;
    }
    uint16_t pots = rd16(c->a[0] + 0xCE);
    fn(c);
    if (a && rd8(a) == 0) wr8(a, old);
    if (getenv("G4TILELOG") && (c->a[0] == 0xFF0040)) {
        static int shot0 = -1; int sh = rd8(c->a[0] + 0x69) != 0, pt = rd16(c->a[0] + 0xCE) < pots;
        if (code == 2 && sh != shot0) fprintf(stderr, "f%ld tile shot %s\n", cur_frame, sh ? "FIRED" : "none"), shot0 = sh;
        if (code == 3 && pt) fprintf(stderr, "f%ld tile magic USED\n", cur_frame);
    }
}
/* SHOT RANGE (user 2026-12-09: in a wrapping maze a shot "went forever until it hit something ... leaving me unable to
   fire again"). 0x86A2 moves a hero's shot (a0 = hero; position $6C/$6E in 1/64 px, masked to the 512-px maze) and
   ends it (0x87C8: $F2 0, $76 0, $78 -1, $6A set) on a hit or outside the camera box $FFE748 -- which a wrapping
   maze may never reach. Here: the distance each shot travels is added up and after 64 squares (64 x 16 px) it ends
   the same way. Game state only (lockstep-safe). */
static void (*orig_hero_shot)(M68K *);
static int32_t shot_dist[4];
static void hero_shot(M68K *c)
{
    uint32_t pl = c->a[0]; int p;
    int16_t x0, y0, dx, dy;
    if (pl < 0xFF0040 || pl >= 0xFF0040 + 4 * 0x2C4 || (pl - 0xFF0040) % 0x2C4) { orig_hero_shot(c); return; }
    p = (int)((pl - 0xFF0040) / 0x2C4);
    if (rd8(pl + 0x6A)) { shot_dist[p] = 0; orig_hero_shot(c); return; }   /* (no shot in flight: the next one starts at 0) */
    x0 = (int16_t)rd16(pl + 0x6C); y0 = (int16_t)rd16(pl + 0x6E);
    orig_hero_shot(c);
    if (rd8(pl + 0x6A)) { if (getenv("G4SHOTLOG")) fprintf(stderr, "f%ld player %d shot ends at (%d,%d)\n", cur_frame, p + 1, ((x0 >> 6) + 8) & 0x1FF, ((y0 >> 6) + 8) & 0x1FF); shot_dist[p] = 0; return; }
    dx = (int16_t)(((rd16(pl + 0x6C) - x0) & 0x7FFF) << 1) >> 1; dy = (int16_t)(((rd16(pl + 0x6E) - y0) & 0x7FFF) << 1) >> 1;
    shot_dist[p] += abs(dx) > abs(dy) ? abs(dx) : abs(dy);
    if (shot_dist[p] >= (getenv("G4SHOTRANGE") ? atoi(getenv("G4SHOTRANGE")) : 64) * 16 * 64) {   /* (test aid G4SHOTRANGE=squares) */
        if (getenv("G4SHOTLOG")) fprintf(stderr, "f%ld player %d shot ends after %d px\n", cur_frame, p + 1, shot_dist[p] / 64);
        wr16(pl + 0xF2, 0); wr16(pl + 0x76, 0); wr16(pl + 0x78, 0xFFFF); wr8(pl + 0x6A, 0xFF); shot_dist[p] = 0;
    }
}
/* DIAGONAL SHOTS THROUGH CORNER GAPS (user 2026-12-10: Valkyrie, Wizard and Elf, Arcade and Quest; not the Warrior's
   axe). 0x86A2 tests the 4 corners of the shot's box ($224 px) with 0x87FE (d2/d3 = pixel point; map code (a4) ->
   handler table 0x8828; d1 < 0 = blocked; 0x88E8 = plain walls 0x09-0x0D). For a diagonal shot ($74 = 4 down-left,
   5 down-right, 6 up-left, 7 up-right) a plain wall only stops it when the shot's CENTRE is in it, and not even then
   within 8 px of a corner gap: the cells on both sides of the diagonal open (the two walls touch only at that corner).
   Other codes (doors, breakable walls, food, potions: they have side effects) always go to the game's test. */
static void (*orig_shot_corner)(M68K *);
static int plain_wall(uint32_t map, int x, int y) { uint8_t k = rd8(map + (uint32_t)((x & 31) + 32 * (y & 31))); return k >= 0x09 && k <= 0x0D; }
static void shot_corner(M68K *c)
{
    extern int16_t g4_hero_class_tab[4];
    uint32_t pl = c->a[0], map = c->a[4]; int m = rd16(0xFFE838), dir, slot, cls, px, py, cx, cy, x, y, sx, sy;
    if (pl < 0xFF0040 || pl >= 0xFF0040 + 4 * 0x2C4 || (pl - 0xFF0040) % 0x2C4 || (m != 0 && m != 1)) { orig_shot_corner(c); return; }
    dir = rd16(pl + 0x74); slot = (int)((pl - 0xFF0040) / 0x2C4);
    cls = g4_hero_class_tab[slot] >= 0 ? g4_hero_class_tab[slot] & 3 : rd16(pl + 0xB4) & 3;
    px = (int)(c->d[2] & 0x1FF); py = (int)(c->d[3] & 0x1FF);
    if (dir < 4 || dir > 7 || cls == 0 || !plain_wall(map, px >> 4, py >> 4)
        || (level_set_g2 && g2_active && (g2_cell[(px >> 4) + 32 * (py >> 4)] == 14 || g2_cell[(px >> 4) + 32 * (py >> 4)] == 25))) {
        orig_shot_corner(c); return; }                   /* (G2 secret walls and the dragon: the game's handler 0x88E8) */
    cx = ((rd16(pl + 0x6C) >> 6) + 8) & 0x1FF; cy = ((rd16(pl + 0x6E) >> 6) + 8) & 0x1FF;
    x = cx >> 4; y = cy >> 4;
    if (!plain_wall(map, x, y)) { if (getenv("G4SHOTLOG")) fprintf(stderr, "f%ld shot grazes wall (%d,%d), centre (%d,%d)\n", cur_frame, px >> 4, py >> 4, cx, cy); return; }   /* only the box grazes the wall: on */
    sx = (dir == 5 || dir == 7) ? 1 : -1; sy = (dir == 4 || dir == 5) ? 1 : -1;
    {   int ax = 16 * (sx > 0 ? x : x + 1), ay = 16 * (sy > 0 ? y + 1 : y);   /* gap A: open (x-sx,y) and (x,y+sy) */
        int bx = 16 * (sx > 0 ? x + 1 : x), by = 16 * (sy > 0 ? y : y + 1);   /* gap B: open (x,y-sy) and (x+sx,y) */
        if (!plain_wall(map, x - sx, y) && !plain_wall(map, x, y + sy) && abs(cx - ax) <= 8 && abs(cy - ay) <= 8) return;
        if (!plain_wall(map, x, y - sy) && !plain_wall(map, x + sx, y) && abs(cx - bx) <= 8 && abs(cy - by) <= 8) return; }
    orig_shot_corner(c);
}
static void hero_fire(M68K *c)  { tile_hidden_call(c, orig_hero_fire, G4U_NOSHOT, 2); }    /* 0x4C0C */
static void hero_magic(M68K *c) { tile_hidden_call(c, orig_hero_magic, G4U_NOMAGIC, 3); }  /* 0x4D12 */
/* ZOOM (SHOP; user 2026-11-30: locally the highest zoom any joined player owns, online the host's). Tier t 1-15 =
   "zoom out by 5t %" = a view 1 + t/20 times as wide and tall; 16 = SEE ENTIRE MAP (512 pixels tall). Only while a
   level is played in Arcade (mode 0) or Quest (1). g4host.cpp zoom_frame() draws it. */
static int zoom_tier_f(void);
int mods_zoom_now(void)
{
    extern int zoom_quit_hold;                           /* (g4host.cpp: a quit -- the maze stays up a moment, not played) */
    if (play_frame < cur_frame - 10 && !rd16(0xFFE7EA) && !in_pause_loop && !in_talk_loop && !zoom_quit_hold && !ed_on) return 0;   /* playing (10 frames' grace: a busy game frame -- 162 cycling walls redrawn at once -- skips the play tick
                                                           for ~3 frames, and the picture flashed to the plain layout; user
                                                           2026-12-01) (also under a hint box, a talk box or
                                                           the pause menu: play_tick does not run then) */
    return zoom_tier_f();
}
/* The picture's LAYOUT (display only; user 2026-12-01: the panel dropped back to full size on the black screens between
   levels): the compact panel / widescreen shape stays for the whole game, also while the maze is not played (the
   view then shows the game's own screen, centred). 0 = the original layout. */
int mods_layout_zoom(void)
{
    uint16_t m = rd16(0xFFE838); int f;
    if (!mods_enabled || m > 3) return 0;
    f = zoom_tier_f();
    return f > 1000 ? f : mods_compact() ? 1000 : 0;
}
int mods_layout_wide(void) { return zoom_tier_f() > 1000 && (mods_online ? (net_upg[0][SB_ULT] >> 2) & 1 : host_widescreen()); }
static int zoom_tier_f(void)                             /* the zoom the joined players own (no "playing" check) */
{
    uint16_t m = rd16(0xFFE838); int p, t = 0;
    if (!mods_enabled || (m != 0 && m != 1) || rd8(0xFFE820)) return 0;   /* (not the attract demo: its hero counts as
                                                          joined and took the owned zoom -- user 2026-12-06) */
    if (ed_on || (ed_mode && level_my)) return 512 * 1000 / 224;   /* MAZE EDITOR: the whole maze (and its TEST PLAY: user
                                                           2026-12-14, the full-map view by default) */
    if (getenv("G4ZOOM")) return atoi(getenv("G4ZOOM"));   /* test aid: G4ZOOM=1750 (1.75x) */
    if (mods_online) t = net_upg[0][m ? SB_QZOOM : SB_AZOOM];
    else for (p = 0; p < 4; p++)
        if (rd16(0xFF0040 + 0x2C4u * (uint32_t)p + 0xD0)) { int v = shop_levels(p)[m ? SB_QZOOM : SB_AZOOM]; if (v > t) t = v; }
    if (ultimate()) t = 0;
    return t <= 0 ? 0 : t >= SHOP_ZOOM_N ? 512 * 1000 / 224 : 1000 + 50 * t;
}
/* ZOOM IN MID-GAME (user 2026-12-15): a ZOOM line in the pause menu (Arcade, g4host.cpp) and in CAMP > Options (Quest).
   The game's zoom is the highest that a joined player owns and has switched on (zoom_tier_f), so the line shows that
   and steps it from OFF up to the highest owned; the step is written to every joined player's shop setting (the same
   "use" level as the shop's ON/OFF page, capped by what each owns) and saved. Offline only: online the zoom is part of
   the game state every copy must share (a wider view wakes more monsters). */
static int zoom_menu_m(void)                             /* 0 Arcade, 1 Quest, -1 no ZOOM line */
{
    uint16_t m = rd16(0xFFE838);
    if (!mods_enabled || mods_online || (m != 0 && m != 1) || rd8(0xFFE820) || ed_on || ed_mode || ultimate() || horde_on) return -1;
    return m;
}
int mods_zoom_menu(int *cur)                             /* -> the highest zoom owned by a joined player (0 = no line) */
{
    int m = zoom_menu_m(), p, best = 0, now = 0;
    if (m < 0) return 0;
    shop_load();
    for (p = 0; p < 4; p++) {
        const ShopProf *s = &shop_p[p]; int own, use;
        if (!rd16(0xFF0040 + 0x2C4u * (uint32_t)p + 0xD0)) continue;
        own = m ? s->q_zoom : s->a_zoom; use = m ? s->use_qzoom : s->use_azoom;
        if (own > best) best = own;
        if ((use < own ? use : own) > now) now = use < own ? use : own;
    }
    if (cur) *cur = now;
    return best;
}
void mods_zoom_step(int d)
{
    int m = zoom_menu_m(), cur = 0, best = mods_zoom_menu(&cur), v, p;
    if (m < 0 || best <= 0) return;
    v = cur + d; if (v < 0) v = 0; if (v > best) v = best;
    if (v == cur) return;
    for (p = 0; p < 4; p++) {
        ShopProf *s = &shop_p[p]; int own = m ? s->q_zoom : s->a_zoom; uint8_t *use = m ? &s->use_qzoom : &s->use_azoom;
        if (!rd16(0xFF0040 + 0x2C4u * (uint32_t)p + 0xD0) || !own) continue;
        *use = (uint8_t)(v >= own ? 255 : v);
        s->use_azoom = s->use_qzoom = *use;              /* (one ZOOM) */
    }
    shop_save();
    if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld zoom: %d -> %d (of %d)\n", cur_frame, cur, v, best);
}
void mods_zoom_label(char *out, int n, int t)            /* OFF, 5% .. 75%, FULL */
{
    if (t <= 0) snprintf(out, (size_t)n, "OFF"); else if (t >= SHOP_ZOOM_N) snprintf(out, (size_t)n, "FULL");
    else snprintf(out, (size_t)n, "%d%%", 5 * t);
}
/* COMPACT HD PANEL (user 2026-11-30: launcher option, free for everyone): the panel is drawn half size in a 52-pixel
   column (g4host.cpp zoom_frame) and the 52 pixels it frees show more maze -- the view widens, and with it the active
   area (active_list), which is game logic: online the host's setting (its shop bytes, SB_ULT bit 3). */
int mods_compact(void) { return mods_enabled && (mods_online ? (net_upg[0][SB_ULT] >> 3) & 1 : host_compact_panel()); }
/* PLAYER CAMERAS (user 2026-12-04: "per-player camera", both split screen and own view online; heroes may split up
   anywhere). The game logic part, the same on every computer: with the option on (online: the host's, shop byte SB_ULT
   bit 5) and two or more heroes in Arcade / Quest / Record (not on a boss floor), the heroes move freely (hero_run: the
   game's own off-screen flag $FFE7B5 while each moves), the whole maze stays active (active_list, as SEE ENTIRE MAP;
   the list keeps the objects nearest ANY hero), the generators count what is near the heroes, and magic (0x4E3C) only
   reaches the caster's screen. The pictures (one view per hero) are g4host.cpp's. */
static int mods_pcam_on(void)                            /* the option, in a mode it works in */
{
    uint16_t m = rd16(0xFFE838);
    if (!mods_enabled || !(m == 0 || m == 1 || m == 3) || rd8(0xFFE876)) return 0;
    return mods_online ? (net_upg[0][SB_ULT] >> 5) & 1 : host_split_screen();
}
int mods_pcam(void)
{
    int on = mods_pcam_on() && (int16_t)rd16(0xFF0B60) >= 1;   /* (count - 1: two or more heroes) */
    if (getenv("G4PCAMLOG")) { static int last = -1; if (on != last) { last = on;   /* (test aid: when the views split / join) */
        fprintf(stderr, "f%ld player cameras %s (mode %d, E876 %02X, heroes-1 %d)\n", cur_frame, on ? "SPLIT" : "shared", rd16(0xFFE838), rd8(0xFFE876), (int16_t)rd16(0xFF0B60)); } }
    return on;
}
int mods_pcam_hero(int k, int *x, int *y)               /* the k-th hero in play (the list $FF0B50): its position */
{
    uint32_t pl;
    if (k < 0 || k > (int16_t)rd16(0xFF0B60) || k > 3) return -1;
    pl = rd32(0xFF0B50 + 4u * (uint32_t)k) & 0xFFFFFF;
    if (pl < 0xFF0040 || pl >= 0xFF0040 + 4 * 0x2C4) return -1;
    *x = rd16(pl + 2) & 0x1FF; *y = rd16(pl + 4) & 0x1FF;
    return (int)((pl - 0xFF0040) / 0x2C4);              /* the player (record) */
}
int mods_played_now(void)                                /* (the picture is drawn after cur_frame moved on: the last frame
                                                           counts -- was "== cur_frame", never true there, so the zoomed view's
                                                           hold at CAMP never armed; user 2026-12-08: letters at CAMP again) */
{
    return ed_on || (play_frame >= cur_frame - 1 && !in_pause_loop && !in_talk_loop && !rd16(0xFFE7EA));   /* (the editor: drawn live) */
}   /* the maze was played this frame (else held: a menu,
                                                           a hint / talk box, the pause loop) */
int mods_view_zoom(void)
{
    uint16_t m = rd16(0xFFE838); int f = mods_zoom_now();
    if (f > 1000) return f;
    if ((!mods_compact() && !mods_pcam()) || m > 3) return 0;   /* (player cameras: the zoom picture draws the views) */
    extern int zoom_quit_hold;
    if (play_frame < cur_frame - 10 && !rd16(0xFFE7EA) && !in_pause_loop && !in_talk_loop && !zoom_quit_hold) return 0;   /* (as mods_zoom_now: playing) */
    return 1000;
}
int mods_view_width(void) { return 216 + (mods_compact() ? 52 : 0) + (mods_zoom_wide() ? 78 : 0); }
int mods_zoom_wide(void)                                 /* widescreen (user 2026-11-30: tied to the shop -- only with a
                                                           bought zoom; online the host's setting, sent with its shop bytes) */
{
    if (mods_zoom_now() <= 1000) return 0;
    return mods_online ? (net_upg[0][SB_ULT] >> 2) & 1 : host_widescreen();
}
/* ZOOM, step 3 (user 2026-12-01: "the Valkyrie's shots were appearing elsewhere on the map"): every sprite the game
   means to draw, read from GAME STATE in the sprite builder 0x1BA06's own order -- not from the 80-entry hardware table.
   In a crowded scene (>= 64 active objects, $FFEB5D set) the builder splits the records into an upper and a lower list
   and the HBlank interrupt rewrites the hardware table mid-frame, so the table held only one half; the zoomed picture
   lost the other half (a shot crossing 0x10C dropped out). Each record: y, size/link, attribute, x (object + 6 etc.).
   Crowded order: $FFAF16 x24 (+6), players' shots (+$7E), $FFA834 x8 (+$14), $FF0B50 list (+6), active objects (+6).
   Otherwise: $FFA834 x20, players' shots, the $FFE726 list (0x38, +6), $FF0B50 list, active objects. */
static int zrec_add(uint16_t *rec, int n, int max, uint32_t a)
{
    if (n >= max) return n;
    rec[4 * n] = rd16(a); rec[4 * n + 1] = rd16(a + 2); rec[4 * n + 2] = rd16(a + 4); rec[4 * n + 3] = rd16(a + 6);
    return n + 1;
}
int mods_zoom_records(uint16_t *rec, int max)
{
    int n = 0, k, cnt = (int16_t)rd16(0xFFAF14) + 1, crowd = g4_mem[0xFFEB5D] != 0 || !rd8(0xFFE874), nb = (int16_t)rd16(0xFF0B60) + 1;
    /* (the builder's two layouts: 0x1BA3A -- with $FFE874 clear (no dragon fight) it takes 0x1BCE8, the same lists as the
       crowded one: $FFAF16 x24, players' shots, $FFA834 x8. The $FFE726 list and $FFA834 slots 8-19 are then NOT updated,
       and whatever stayed in them kept an old screen place -- drawn here, they panned with the camera, more of them as
       the floor went on (user 2026-12-16, GIV WIND 4F: "pictures that move with the camera", gone on the next floor)) */
    if (nb > 64) nb = 64;
    if (cnt > 300) cnt = 300;
    if (crowd) for (k = 0; k < 24; k++) { uint32_t o = 0xFFAF16 + 0x22u * (uint32_t)k; if (rd16(o)) n = zrec_add(rec, n, max, o + 6); }
    if (!crowd) for (k = 0; k < 20; k++) { uint32_t o = 0xFFA834 + 0x1Cu * (uint32_t)k; if (g4_mem[o]) n = zrec_add(rec, n, max, o + 0x14); }
    for (k = 0; k < 4; k++) { uint32_t o = 0xFF0040 + 0x2C4u * (uint32_t)k; if (g4_mem[o + 0x69]) n = zrec_add(rec, n, max, o + 0x7E); }
    if (crowd) for (k = 0; k < 8; k++) { uint32_t o = 0xFFA834 + 0x1Cu * (uint32_t)k; if (g4_mem[o]) n = zrec_add(rec, n, max, o + 0x14); }
    if (!crowd) for (k = 0; k < 0x38; k++) {
        uint32_t o = rd32(0xFFE726 - 4u * (uint32_t)(k + 1)) & 0xFFFFFF;
        if (o && rd16(o) && !(rd16(o) == 0x34 && !rd8(0xFFE874) && !getenv("G4NODRAGONSKIP"))) n = zrec_add(rec, n, max, o + 6);
    }                                                    /* (a dead dragon's pieces, type 0x34, stay in this list with
                                                           their last places; once its logic is off -- $FFE874 clear --
                                                           they are not drawn: their tiles may hold a talk box's font by
                                                           then -- user 2026-12-09: letters where the Gold Dragon died) */
    for (k = 0; k < nb; k++) { uint32_t o = rd32(0xFF0B50 + 4u * (uint32_t)k) & 0xFFFFFF; if (o && rd16(o + 0x5A)) n = zrec_add(rec, n, max, o + 6); }
    for (k = 0; k < cnt; k++) {
        uint32_t o = rd32(0xFFAA64 + 4u * (uint32_t)k) & 0xFFFFFF;
        if (rd16(o)) n = zrec_add(rec, n, max, o + 6);   /* (generators too: a 24x24 sprite over their map cell) */
    }
    if (ed_on) cnt = 0;                                  /* MAZE EDITOR: the game is held, its list of objects is stale --
                                                           every object of the grid, placed as the builder would */
    if (cnt >= 280 || ed_on) {                           /* the list is full (ZOOM_LIST_MAX; zoomed, a crowded maze): the objects left
                                                            out still show, standing (user 2026-12-01 G1 50: they
                                                            vanished) -- their record with the place worked out here as
                                                            the builder would (crowded: x + $E - (camera x - $7C), ...) */
        static uint8_t in_list[1024]; int cell, cx = (int16_t)rd16(0xFFE740) - 0x7C, cy = (int16_t)rd16(0xFFE742) - 0x78;
        memset(in_list, 0, sizeof in_list);
        for (k = 0; k < cnt; k++) {
            uint32_t o = rd32(0xFFAA64 + 4u * (uint32_t)k) & 0xFFFFFF, g = rd32(o + 0x12) & 0xFFFFFF;   /* +$12: its grid cell */
            if (g >= 0xFFC246 && g < 0xFFC246 + 4096) in_list[(g - 0xFFC246) / 4] = 1;
        }
        for (cell = 0; cell < 1024 && n < max; cell++) {
            uint32_t e = rd32(0xFFC246 + 4u * (uint32_t)cell), o = e & 0xFFFFFF;
            if (!e || (e & 0x80000000u) || in_list[cell] || o < 0xFF0000 || !rd16(o)) continue;
            rec[4 * n] = (uint16_t)((rd16(o + 6) & ~0x1FF) | ((rd16(o + 4) + rd16(o + 0x10) - cy) & 0x1FF));
            rec[4 * n + 1] = rd16(o + 8); rec[4 * n + 2] = rd16(o + 10);
            rec[4 * n + 3] = (uint16_t)((rd16(o + 12) & ~0x1FF) | ((rd16(o + 2) + rd16(o + 0xE) - cx) & 0x1FF));
            n++;
        }
    }
    return n;
}
/* ZOOM, step 2: the game only moves and draws the objects near the camera. 0x1D6D8 (each frame, after the camera
   0x3EB8 has set $FFE748 = the active rectangle: left camx-16, right camx+0xD8, top camy-16, bottom camy+0xE0, and
   $FFE744 = its bottom-right cell) lists the objects of the collision grid $FFC246 inside it in $FFAA64 (count - 1 in
   $FFAF14; 300 entries fit): 15 cell rows, bottom up, each right to left, the edge cells by pixel. Zoomed, the
   rectangle is widened to the zoomed view (+16, as the game's) and the list built here the same way over all of it
   (other users of $FFE748 -- shots leaving the screen -- then reach the view's edge too). $FFE876 (the game's own
   other list, 0x1DA8C) is left alone. Game state + shared shop bytes only: online copies agree. */
#define ZOOM_LIST_MAX 280   /* the zoomed active list's size: $FFAA64 holds 300, and right after it come the count
                               $FFAF14 and the 24 slots $FFAF16 -- objects made during a frame are appended (0xAD9A
                               / 0x56A2: count + 1, no check), so a full list overwrote the count and slot 0 and the
                               game jumped to garbage (user 2026-12-01, online GII 3: "call into untranslated code",
                               return 0x1C9A8). 20 spare entries for a frame's new objects */
/* ZOOM: the heroes' screen box (user 2026-12-02, online: "I couldn't wander off from my friend"). The camera 0x3EB8 sets
   $FFE750 = left, right, top, bottom of the UNZOOMED screen (camx .. camx+0xC8, camy .. camy+0xD0) and the hero routine
   0x5C0A (0x5D68, 0x5DC6, 0x5E22, 0x5E7C; helpers 0x5BBE, 0x72F6) keeps every hero inside it -- zoomed, the players
   stayed one small screen apart. The camera already heads for the group's centre, so the box is widened to the zoomed
   view. The game compares box and position as 9-bit wrapped differences (roxr / ext: +-256), so a box wider than 256
   would read wrong: it is set per hero, just for its routine, clipped to +-240 pixels around that hero (a hero moves a
   few pixels a frame), and never smaller than the game's own. Game state + shared shop bytes only: online copies agree. */
static void (*orig_hero_run)(M68K *);
static void hero_run(M68K *c)                             /* 0x5C0A, a0 = the hero */
{
    int f = mods_view_zoom(), vw, vh, cx, cy, k, set = 0; uint16_t sv[4];
    uint32_t pl = c->a[0];
    hero_frame = cur_frame;                              /* (CPU OPPONENT: the heroes are moving -- Battle has no 0x3D9A tick) */
    if (getenv("G4KILLAT")) {                            /* test aid: G4KILLAT=frame,player[;frame,player..] (1-4): health 0 then */
        const char *k = getenv("G4KILLAT"); long kf; int kp;
        while (k && sscanf(k, "%ld,%d", &kf, &kp) == 2) {
            if (cur_frame == kf && pl == 0xFF0040 + 0x2C4u * (uint32_t)((kp - 1) & 3)) wr16(pl + 0xB8, 0);
            k = strchr(k, ';'); if (k) k++; } }
    if (mods_pcam() && !rd8(0xFFE7B5)) {                 /* PLAYER CAMERAS: no screen box at all */
        wr8(0xFFE7B5, 0xFF); orig_hero_run(c); wr8(0xFFE7B5, 0);
        return;
    }
    if (f > 1000 || (f == 1000 && mods_compact())) if (!rd8(0xFFE876) && !rd8(0xFFE7B5) && pl >= 0xFF0040 && pl < 0xFF0040 + 4 * 0x2C4) {
        int hx = rd16(pl + 2) & 0x1FF, hy = rd16(pl + 4) & 0x1FF, rel[4], g[4];
        vw = mods_view_width() * f / 1000; vh = 224 * f / 1000;
        if (vw > 512) vw = 512;
        if (vh > 512) vh = 512;
        cx = mods_zoom_start(0, (int16_t)rd16(0xFFE740) + 108 - vw / 2, vw) + vw / 2;   /* (the view's centre, as active_list) */
        cy = mods_zoom_start(1, (int16_t)rd16(0xFFE742) + 112 - vh / 2, vh) + vh / 2;
        for (k = 0; k < 4; k++) { sv[k] = rd16(0xFFE750 + 2u * (uint32_t)k); g[k] = ((sv[k] - (k < 2 ? hx : hy) + 256) & 0x1FF) - 256; }
        rel[0] = ((cx - hx + 256) & 0x1FF) - 256 - vw / 2; rel[1] = rel[0] + vw - 16;   /* relative to the hero */
        rel[2] = ((cy - hy + 256) & 0x1FF) - 256 - vh / 2; rel[3] = rel[2] + vh - 16;
        if (vw >= 496 || f >= 512 * 1000 / 224) { rel[0] = -240; rel[1] = 240; }   /* (user 2026-12-12: SEE FULL MAP shows the whole
                                                           width -- no box that way: on a wrapping maze the +-256 sums put an
                                                           edge behind a hero half a maze from the view's centre, and the
                                                           players were held together for nothing) */
        if (vh >= 496 || f >= 512 * 1000 / 224) { rel[2] = -240; rel[3] = 240; }
        for (k = 0; k < 4; k++) {
            if (k & 1) { if (rel[k] < g[k]) rel[k] = g[k]; if (rel[k] > 240) rel[k] = 240; }
            else       { if (rel[k] > g[k]) rel[k] = g[k]; if (rel[k] < -240) rel[k] = -240; }
            wr16(0xFFE750 + 2u * (uint32_t)k, (uint16_t)(((k < 2 ? hx : hy) + rel[k]) & 0x1FF));
        }
        set = 1;
    }
    orig_hero_run(c);
    if (set) for (k = 0; k < 4; k++) wr16(0xFFE750 + 2u * (uint32_t)k, sv[k]);
}
/* ZOOM: the camera (user 2026-12-02/04, Arcade solo, full zoom, the Elf in a wrapping maze: "screen wrapping stops when
   going right"). 0x3EB8 steps the camera towards the heroes' centre ($FFE73C) at $FFE73A pixels a frame, but takes the
   step on an axis only while every hero stays inside the UNZOOMED screen (0x3F5C-0x402A). Zoomed, hero_run lets the heroes
   roam the whole view, so a hero faster than the camera got ahead of it and from then on every step failed the test --
   the view froze until the hero walked back towards it. Zoomed, the camera runs as with G4's own free camera ($FFE7B5,
   the off-screen rule: 0x3F34 takes the step at once); hero_run still keeps the heroes in the zoomed view. Game state +
   shared shop bytes only: online copies agree. */
static void (*orig_camera)(M68K *);
static void camera(M68K *c)                              /* 0x3EB8 */
{
    int f = mods_view_zoom();
    if ((f > 1000 || (f == 1000 && mods_compact()) || mods_pcam_on()) && !rd8(0xFFE876) && !rd8(0xFFE7B5) && !getenv("G4NOCAMFIX")) {
        wr8(0xFFE7B5, 0xFF); orig_camera(c); wr8(0xFFE7B5, 0);
        wr16(0xFFE740, rd16(0xFFE740) & 0x1FF); wr16(0xFFE742, rd16(0xFFE742) & 0x1FF);   /* (that path stores the
                                                           camera unmasked: 468 + 200 = 668; the normal one keeps 0..511) */
        return;
    }
    orig_camera(c);
}
/* PLAYER CAMERAS: magic (0x4E3C, a0 = the caster) acts on every object in the active list -- with the whole maze
   active it would clear the whole maze. For the call the list holds only the objects on the caster's own screen
   (216 x 224 around the hero, as the unshared camera would show it; wider with a bought zoom), then it is put back. */
static void (*orig_magic)(M68K *);
static void magic(M68K *c)                               /* 0x4E3C */
{
    static uint32_t keep[ZOOM_LIST_MAX + 64];
    int n = (int16_t)rd16(0xFFAF14) + 1, k, m = 0, f = mods_view_zoom(), hw, hh;
    uint32_t pl = c->a[0];
    if (!mods_pcam() || n <= 0 || n > ZOOM_LIST_MAX + 64 || pl < 0xFF0040 || pl >= 0xFF0040 + 4 * 0x2C4) { orig_magic(c); return; }
    if (f < 1000) f = 1000;
    hw = mods_view_width() * f / 2000 + 8; hh = 224 * f / 2000 + 8;
    for (k = 0; k < n; k++) keep[k] = rd32(0xFFAA64 + 4u * (uint32_t)k);
    for (k = 0; k < n; k++) {
        uint32_t o = keep[k] & 0xFFFFFF; int ex, ey;
        if (keep[k] & 0x80000000u) { wr32(0xFFAA64 + 4u * (uint32_t)m++, keep[k]); continue; }   /* (the routine skips these) */
        ex = ((rd16(o + 2) - rd16(pl + 2) + 256) & 0x1FF) - 256; ey = ((rd16(o + 4) - rd16(pl + 4) + 256) & 0x1FF) - 256;
        if (ex >= -hw && ex <= hw && ey >= -hh && ey <= hh) wr32(0xFFAA64 + 4u * (uint32_t)m++, keep[k]);
    }
    wr16(0xFFAF14, (uint16_t)(m - 1));
    if (getenv("G4MAGICLOG")) fprintf(stderr, "f%ld magic (player cameras): %d active objects, %d on the caster's screen (+-%d,+-%d)\n",
                                      cur_frame, n, m, hw, hh);   /* (test aid) */
    orig_magic(c);
    for (k = 0; k < n; k++) wr32(0xFFAA64 + 4u * (uint32_t)k, keep[k]);
    wr16(0xFFAF14, (uint16_t)(n - 1));
}
static void (*orig_active_list)(M68K *);
void (*orig_generator)(M68K *);
static int zoom_base_count = -1;                         /* objects in the unzoomed area (for the generators), -1 = no zoom */
static void generator(M68K *c)                           /* 0xAA82: a generator; it spawns less when $FFAF14 (active
                                                           objects - 1) is over 64 -- zoomed, it sees the unzoomed count */
{
    uint16_t keep = rd16(0xFFAF14);
    if (getenv("G4GENLOG")) { static long calls, last; uint16_t before = rd16(0xFFAF14); calls++;
        if (cur_frame / 60 != last) { last = cur_frame / 60; fprintf(stderr, "f%ld generator: %ld calls, active-1 %d zoom base %d\n", cur_frame, calls, (int16_t)keep, zoom_base_count); }
        (void)before; }
    if (zoom_base_count < 0 || getenv("G4NOGENFIX") || (int16_t)keep + 1 >= ZOOM_LIST_MAX - 10) { orig_generator(c); return; }
                                                         /* (a nearly full list: the real count, so it holds back) */
    wr16(0xFFAF14, (uint16_t)(zoom_base_count - 1)); orig_generator(c); wr16(0xFFAF14, keep);
}
/* ZOOM: the sprite builder 0x1BA06 (in the HBlank interrupt) keeps two pointer lists of 128 entries ($FFEB78 objects
   on the upper screen, $FFED78 below) but never checks their length -- zoomed, up to 300 active objects ran past the
   second list into the sound driver's RAM ($FFF000). Zoomed, it is given at most 80 active objects (it then fills at
   most 24+4+8+4+80 = 120 entries per list); the rest get their sprite position written here, as it would
   (crowded path: x + $E - (camera x - $7C), y + $10 - (camera y - $78)). Positions are display data only. */
static void (*orig_sprite_build)(M68K *);
static void sprite_build(M68K *c)                        /* 0x1BA06 */
{
    int cnt = (int16_t)rd16(0xFFAF14) + 1, k, cx, cy;
    if (zoom_base_count < 0 || cnt <= 80 || getenv("G4NOSPRCAP")) { orig_sprite_build(c); return; }
    wr16(0xFFAF14, 79); orig_sprite_build(c); wr16(0xFFAF14, (uint16_t)(cnt - 1));
    cx = (int16_t)rd16(0xFFE740) - 0x7C; cy = (int16_t)rd16(0xFFE742) - 0x78;
    for (k = 80; k < cnt; k++) {
        uint32_t o = rd32(0xFFAA64 + 4u * (uint32_t)k) & 0xFFFFFF;
        if (!rd16(o)) continue;
        wr16(o + 12, (uint16_t)((rd16(o + 2) + rd16(o + 0xE) - cx) & 0x1FF));
        wr16(o + 6, (uint16_t)((rd16(o + 4) + rd16(o + 0x10) - cy) & 0x1FF));
    }
}
/* ZOOM: where the zoomed view starts on one axis (0 = x, 1 = y), in maze pixels. start = the place centred on the
   camera, size = the view's size. A maze that does not wrap that way ($FFE7B6 sideways, $FFE7B7 up-down) keeps the view
   inside the maze (user 2026-12-01: at full zoom every maze showed its other side across each edge); a wrapping one
   keeps it centred. Game state only (online copies agree). */
/* The maze's closing edge (user 2026-12-01: "the lower and right edges aren't shown"): Gauntlet II's mazes have walls
   only in column 0 / row 0, which also close the right / bottom side (the 512-pixel maze joins up) -- a whole-map view
   of 512 then showed open floor at the right and bottom. 16 = that axis shows one more cell (column / row 0 again) when
   it doesn't wrap, its first line is all wall and its last line isn't. Display only. */
int mods_zoom_edge(int axis)
{
    int k, first = 0, last = 0;
    if (rd8(axis ? 0xFFE7B7 : 0xFFE7B6)) return 0;
    for (k = 0; k < 32; k++) {
        first += rd8(0xFFE246 + (uint32_t)(axis ? k : k * 32)) != 0;
        last += rd8(0xFFE246 + (uint32_t)(axis ? 31 * 32 + k : k * 32 + 31)) != 0;
    }
    return first == 32 && last < 32 ? 16 : 0;
}
int mods_zoom_start(int axis, int start, int size)
{
    if (rd8(axis ? 0xFFE7B7 : 0xFFE7B6)) return start;
    int e = mods_zoom_edge(axis);                             /* (a maze closed only by its row / column 0: the view may
                                                                 go one cell past the far side to show that wall again,
                                                                 as the game's own wrapping screen does -- user 2026-12-10,
                                                                 GIV EARTH 10F at normal zoom with the compact panel) */
    if (size >= 512 + e) return 0;
    if (start > 256 + 256 - size / 2) start -= 512;           /* (the camera word is 0..511) */
    return start < 0 ? 0 : start > 512 + e - size ? 512 + e - size : start;
}
static void active_list(M68K *c)                         /* 0x1D6D8 */
{
    int f = mods_view_zoom(), vw, vh, cx, cy, l, r, t, b, row, col, rows, cols, n = 0, nb = 0;
    int bl = ((int16_t)rd16(0xFFE740) - 16) & 0x1FF, bt = ((int16_t)rd16(0xFFE742) - 16) & 0x1FF;   /* the game's own rectangle */
    zoom_base_count = -1;
    int pcam = mods_pcam();
    if (!pcam && (f < 1000 || (f == 1000 && !mods_compact()) || rd8(0xFFE876))) { orig_active_list(c); return; }
    vw = mods_view_width() * f / 1000; vh = 224 * f / 1000;
    if (pcam) vw = vh = 512;                             /* PLAYER CAMERAS: the whole maze */
    if (vw > 512) vw = 512;                              /* (as the host's view) */
    if (vh > 512) vh = 512;
    cx = mods_zoom_start(0, (int16_t)rd16(0xFFE740) + 108 - vw / 2, vw) + vw / 2;   /* the view's centre (held inside a */
    cy = mods_zoom_start(1, (int16_t)rd16(0xFFE742) + 112 - vh / 2, vh) + vh / 2;   /* maze that doesn't wrap) */
    /* (left/top margin 40, not the game's 16: a sprite starts up to 8 px right of / below its object and is up to 32
       wide, so an object 16..40 px past the left or top edge can still show -- the compact panel's wider view let
       chests and generators vanish with pixels still in view; user 2026-12-16, GIV WATER 9F) */
    if (vw + 40 >= 512) { l = 0; r = 511; } else { l = (cx - vw / 2 - 40) & 0x1FF; r = (cx + vw / 2) & 0x1FF; }
    if (vh + 40 >= 512) { t = 0; b = 511; } else { t = (cy - vh / 2 - 40) & 0x1FF; b = (cy + vh / 2) & 0x1FF; }
    wr16(0xFFE748, (uint16_t)l); wr16(0xFFE74A, (uint16_t)r); wr16(0xFFE74C, (uint16_t)t); wr16(0xFFE74E, (uint16_t)b);
    wr16(0xFFE744, (uint16_t)((r >> 4) & 31)); wr16(0xFFE746, (uint16_t)((b >> 4) & 31));
    cols = (((r - l) & 0x1FF) >> 4) + 2; rows = (((b - t) & 0x1FF) >> 4) + 2;
    if (cols > 32) cols = 32;
    if (rows > 32) rows = 32;
    {   static uint32_t cand[1024]; static int dist[1024]; int nc = 0, k, gx = (int16_t)rd16(0xFFE740) + 108, gy = (int16_t)rd16(0xFFE742) + 112;
        int hx[4], hy[4], nh = 0;                        /* PLAYER CAMERAS: each hero's own screen and distance */
        if (pcam) for (k = 0; k < 4; k++) if (mods_pcam_hero(k, &hx[nh], &hy[nh]) >= 0) nh++;
        for (row = 0; row < rows; row++) for (col = 0; col < cols; col++) {
            int cy2 = ((b >> 4) - row) & 31, cx2 = ((r >> 4) - col) & 31, ddx, ddy;
            uint32_t e = rd32(0xFFC246 + 4u * (uint32_t)(cy2 * 32 + cx2)), o;
            int ox, oy;
            if (!e) continue;
            o = e & 0xFFFFFF; ox = rd16(o + 2); oy = rd16(o + 4);
            if (((ox - l) & 0x1FF) > ((r - l) & 0x1FF) || ((oy - t) & 0x1FF) > ((b - t) & 0x1FF)) continue;
            if (nh) {                                    /* near any hero: within a screen of it (generators), and the
                                                           distance to the nearest (the list's cap) */
                int h, best = 1 << 30, near = 0;
                for (h = 0; h < nh; h++) {
                    int ex = ((ox - hx[h] + 256) & 0x1FF) - 256, ey = ((oy - hy[h] + 256) & 0x1FF) - 256;
                    if (ex * ex + ey * ey < best) best = ex * ex + ey * ey;
                    if (ex >= -124 && ex <= 124 && ey >= -128 && ey <= 128) near = 1;
                }
                nb += near; cand[nc] = e; dist[nc] = best; nc++;
                continue;
            }
            if (((ox - bl) & 0x1FF) <= 0xE8 && ((oy - bt) & 0x1FF) <= 0xF0) nb++;
            ddx = ((ox - gx + 256) & 0x1FF) - 256; ddy = ((oy - gy + 256) & 0x1FF) - 256;
            cand[nc] = e; dist[nc] = ddx * ddx + ddy * ddy; nc++;
        }
        if (nc > ZOOM_LIST_MAX) {                        /* more than the list may hold: keep the nearest the
                                                            players' screen, dropping the far ones (user 2026-12-01 G1 50:
                                                            the list was cut at its top rows -- the player and the
                                                            monsters near him vanished and stopped); the order kept */
            static int sorted[1024]; int lim;
            for (k = 0; k < nc; k++) sorted[k] = dist[k];
            std::nth_element(sorted, sorted + ZOOM_LIST_MAX - 1, sorted + nc);
            lim = sorted[ZOOM_LIST_MAX - 1];
            {   int below = 0; for (k = 0; k < nc; k++) if (dist[k] < lim) below++;
                int eq_left = ZOOM_LIST_MAX - below;     /* (ties at the limit: the first ones in list order) */
                for (k = 0; k < nc && n < ZOOM_LIST_MAX; k++)
                    if (dist[k] < lim || (dist[k] == lim && eq_left-- > 0)) wr32(0xFFAA64 + 4u * (uint32_t)n++, cand[k]);
            }
        } else for (k = 0; k < nc; k++) wr32(0xFFAA64 + 4u * (uint32_t)n++, cand[k]);
    }
    wr16(0xFFAF14, (uint16_t)(n - 1));
    zoom_base_count = nb;
    if (getenv("G4GENLOG") && cur_frame % 30 == 0) { int cc, tot = 0; for (cc = 0; cc < 1024; cc++) if (rd32(0xFFC246 + 4u * (uint32_t)cc)) tot++;
        fprintf(stderr, "f%ld zoom active %d base %d grid %d a6? \n", cur_frame, n, nb, tot); }
}
/* SHOP "+n% XP" (Quest): the end-of-floor tally 0x1C6E (c/g4_levelend.cpp g4_quest_tally) adds each hero's floor
   experience $12E (with the shares and bonuses) to the E.P. total $128; each hero's $12E is raised by their XP tier
   first. (0x13078, which also adds $12E, is the item that ends a floor.) */
static void (*orig_quest_tally)(M68K *);
static void quest_tally(M68K *c)                         /* 0x1C6E */
{
    int p;
    if (mods_enabled && rd16(0xFFE838) == 1 && !rd8(0xFFE86F) && !rd8(0xFFE866))
        for (p = 0; p < 4; p++) {
            uint32_t pl = 0xFF0040 + 0x2C4u * (uint32_t)p; int t;
            if (rd8(pl + 0x61) || rd8(pl + 0x167)) continue;
            if (ultimate()) { wr16(pl + 0x12E, 0); wr16(pl + 0x132, 0); continue; }   /* the Ultimate Challenge: no XP */
            if (!p && getenv("G4SHOPXP")) wr16(pl + 0x12E, (uint16_t)atoi(getenv("G4SHOPXP")));   /* test aid: player 1's floor XP */
            if ((t = shop_levels(p)[SB_XP + shop_class(p)])) {
                uint32_t xp = rd16(pl + 0x12E), nx = xp * (uint32_t)(100 + shop_xp_value[t - 1]) / 100;
                wr16(pl + 0x12E, (uint16_t)(nx > 0xFFFF ? 0xFFFF : nx));
                if (getenv("G4MODDEBUG")) fprintf(stderr, "f%ld shop: player %d floor XP %u -> %u (+%d%%)\n", cur_frame, p, xp, nx, shop_xp_value[t - 1]);
            }
        }
    orig_quest_tally(c);
}
/* SHOP credits (Arcade only): 0x1F2F0 (a0 = hero) runs a player's Start: on the first join of a game ($68 clear,
   no coins) it adds "credits per player" $FFE774 (Options; 10 = free play) to the shared pool $FFE772, then a coin
   (pool - 1 unless free play, coins +$D0 + 1, health + $FFE778 "health per coin"). Upgrades: credits 10-20 = the pool
   gets the rest up to that number on the first join; INFINITE = that player never takes from (or adds to) the pool;
   OWN CREDITS = the player keeps a pool of their own (at least 9); COIN MULTIPLIER xN = each coin gives N x the health.
   Everything here comes from game state and the shared shop bytes, so online copies stay in step. */
static int16_t own_cred[4];
static void (*orig_coin_start)(M68K *);
static void (*orig_all_dead)(M68K *);
static int horde_forced;                                 /* all_dead's forced values are still in place (see below) */
static uint16_t horde_cred; static uint8_t horde_used[4];
static void horde_unforce(void)                          /* put back the credits and continue flags all_dead forced: at the end
                                                           of the game 0x2ACE never returns to us, and a player 1 left with +$68
                                                           set could not join the next Battle (Start ignored -- user 2026-12-16) */
{
    int p;
    if (!horde_forced) return;
    horde_forced = 0;
    wr16(0xFFE772, horde_cred);
    for (p = 0; p < 4; p++) wr8(0xFF0040 + 0x2C4u * (uint32_t)p + 0x68, horde_used[p]);
    if (getenv("G4HORDELOG")) fprintf(stderr, "f%ld horde: credits and continue flags put back\n", cur_frame);
}
static void join_marks_clear(void)                       /* a new game starts (SELECT PLAY, the BATTLE screen): the join handler
                                                           0x1F2F0 adds a credit only for a hero whose +$68 is clear, and every
                                                           Arcade join sets it (seq: $FFE838 == 0) -- after Arcade / HORDE MODE the
                                                           Battle select took no Start (no credits left; user 2026-12-16) */
{
    int p;
    for (p = 0; p < 4; p++) wr8(0xFF0040 + 0x2C4u * (uint32_t)p + 0x68, 0);
}
static void all_dead(M68K *c)                            /* 0x2ACE: every hero is out -> "PRESS START WITHIN 20 SECONDS TO CONTINUE";
                                                           with no credits ($FFE772) and every player's continue used (+$68) it
                                                           goes straight to the end (0x2B64). HORDE MODE: always that way */
{
    uint16_t cred; uint8_t used[4]; int p;
    if (!horde_on || rd16(0xFFE838) != 0) { orig_all_dead(c); return; }
    cred = rd16(0xFFE772);
    for (p = 0; p < 4; p++) used[p] = rd8(0xFF0040 + 0x2C4u * (uint32_t)p + 0x68);
    if (!horde_forced) { horde_cred = cred; memcpy(horde_used, used, sizeof used); horde_forced = 1; }   /* (the first values only:
                                                           0x2ACE runs again while the forced ones are still in place) */
    wr16(0xFFE772, 0);
    for (p = 0; p < 4; p++) wr8(0xFF0040 + 0x2C4u * (uint32_t)p + 0x68, 0xFF);
    {   int alive = 0;
        for (p = 0; p < 4; p++) if (!rd8(0xFF0040 + 0x2C4u * (uint32_t)p + 0x61)) alive = 1;
        if (!alive) {
            long long tot = battle_pts[0] + battle_pts[1] + battle_pts[2] + battle_pts[3];
            if (tot) snprintf(banner, sizeof banner, "GAME OVER: WAVE %d +%lldK", horde_wave, tot / 1000);
            else snprintf(banner, sizeof banner, horde_wave >= horde_best && horde_wave > 1 ? "GAME OVER: WAVE %d" : "GAME OVER: WAVE %d", horde_wave);
            banner_until = cur_frame + 240;
            if (!horde_over) fprintf(stderr, "f%ld HORDE MODE over: wave %d (best %d)\n", cur_frame, horde_wave, horde_best);
            horde_over = 1;
        }
    }
    orig_all_dead(c);
    horde_unforce();                                     /* (when it does return: someone still stands) */
}
static void coin_start(M68K *c)                          /* 0x1F2F0 */
{
    uint32_t pl = c->a[0]; int p; const uint8_t *lv; int first, base, want, inf, indiv; uint16_t shared = 0, opt = 0, coins0;
    if (mods_enabled && rd16(0xFFE838) == 2 && pl >= 0xFF0040 && pl < 0xFF0040 + 4 * 0x2C4 && !((pl - 0xFF0040) % 0x2C4)
        && (rd8(pl + 0x24) & 0x80) && rd8(pl + 0x61) && rd16(pl + 0xD0) && hero_frame >= cur_frame - 2 && !rd8(0xFFE81E)
        && cur_frame - pause_end_frame > 15) {           /* (not the Start that just ended a pause) */
        wr8(0xFFE81E, 0xFF); return;                     /* BATTLE: a player out of the round pauses with Start (the game takes it
                                                           as a coin, so with only CPUs left standing nobody could pause --
                                                           user 2026-12-16: "I was dead") */
    }
    if (!mods_enabled || rd16(0xFFE838) != 0 || pl < 0xFF0040 || pl >= 0xFF0040 + 4 * 0x2C4 || (pl - 0xFF0040) % 0x2C4) { orig_coin_start(c); return; }
    p = (int)((pl - 0xFF0040) / 0x2C4); lv = shop_levels(p);
    if (horde_on && !horde_over && (rd8(pl + 0x24) & 0x80) && rd8(pl + 0x61) && rd8(pl + 0x68)) return;   /* HORDE MODE: a hero who fell stays out
                                                           (new players may still join) */
    first = !rd8(pl + 0x68) && !rd16(pl + 0xD0);
    base = (int16_t)rd16(0xFFE774); inf = lv[SB_INF]; indiv = lv[SB_INDIV];
    want = lv[SB_CRED] ? 9 + lv[SB_CRED] : 0;
    if (indiv && want < 9) want = 9;
    coins0 = rd16(pl + 0xD0);
    if (indiv) { if (first) own_cred[p] = 0; shared = rd16(0xFFE772); wr16(0xFFE772, (uint16_t)own_cred[p]); }
    if (inf) { shared = indiv ? shared : rd16(0xFFE772); opt = (uint16_t)base; wr16(0xFFE772, 1); wr16(0xFFE774, 10); }
    orig_coin_start(c);                                  /* (runs every frame; a coin only when Start is pressed) */
    if (!inf && first && rd16(pl + 0xD0) > coins0 && base != 10 && want > base)   /* the first join: the rest of the credits */
        wr16(0xFFE772, (uint16_t)(rd16(0xFFE772) + want - base));
    if (inf) { wr16(0xFFE774, opt); wr16(0xFFE772, shared); }
    else if (indiv) { own_cred[p] = (int16_t)rd16(0xFFE772); wr16(0xFFE772, shared); }
    if (rd16(pl + 0xD0) > coins0 && lv[SB_HP]) {         /* a coin went in: COIN MULTIPLIER xN (the game gave 1 x) */
        int32_t hpc = (int32_t)rd32(0xFFE778), m = shop_mult_value[lv[SB_HP] - 1];
        if (hpc > 0) wr32(pl + 0xB6, rd32(pl + 0xB6) + (uint32_t)((m - 1) * hpc));
    }
    if (getenv("G4MODDEBUG") && rd16(pl + 0xD0) != coins0)
        fprintf(stderr, "f%ld shop: player %d coin (first %d): pool %d own %d health %d\n", cur_frame, p, first, (int16_t)rd16(0xFFE772),
                own_cred[p], (int32_t)rd32(pl + 0xB6));
}

int mods_logo_kind(void)                               /* the game the panel logo names */
{
    uint16_t mode = rd16(0xFFE838);
    if (mods_quest_nes()) return 3;                     /* GAUNTLET III (the NES quest) */
    if (!mods_enabled || (mode != 0 && mode != 3)) return 0;   /* Quest and Battle keep Gauntlet 4 */
    if (horde_on && !horde_over) return 0;              /* HORDE MODE: Battle's GAUNTLET 4 logo (user 2026-12-15) */
    return level_set_g2 && g2_count && !level_set_g3 ? 2 : 1;   /* Gauntlet II, or the arcade Gauntlet
                                                       (the Deeper Dungeons mazes too: Gauntlet's own sequel disk) */
}
int mods_atari_colours(void)                           /* Deeper Dungeons: the Atari 8-bit's colours */
{
    uint16_t mode = rd16(0xFFE838);
    return mods_enabled && (mode == 0 || mode == 3) && level_set_g3 && g2_count;
}
const char *mods_banner(long frame) { return (banner[0] && frame < banner_until) ? banner : NULL; }

/* ------------------------------------------------------------------ dispatcher hook */
/* 0x1792E: "hurry the story text?" (Quest's opening and other scripted text, 0x1767C): Z set while
   any hero holds Start. Holding Start makes some gamepads switch modes, so A or B held hurries the
   text too (C still turns the page, 0x17962). */
/* GAUNTLET III's opening text (user 2026-11-27), in place of Gauntlet 4's English opening. That one is the
   plain-text page list 0x2E8D2 shown by 0x1767C (-> 0x1789E when $FFE791 = 0, English; the Japanese one
   draws picture pages): per page a word (palette 0x8413) and a pointer to its lines (longs: a string, 0 =
   an empty line, negative = the end of the page), lines 3 rows apart from row 1, column 1, up to 38
   characters; $FFFF ends the list. Each page stays 0xEF frames (A, B or C hurries it). Ours is built at
   STORY_AT (outside the ROM image) with the paragraphs word-wrapped, a page per entry of g3_story. */
#define STORY_AT 0x2F9000u
static const char *const g3_story[][3] = {
    {"They came one day to plunder the land.",
     "Countless people fell to the hordes of terrible monsters. Women, children, it didn't matter to them.", 0},
    {"The survivors only know the name of their master. A being named Morack.",
     "Rumor had it that Morack's power comes from an orb, long thought lost to the ages.", 0},
    {"Legend foretold that the Sacred Orb was known to grant great power to its owner.",
     "Armies have been sent to Morack's domain, but only silence followed.", 0},
    {"The realm's last hope arrives at the gates:", "=A group of adventurers.", 0},   /* '=': centred */
};
static uint32_t g3_story_list;
static void g3_story_build(void)
{
    uint32_t at = STORY_AT, lines[16 * 4], pages[8]; int np = 0, p, k;
    char buf[40];
#define S_PUT(str) do { const char *q_ = (str); uint32_t a_ = at; do wr8(at++, (uint8_t)*q_); while (*q_++); at = (at + 1) & ~1u; lines[nl++] = a_; } while (0)
    for (p = 0; p < (int)(sizeof g3_story / sizeof g3_story[0]); p++) {
        int nl = 0; uint32_t la;
        lines[nl++] = 0;                                 /* an empty first line, as most of Gauntlet 4's pages */
        for (k = 0; k < 3 && g3_story[p][k]; k++) {
            const char *t = g3_story[p][k];
            if (k) lines[nl++] = 0;                      /* an empty line between paragraphs */
            if (*t == '=') { int n = (int)strlen(t + 1), pad = (38 - n) / 2; memset(buf, ' ', (size_t)pad); strcpy(buf + pad, t + 1); S_PUT(buf); continue; }
            {   int first = 1;
                while (*t && nl < 60) {                  /* word wrap: 38 columns, the paragraph's first line indented */
                    int room = first ? 37 : 38, n = (int)strlen(t), cut = n;
                    if (n > room) { cut = room; while (cut > 0 && t[cut] != ' ') cut--; if (!cut) cut = room; }
                    snprintf(buf, sizeof buf, "%s%.*s", first ? " " : "", cut, t);
                    S_PUT(buf);
                    t += cut; while (*t == ' ') t++; first = 0;
                }
            }
        }
        la = at; for (k = 0; k < nl; k++) { wr32(at, lines[k]); at += 4; }
        wr32(at, 0xFFFFFFFFu); at += 4;
        pages[np++] = la;
    }
#undef S_PUT
    g3_story_list = at;
    for (p = 0; p < np; p++) { wr16(at, 0x8413); wr32(at + 2, pages[p]); at += 6; }
    wr16(at, 0xFFFF);
}
/* GAUNTLET III's endings (user 2026-11-28), shown by Gauntlet IV's ending 0x164E6 (0x1767C with list 0x2E5A2[$FFE864]:
   0x2E8F2 / 0x2E90C / 0x2E92C) in place of its text: g3_ending 1 = the Orb taken, 2 = the Orb destroyed and Morack
   beaten. Paragraphs word-wrapped (38 columns, first line indented), as many per page as fit in 9 lines. */
static const char *const g3_end1[] = {
    "The only one to penetrate Morack's defenses, successfully destroyed the evil and elusive Morack, and retrieved the Sacred Orb.",
    "Upon recovering the Orb, the Hero began feeling strange. When greeted by the grateful villagers, the triumphant adventurer only saw a red haze.",
    "When the one came to, the villagers and the village was no more, the air smelled of smoldering ash, and the Hero's hands were stained in blood.",
    "Little did the adventurer realize that Morack placed a fragment of his soul into the Sacred Orb.",
    "Even from beyond the grave, Morack ruled the land with absolute carnage.",
    "Tragically, the Hero's mind, body and soul were no longer their own.", 0 };
static const char *const g3_end2[] = {                   /* user's "Outro #2: Destroy the Orb" (sheet 2026-11-29) */
    "The only group of adventurers to penetrate Morack's defenses, in the end, decided that such great power should never fall into any hands, good or bad. Great power can only truly be achieved from within.",
    "Once upon a time, Morack was a great sorcerer that was selfless in his charity. What could the Sacred Orb have done to him? We will likely never know.",
    "With Morack's legions decimated, all that was left was for the kingdom's remaining armies to enter and reclaim the rest of the treasures that were stolen over the ages. The realm will recover in time.",
    "The names of the Heroes will be remembered for all time.", 0 };
#define ENDING_AT 0x2FD000u                       /* after DLG_AT's 12 KB (dialogue was 8.5 KB, 2026-11-29) */
static uint32_t g3_end_list[3];
static int wrap_lines(const char *t, char out[][40], int max)   /* 38 columns, the first line indented */
{
    int n = 0, first = 1;
    if (*t == '=') { int len = (int)strlen(t + 1), pad = (38 - len) / 2; memset(out[0], ' ', (size_t)pad); strcpy(out[0] + pad, t + 1); return 1; }
    while (*t && n < max) {
        int room = first ? 37 : 38, len = (int)strlen(t), cut = len;
        if (len > room) { cut = room; while (cut > 0 && t[cut] != ' ') cut--; if (!cut) cut = room; }
        snprintf(out[n++], 40, "%s%.*s", first ? " " : "", cut, t);
        t += cut; while (*t == ' ') t++; first = 0;
    }
    return n;
}
static uint32_t g3_pages_build(const char *const *para, uint32_t at)   /* -> the page list (0x1767C's format) */
{
    uint32_t page_lines[8][12], pages[8]; int np = 0, nl = 0, k, p;
    char w[12][40];
    for (k = 0; para[k] && np < 8; k++) {
        int n = wrap_lines(para[k], w, 8), i;
        if (nl && nl + 1 + n > 9) { pages[np] = 0; page_lines[np][nl] = 0xFFFFFFFFu; np++; nl = 0; }
        if (!nl) page_lines[np][nl++] = 0;               /* an empty first line, as Gauntlet IV's pages */
        else page_lines[np][nl++] = 0;                   /* an empty line between paragraphs */
        for (i = 0; i < n && nl < 11; i++) {
            uint32_t a = at; const char *q = w[i];
            do wr8(at++, (uint8_t)*q); while (*q++);
            at = (at + 1) & ~1u; page_lines[np][nl++] = a;
        }
    }
    if (nl) { page_lines[np][nl] = 0xFFFFFFFFu; np++; }
    for (p = 0; p < np; p++) {
        int i; pages[p] = at;
        for (i = 0; page_lines[p][i] != 0xFFFFFFFFu; i++) { wr32(at, page_lines[p][i]); at += 4; }
        wr32(at, 0xFFFFFFFFu); at += 4;
    }
    {   uint32_t list = at;
        for (p = 0; p < np; p++) { wr16(at, 0x8413); wr32(at + 2, pages[p]); at += 6; }
        wr16(at, 0xFFFF); at += 2;
        g3_end_list[0] = at;                             /* where the next build goes */
        return list;
    }
}
/* GAUNTLET III's credits (user 2026-11-30). Gauntlet IV's staff roll 0x17012 (called by the ending at 0x16598)
   scrolls the list 0x2E5B6 (English) / 0x2ADE0: 8-byte records, word type, word colour, long text; type 0 =
   picture (0x25AA9 = none, a pause), 1 = a centred line (colour 0x10 headings, 0x13 names; 0x25A83 = blank),
   2-5 = the heroes' names, 6 = the PRESENTED BY logo; $FFFFFFFF ends. Both lists start with a type-0 record, so
   the type-0 handler 0x1719E swaps a4 for our list there. '#' = heading colour, "" = a blank line. */
static const char *const g3_credits[] = {
    "", "#Episode III", "#The Sacred Orb", "", "", "", "",        /* GAUNTLET = the logo picture above */
    "#GAUNTLET IV STAFF", "", "",
    "#PROGRAMMER", "Tetsuya Abe", "",
    "#PLANNER", "Masatoshi Kawasaki", "",
    "#SCENARIO WRITER", "Gorou Sumiyoshi", "",
    "#GRAPHIC DESIGNER", "Makoto Asao", "Naoki Horii", "",
    "#MUSIC COMPOSER", "Masaharu Iwata", "Hitoshi Sakimoto", "",
    "#PCM EFFECTOR", "Earl Vickers", "",
    "#ENGLISH TRANSLATOR", "Bill Hindorff", "",
    "#ADVISER", "Jun Amanai", "Takahiro Takeda", "",
    "#SPECIAL THANKS", "Takehiro Kawachi", "Taro Kibukawa", "Takashi Kasai", "Satoshi Mizoguchi", "Takeshi Kawasaki",
    "Takeshi Honda", "Maruchika Kashiwa", "Koutaro Yanagidate", "Nobutake Fujita", "Shinya Sato", "Akira Toyota",
    "Hidetoshi Shiraga", "Chris Ryu Tang", "", "",
    "#DIRECTOR", "Naoki Horii", "", "",
    "#PROJECT MANAGER", "Jun Amanai", "", "",
    "#PRODUCER", "Kazuo Matsunaga", "", "", "", "", "",
    "#ORIGINAL NES CREDITS", "", "",
    "#GAME DESIGN & SOFTWARE", "Erich Horn", "",
    "#ORIGINAL GAME DESIGN", "Ed Logg", "",
    "#PROJECT LEADER", "Chris Downend", "",
    "#GRAPHICS", "Sam Comstock", "Susan G. McBride", "Bridget Erdmann", "",
    "#MUSIC & SOUND EFFECTS", "Hal Canon", "",
    "#VOICE", "Earl Vickers", "",
    "#TECHNICAL SUPPORT", "Cris Drobny", "David Wiebenson", "Pat McCarthy", "",
    "#COVER PAINTING", "Joseph Chiodo", "",
    "#SPECIAL THANKS", "Randy Broweleit", "", "", "", "", "",
    0 };
static const char *const pc_credits[] = {                /* both Quest games' rolls: the DECOMPILED PC VERSION block was
                                                           removed (user 2026-11-30: names out of the released credits) */
    0 };   /* then Gauntlet IV's own ending records */
#define CREDITS_AT 0x2FE000u                             /* after the ending pages; must end before 0x300000 (Deeper Dungeons) */
static uint32_t credits_next = CREDITS_AT;
static uint32_t g3_credits_list, g4_credits_list;
static int credits_on;                                   /* 1 GAUNTLET III, 2 GAUNTLET IV (while 0x17012 runs) */
static uint32_t credits_build(int g4)                    /* -> the list; GAUNTLET IV = its own records + the PC block */
{
    const char *const *part[2]; uint32_t at = credits_next, txt[240], list; int n = 0, k, p, m = 0;
    char col[240];
    part[0] = g4 ? 0 : g3_credits; part[1] = pc_credits;
    if (g3_end_list[0] > CREDITS_AT) fprintf(stderr, "GAUNTLET III endings run into the credits at %06X\n", CREDITS_AT);
    for (p = 0; p < 2; p++) for (k = 0; part[p] && part[p][k] && n < 240; k++) {
        const char *q = part[p][k] + (part[p][k][0] == '#');
        col[n] = part[p][k][0] == '#' ? 0x10 : 0x13;
        if (!*q) { txt[n++] = 0x25A83u; continue; }     /* Gauntlet IV's blank line */
        txt[n++] = at; do wr8(at++, (uint8_t)*q); while (*q++);
    }
    at = (at + 1) & ~1u; list = at;
    if (g4) {                                            /* Gauntlet IV's roll up to PRODUCER and its blanks */
        for (k = 0x2E5B6; k < 0x2E80E; k += 4) { wr32(at, rd32((uint32_t)k)); at += 4; }
    } else { wr32(at, 0); wr32(at + 4, 0x25AA9u); at += 8; }   /* the type-0 record the swap happens on */
    for (k = 0; k < n; k++) { wr16(at, 1); wr16(at + 2, (uint16_t)col[k]); wr32(at + 4, txt[k]); at += 8; m++; }
    for (k = 0x2E80E; k < 0x2E8CE; k += 4) { wr32(at, rd32((uint32_t)k)); at += 4; }   /* Gauntlet IV's end (user 2026-11-30):
        ADVENTURER / DRAGON + each hero's name and HISTORY (play time, monsters killed, deaths), PRESENTED BY, TENGEN */
    wr32(at, 0xFFFFFFFFu); at += 4;
    if (at > 0x300000u) fprintf(stderr, "credits: %06X runs into Deeper Dungeons\n", at);
    credits_next = at;
    return list;
}
static void (*orig_staff_roll)(M68K *), (*orig_staff_pic)(M68K *);
static void staff_roll(M68K *c)                          /* 0x17012 */
{
    credits_on = mods_quest_nes() || (mods_enabled && quest_nes && g3_ending) ? 1 : mods_enabled ? 2 : 0;
    if (credits_on && rd16(0xFFE838) == 1) {             /* the Quest was finished: these heroes count for the Ultimate Challenge */
        int p; shop_load();
        for (p = 0; p < 4; p++) {
            int prof = shop_profile(p);
            if (prof < 0 || !rd16(0xFF0040 + 0x2C4u * (uint32_t)p + 0xD0)) continue;
            if (credits_on == 1) shop_p[prof].g3_done |= (uint8_t)(1 << shop_class(p)); else shop_p[prof].g4_done |= (uint8_t)(1 << shop_class(p));
        }
        shop_save();
    }
    if (credits_on && getenv("G4CREDITSG4")) credits_on = 2;   /* test aid: GAUNTLET IV's roll (e.g. after G4ORBTEST's ending) */
    orig_staff_roll(c);
    credits_on = 0;
}
static void staff_pic(M68K *c)                           /* 0x1719E: a type-0 record, a4 -> its long */
{
    if (credits_on == 1 && (c->a[4] == 0x2E5BAu || c->a[4] == 0x2ADE4u)) {
        if (!g3_end_list[1]) { g3_end_list[1] = g3_pages_build(g3_end1, ENDING_AT); g3_end_list[2] = g3_pages_build(g3_end2, g3_end_list[0]); }
        if (!g3_credits_list) g3_credits_list = credits_build(0);
        c->a[4] = g3_credits_list + 4;
        host_plane_a_swap(0x261, 0x266, 0x2232);         /* the logo's "EPISODE IV" (its only tiles) -> the logo's empty tile */
        if (getenv("G4MODDEBUG")) fprintf(stderr, "GAUNTLET III: credits\n");
    }
    if (credits_on == 2 && c->a[4] == 0x2E5BAu) {        /* GAUNTLET IV (English list only) */
        if (!g4_credits_list) g4_credits_list = credits_build(1);
        c->a[4] = g4_credits_list + 4;
        if (getenv("G4MODDEBUG")) fprintf(stderr, "GAUNTLET IV: credits + PC version\n");
    }
    orig_staff_pic(c);
}
static void (*orig_story)(M68K *);
static void story(M68K *c)                               /* 0x1767C(list, frames per page) */
{
    uint32_t arg = rd32(c->a[7] + 4);
    if (mods_quest_nes() || (mods_enabled && quest_nes && g3_ending)) {
        if ((arg == 0x2E8F2 || arg == 0x2E90C || arg == 0x2E92C) && (g3_ending == 1 || g3_ending == 2)) {
            uint16_t fr = rd16(c->a[7] + 8);
            if (!g3_end_list[1]) { g3_end_list[1] = g3_pages_build(g3_end1, ENDING_AT); g3_end_list[2] = g3_pages_build(g3_end2, g3_end_list[0]); }
            if (getenv("G4MODDEBUG")) fprintf(stderr, "GAUNTLET III: ending %d\n", g3_ending);
            wr32(c->a[7] + 4, g3_end_list[g3_ending]); wr16(c->a[7] + 8, 0x1E0);   /* 8 s a page (A, B or C hurries it) */
            orig_story(c);
            wr32(c->a[7] + 4, arg); wr16(c->a[7] + 8, fr);
            return;
        }
    }
    if (mods_quest_nes() && rd32(c->a[7] + 4) == 0x02E8D2) {
        if (!g3_story_list) g3_story_build();
        wr32(c->a[7] + 4, g3_story_list);
        orig_story(c);
        wr32(c->a[7] + 4, 0x02E8D2);
        return;
    }
    orig_story(c);
}

/* GAUNTLET III dialogue (user's drafts, 2026-11-27; levels/gauntlet3/dialogue_sheet.txt). Gauntlet IV shows its
   dialogue boxes with 0x174E2 / 0x17588 (list, 0x12C, 3, 0x16 or 4); a list = 8-byte records (word lines - 1, word
   palette, long -> line-pointer longs), $FFFF ends. In GAUNTLET III the list argument is swapped for ours by
   address: the merchant by the number of keys (crystals) -- every Gauntlet IV variant of a count gets the same
   talk -- and the villain (Morack) when a key is taken. Boxes: lines split by " / ", at most 3 x 23 characters.
   The merchant's talks end with Gauntlet IV's own item box (the items are really given). */
#define DLG_AT 0x2FA000u
static const char *const dlg_m0[] = { "I'm assuming you are / also here to take on / Morack? Hmm?", "Retrieve the stolen / treasure?",
    "Take the Sacred Orb?", "You realize you're / just going to add to", "the pile of dead / bodies inside, right?",
    "It'd be funny if it / wasn't so sad.", "Still, my job is to / at least humor you on", "your folly by selling / you equipment and / supplies.",
    "Also, to get into / Morack's Vault, you'll / need four keys.", "Each are in the / labyrinths below.",
    "I'll spare you some / supplies. That's all.", "I'll open the shop when / I know you're going to / live long enough.", 0 };
static const char *const dlg_k1[] = { "Hmph.", "Just because you got / one key doesn't mean", "I'm going to give you / any discounts.",
    "Or pity.", "It's still a long road / ahead, so I'll spare / you a drink.", 0 };
static const char *const dlg_k1g[] = { "Hmph.", "Just because you got / one key doesn't mean", "I'm going to give you / any discounts.",
    "Or pity.", "It's still a long road / ahead, so I'll spare / you and your friends", "a drink.", 0 };   /* M1, 2+ heroes (user 2026-11-29) */
#define DLG_K1_GROUP 0x0FB020u                           /* M1 for a group: Gauntlet IV has one list (0x2E97C), we split it by $FF0B60 */
static const char *const dlg_k2[] = { "Interesting.", "Usually there would be / screams before the / silence,",
    "but all I heard were / the blood-gurgles of / Morack's minions.", "You're definitely / being noticed, now.",
    "That might not be / a good thing.", "I'll keep selling / you the goods,", "as long as you bring / me some coin.",
    "Just be aware that / things are going to get", "a lot nastier / from here on out.", 0 };
static const char *const dlg_k3[] = { "I feel conflicted.", "I serve Morack, but / it's starting to",
    "appear that you might / be the one I've / been waiting for.", "You might be the one / to put an end to",
    "Morack's reign / of carnage.", "You might want to / stock up on better", "equipment before / you go.", 0 };
static const char *const dlg_k4[] = { "You've done it! / The vault is ahead.", "No one has made / it this far.",
    "Even I have no idea / what's in there.", "Be careful, / and good luck.", "Hopefully we'll see / each other again.", 0 };
static const char *const dlg_h1[] = { "So, you're here to / try for the vault.", "You're welcome to / try, of course.",
    "But just to warn you, / it's going to get", "more difficult / from here on out.", "I will watch for / my amusement.", 0 };
static const char *const dlg_h2[] = { "So you now have / two of the keys.", "I must say, you're / putting on quite a / show, and all for me.",
    "I look forward to / more entertainment,", "especially when / you die.", "It's inevitable, / really.", "That will be the / best part.",
    "Oh, and do remember / to scream.", "I love it when my / victims scream.", 0 };
static const char *const dlg_h3[] = { "Getting tired, yet?", "You've managed to get / three of the keys.",
    "The smell from all the / death must be / overwhelming in there.", "When you die, I must / remember to send in",
    "some people to / clean up the place.", 0 };
static const char *const dlg_h4[] = { "So, this is it.", "Someone is finally / going to try to / penetrate my vault.", "This is going to / be fun.", 0 };
static const char *const dlg_x1[] = { "Playtime is over, now.", "Did you really think / you were going to take / my precious Orb?",
    "Don't make me laugh.", "I will enjoy dining / on your charred flesh.", 0 };
/* the Vault finale (orb_enter); "@NAME" = the hero's name */
/* the reward box when a Labyrinth's key (Gauntlet IV: crystal) is taken -- by Labyrinth, not by the boss floor's tower
   (user's sheet C-COURT .. C-WATER, 2026-11-28; 23 columns, so "You got the" / the key's name) */
static const char *const dlg_c_court[] = { " You got the / COURTYARD KEY", 0 };
static const char *const dlg_c_forest[] = { " You got the / FOREST KEY", 0 };
static const char *const dlg_c_dungeon[] = { " You got the / DUNGEON KEY", 0 };
static const char *const dlg_c_water[] = { " You got the / WATER KEY", 0 };
#define DLG_KEY_BOX 0x0FB010u                            /* + Labyrinth 0..3 (nesquest.h order) */
static const char *const dlg_destiny[] = { "The Sacred Orb is / yours. Its power is / yours to command.",   /* X8 */
    "Claim it as your own. / Ultimate ...... / POWER .......", 0 };
static const char *const dlg_x9[] = { "Suddenly you feel / strange.", 0 };   /* the Orb taken */
static const char *const dlg_x10[] = { "The Orb was the last / of my essence.",   /* the Orb shot */
    "If I'm going to Hell, / I'M TAKING YOU WITH ME!", 0 };
/* the merchant after the Vault (0x166EC, list 0x2E562[$FFE864 - 1]): E1 nobody died in the finale, E3 one hero,
   E4 more (orb_epilogue_pick); E2 removed by the user (never reached here; E1's text in case) */
#define DLG_E1_REST "So, what happened to / the Sacred Orb?", DLG_E1_TAIL
#define DLG_E1_TAIL "...!?", "I see. But I have to / ask: Not knowing in", \
    "advance, why would / you turn away from", "that kind of power?", "....", "....", "....", "....", \
    "I suppose I never / thought of it like / that.", "Welp, it looks like I / have a lot of work", \
    "to do. Hopefully we'll / see each other again."
static const char *const dlg_e1[] = { "Thank the maker, you're / back!", "I admit, I had my / doubts about you at",
    "first, but I'm glad / to have been wrong", "about you.", DLG_E1_REST, 0 };
static const char *const dlg_e3[] = { "What happened to / your friend?", "...!?", "I see. Before his / end, Morack claimed",
    "another soul. I will / mourn for your", "friend.", "By the way, what / happened to the / Sacred Orb?", DLG_E1_TAIL, 0 };
static const char *const dlg_e4[] = { "What happened to / the others?", "...!?", "I see. Before his / end, Morack claimed",
    "more souls. I will / mourn for your", "friends.", "By the way, what / happened to the / Sacred Orb?", DLG_E1_TAIL, 0 };
static const char *const dlg_x3[] = { "The Sacred Orb can / only be held by one.", 0 };
static const char *const dlg_x4[] = { "@NAME / you have proven / yourself worthy.", 0 };
static const char *const dlg_x7[] = { "Show me that you are / worthy.", 0 };
static const char *const dlg_x0[] = { "Morack is dead, yet his / voice echoes from / somewhere.", 0 };   /* narration, floor-10 dragon death */
static const char *const dlg_x2[] = { "I guess this was / inevitable. I think you / know what to do now....", 0 };   /* the first dragon beaten */
static const char *const dlg_x6[] = { "Reconsider. This / opportunity does not / come often.", 0 };
static const struct { uint32_t g4; const char *const *text; uint16_t pal; int item; } dlg_map[] = {
    {0x2E93A, dlg_m0, 0x810B, 1},                                            /* first meeting (0x165C0) */
    {0x2E97C, dlg_k1, 0x810B, 1}, {DLG_K1_GROUP, dlg_k1g, 0x810B, 0x2E97C},       /* merchant, 1 key (0x1660A); solo / group */
    {0x2E9AE, dlg_k2, 0x810B, 1}, {0x2E9E8, dlg_k2, 0x810B, 1},              /* 2 keys */
    {0x2EA9E, dlg_k3, 0x810B, 1}, {0x2EA22, dlg_k3, 0x810B, 1}, {0x2EA5C, dlg_k3, 0x810B, 1},   /* 3 keys */
    {0x2EB1A, dlg_k4, 0x810B, 1}, {0x2EB64, dlg_k4, 0x810B, 1}, {0x2EAE8, dlg_k4, 0x810B, 1},   /* 4 keys */
    {0x2ED4A, dlg_h1, 0x0003, 0}, {0x2ED7C, dlg_h2, 0x0003, 0},              /* Morack, key taken (0x16774) */
    {0x2ED96, dlg_h3, 0x0003, 0}, {0x2EDB8, dlg_h4, 0x0003, 0},
    {0x2EDD2, dlg_x1, 0x0003, 0},                                            /* the castle, before the fight */
    {0x2EE20, dlg_x4, 0x0003, 0},                                            /* the Orb chamber: each hero's name */
    {DLG_KEY_BOX + 0, dlg_c_court, 0x000B, 0}, {DLG_KEY_BOX + 1, dlg_c_forest, 0x000B, 0},
    {DLG_KEY_BOX + 2, dlg_c_dungeon, 0x000B, 0}, {DLG_KEY_BOX + 3, dlg_c_water, 0x000B, 0},
    {DLG_ORB_DESTINY, dlg_destiny, 0x0003, 0}, {DLG_ORB_TAKEN, dlg_x9, 0x0003, 0}, {DLG_ORB_SHOT, dlg_x10, 0x0003, 0},
    {0x2EBA6, dlg_e1, 0x810B, 0}, {0x2ECCC, dlg_e1, 0x810B, 0}, {0x2EBF8, dlg_e3, 0x810B, 0}, {0x2EC62, dlg_e4, 0x810B, 0}, {DLG_ORB_ONLYONE, dlg_x3, 0x0003, 0}, {DLG_ORB_FIGHT, dlg_x7, 0x0003, 0},
    {0x2ED40, dlg_x0, 0x0003, 0}, {0x2EE04, dlg_x2, 0x0003, 0}, {DLG_ORB_RECONSIDER, dlg_x6, 0x0003, 0},   /* X2 (0x1690A, floor 10), X6 */
};
static uint32_t dlg_built[sizeof dlg_map / sizeof dlg_map[0]];
static uint32_t dlg_item_record(uint32_t g4)            /* the list's last record (Gauntlet IV's item box) */
{
    uint32_t a = g4;
    while (rd16(a + 8) != 0xFFFF) a += 8;
    return rd16(a + 2) == 0x000B ? a : 0;
}
static void dlg_build(void)
{
    uint32_t at = DLG_AT; unsigned m;
    for (m = 0; m < sizeof dlg_map / sizeof dlg_map[0]; m++) {
        uint32_t box_lines[24], box_n[24], item = dlg_map[m].item ? dlg_item_record(dlg_map[m].item > 1 ? (uint32_t)dlg_map[m].item : dlg_map[m].g4) : 0;   /* item > 1: whose item box */ int nb = 0, b;
        for (b = 0; dlg_map[m].text[b] && nb < 24; b++) {   /* the lines' pointer longs, then the strings */
            const char *t = dlg_map[m].text[b]; uint32_t ptrs = at; int n = 0;
            const char *q = t; while (q) { n++; q = strstr(q, " / "); if (q) q += 3; }
            at += 4u * (uint32_t)n;
            q = t;
            for (n = 0; q; n++) {
                const char *e = strstr(q, " / "); size_t len = e ? (size_t)(e - q) : strlen(q); size_t i;
                if (len == 5 && !strncmp(q, "@NAME", 5)) {   /* Gauntlet IV's own token: the hero's name (a0+$16F) */
                    wr32(ptrs + 4u * (uint32_t)n, 0xFEDCBA98u); q = e ? e + 3 : NULL; continue; }
                wr32(ptrs + 4u * (uint32_t)n, at);
                for (i = 0; i < len && i < 23; i++) wr8(at++, (uint8_t)q[i]);
                wr8(at++, 0); at = (at + 1) & ~1u;
                q = e ? e + 3 : NULL;
            }
            box_lines[nb] = ptrs; box_n[nb] = (uint32_t)n; nb++;
        }
        dlg_built[m] = at;
        for (b = 0; b < nb; b++) { wr16(at, (uint16_t)(box_n[b] - 1)); wr16(at + 2, dlg_map[m].pal); wr32(at + 4, box_lines[b]); at += 8; }
        if (item) { wr32(at, rd32(item)); wr32(at + 4, rd32(item + 4)); at += 8; }
        wr16(at, 0xFFFF); at += 2;
    }
    if (getenv("G4MODDEBUG")) fprintf(stderr, "GAUNTLET III dialogue: %u bytes at %06X\n", at - DLG_AT, DLG_AT);
    if (at > ENDING_AT) fprintf(stderr, "GAUNTLET III dialogue: %u bytes runs into the ending pages at %06X\n", at - DLG_AT, ENDING_AT);
}
static void (*orig_dlg_a)(M68K *), (*orig_dlg_b)(M68K *);
static void dlg_show(M68K *c, void (*orig)(M68K *))      /* 0x174E2 / 0x17588 (list at 4(sp)) */
{
    uint32_t list = rd32(c->a[7] + 4), key = list; unsigned m;
    if (mods_quest_nes() && nq_lab >= 0 && nq_lab < 4 && (list == 0x2ED18 || list == 0x2ED22 || list == 0x2ED2C || list == 0x2ED36))
        key = DLG_KEY_BOX + (uint32_t)nq_lab;            /* the coat-of-arms box (0x2E592[$FFE844]) -> that Labyrinth's key */
    if (list == 0x2E97C && (int16_t)rd16(0xFF0B60) > 0) key = DLG_K1_GROUP;   /* M1 with friends (G4's own solo/group test) */
    if (mods_quest_nes())
        for (m = 0; m < sizeof dlg_map / sizeof dlg_map[0]; m++) if (dlg_map[m].g4 == key) {
            if (!dlg_built[0]) dlg_build();
            if (getenv("G4MODDEBUG")) fprintf(stderr, "GAUNTLET III dialogue: list %06X -> ours\n", list);
            wr32(c->a[7] + 4, dlg_built[m]); orig(c); wr32(c->a[7] + 4, list);
            return;
        }
    orig(c);
}
/* in_talk_loop: a talk box (0x174E2 / 0x17588) is running: it loops on the
                                                           VBlank itself, so play_tick stops -- the ZOOM stays (user
                                                           2026-12-01: "zooms all the way back in when I talk to the merchant") */
static void dlg_a(M68K *c) { in_talk_loop++; dlg_show(c, orig_dlg_a); in_talk_loop--; }
static void dlg_say(M68K *c, uint32_t list)
{
    M68K save = *c; uint32_t sp = c->a[7];
    c->a[7] -= 2; wr16(c->a[7], 4); c->a[7] -= 2; wr16(c->a[7], 3); c->a[7] -= 2; wr16(c->a[7], 0x12C);
    c->a[7] -= 4; wr32(c->a[7], list);
    JSR(c, 0x002A4A, 0x017588);
    c->a[7] = sp; save.a[6] = c->a[6]; *c = save;
}
static void dlg_b(M68K *c) { in_talk_loop++; dlg_show(c, orig_dlg_b); in_talk_loop--; }

static void (*orig_text_hurry)(M68K *);
static void text_hurry(M68K *c)
{
    int p;
    orig_text_hurry(c);
    if (c->z || rd8(0xFFE866)) return;
    for (p = 0; p < 4; p++)
        if (~rd8(0xFF0040 + 0x2C4u * (uint32_t)p + 0x22) & 0x50) { c->z = 1; return; }
}

/* The Gauntlet II sound test (user 2026-11-25 / 2026-11-27): a fourth row on Gauntlet IV's own Sound Test
   screen (0x242CC; the Options list has no room for another item), "G II No. n" with the sound's name under
   it, numbered as the arcade's service-mode sound test: 1-73 effects (g2_sfx.bin), 74-213 narration
   (g2_speech.bin, phrase G2T_NARR[n - 74] -- the sound board's table, as matdisc.cpp). Names: the user's own
   listening (G2_SOUND_TEST.txt); effects have none except 58. Hero grunts are numbered per hero (user
   2026-12-04: the grunts go in the catalog only -- not played in the game). Same keys as Gauntlet IV's rows: up/down row,
   left/right number, A or C plays, B or Start returns. Shown only when g2_sfx.bin or g2_speech.bin is loaded. */
static const unsigned char G2T_NARR[140] = {
    1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 14, 15, 16, 17, 22, 24, 28, 29, 31,
    32, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 57, 58, 59, 60, 61, 62, 63, 64, 65,
    66, 67, 68, 69, 73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88,
    89, 90, 91, 92, 94, 97, 98, 100, 101, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111, 112,
    113, 115, 118, 120, 124, 126, 127, 128, 129, 130, 131, 132, 134, 135, 140, 141, 142, 143, 144, 145,
    146, 147, 148, 149, 150, 151, 152, 153, 154, 155, 156, 157, 160, 162, 158, 163, 164, 165, 166, 167,
    168, 169, 170, 171, 172, 173, 174, 175, 176, 177, 178, 179, 180, 181, 182, 183, 184, 185, 186, 188};
static const char *const G2T_NAME[140] = {
    "ONE", "TWO", "THREE", "FOUR", "FIVE", "SIX", "SEVEN", "EIGHT", "NINE", "TEN", "ZERO",
    "TRY AND FIND THE WAY OUT", "WELCOME TO THE TREASURE ROOM", "YOU HAVE FOUND MY TREASURE", "TRY THIS LEVEL NOW",
    "WELCOME!", "...NEEDS FOOD, BADLY", "...YOUR LIFE FORCE IS RUNNING OUT", "...ALL YOUR POWERS WILL BE LOST",
    "...IS ABOUT TO DIE", "LET'S SEE YOU GET OUT OF HERE", "...I'VE NOT SEEN SUCH BRAVERY",
    "...THAT WAS A HEROIC EFFORT", "SOMEONE SHOT THE FOOD", "THIEF STEALS FROM A PLAYER",
    "THIEF: YOU CAN'T CATCH ME", "MUGGER STEALS FROM A PLAYER", "MUGGER: YOU CAN'T CATCH ME", "ROBBER LAUGH 1",
    "ROBBER LAUGH 2", "ROBBER LAUGH 3", "WIZARD GRUNT 1", "WIZARD GRUNT 2", "WIZARD GRUNT 3", "WIZARD GRUNT 4",
    "WIZARD GRUNT 5", "WIZARD GRUNT 6", "WIZARD GRUNT 7", "WIZARD GRUNT 8", "WIZARD GRUNT 9", "WIZARD GRUNT 10", "WIZARD GRUNT 11",
    "WIZARD GRUNT 12", "WIZARD GRUNT 13", "ELF GRUNT 1", "ELF GRUNT 2", "ELF GRUNT 3", "ELF GRUNT 4", "ELF GRUNT 5", "ELF GRUNT 6",
    "ELF GRUNT 7", "ELF GRUNT 8", "ELF GRUNT 9", "ELF GRUNT 10", "ELF GRUNT 11", "WARRIOR GRUNT 1", "WARRIOR GRUNT 2",
    "WARRIOR GRUNT 3", "WARRIOR GRUNT 4", "WARRIOR GRUNT 5", "WARRIOR GRUNT 6", "WARRIOR GRUNT 7", "WARRIOR GRUNT 8",
    "VALKYRIE GRUNT 1", "VALKYRIE GRUNT 2", "YOU JUST SHOT THE POTION", "YOUR SHOTS NOW STUN OTHER PLAYERS",
    "...NOW HAS...", "...LIMITED INVISIBILITY", "...EXTRA ARMOR", "...EXTRA SPEED", "...EXTRA MAGIC POWER",
    "...EXTRA SHOT POWER", "...EXTRA SHOT SPEED", "...EXTRA FIGHT POWER", "WARRIOR GRUNT 9", "WARRIOR GRUNT 10",
    "WARRIOR GRUNT 11", "DON'T SHOOT YOUR FRIENDS ON THIS LEVEL", "YOUR SHOTS NOW HURT OTHER PLAYERS",
    "...SHOT THE FOOD", "FIND THE HIDDEN POTION", "...SHOT THE POTION!", "REMEMBER, DON'T SHOOT FOOD",
    "SHOTS DO NOT HURT OTHER PLAYERS, YET", "...HAS EATEN ALL THE FOOD, LATELY", "BETTER LUCK NEXT TIME",
    "BETTER HURRY!", "TIME'S RUNNING OUT!", "TIME'S ON MY SIDE.", "CAN YOU MAKE IT?", "JUST KIDDING!", "FOOLED YOU!",
    "LOOKS LIKE YOU LOSE", "DON'T SHOOT THE POTION!", "VALKYRIE GRUNT 3", "VALKYRIE GRUNT 4", "VALKYRIE GRUNT 5",
    "VALKYRIE GRUNT 6", "VALKYRIE GRUNT 7", "VALKYRIE GRUNT 8", "VALKYRIE GRUNT 9", "VALKYRIE GRUNT 10", "VALKYRIE GRUNT 11",
    "VALKYRIE GRUNT 12", "VALKYRIE GRUNT 13", "VALKYRIE GRUNT 14", "VALKYRIE GRUNT 15", "KILL THIEF TO RECOVER STOLEN ITEM",
    "SOME WALLS MAY BE DESTROYED", "TRAPS MAKE WALLS DISAPPEAR", "VALKYRIE DEATH CRY", "WIZARD DEATH CRY",
    "WARRIOR DEATH CRY", "ELF DEATH CRY", "RED WARRIOR", "RED VALKYRIE", "RED WIZARD", "RED ELF", "BLUE WARRIOR",
    "BLUE VALKYRIE", "BLUE WIZARD", "BLUE ELF", "YELLOW WARRIOR", "YELLOW VALKYRIE", "YELLOW WIZARD", "YELLOW ELF",
    "GREEN WARRIOR", "GREEN VALKYRIE", "GREEN WIZARD", "GREEN ELF", "SOME WALLS ARE INVISIBLE",
    "EXITS MAY MOVE AROUND", "...REFLECTIVE SHOTS", "...TEMPORARY TRANSPORTABILITY", "...TEMPORARY REPULSIVENESS",
    "...THIS TREASURE CHEST IS LOCKED", "...IS 'IT'", "...IS NOW 'IT'", "DRAGON (WAKES)"};
static void g2t_play(int n)
{
    if (n >= 74) {
        if (g2_voice) { audio_voice_stop(); g2_say(G2T_NARR[n - 74]); }
    } else if (g2_fxdata && n > 0 && n < g2_fxn) {           /* as g2_fx, but whatever game is chosen */
        const uint8_t *e = g2_fxdata + 8 + 8 * n;
        uint32_t off = (uint32_t)e[0] << 24 | (uint32_t)e[1] << 16 | (uint32_t)e[2] << 8 | e[3];
        uint32_t len = (uint32_t)e[4] << 24 | (uint32_t)e[5] << 16 | (uint32_t)e[6] << 8 | e[7];
        if (len && (long)off + 2L * len <= g2_fxsize) { audio_sfx_stop(); audio_sfx_play((const int16_t *)(g2_fxdata + off), len, (uint32_t)g2_fxrate); }
        if (getenv("G4VOICELOG")) fprintf(stderr, "sound test: effect %d (%u samples)\n", n, len);
    }
}
/* ONE LIST (user 2026-12-07: "combine the GI[V] and GII sound tests, labelling them appropriately"): every sound in
   five groups -- GIV VOICES (the game's PCM row, 0-136), GIV EFFECTS (SE, 0-69), GIV MUSIC (BGM, 0-20), GII EFFECTS
   (1-73) and GII VOICES (74-213; the arcade's service-mode numbers). Each shows its game + group, its own number and
   its name (Gauntlet IV's names from the ROM's own lists 0x381CC / 0x3856A / 0x38682, as 0x243F8 prints them).
   Left/right: the previous/next sound (on into the next group); up/down: the previous/next group; A or C plays;
   B or Start returns. The GII groups only when g2_sfx.bin / g2_speech.bin is loaded. */
enum { ST_G4PCM, ST_G4SE, ST_G4BGM, ST_G2FX, ST_G2VO, ST_GROUPS };
static const int st_lo[ST_GROUPS] = {0, 0, 0, 1, 74}, st_hi[ST_GROUPS] = {136, 69, 20, 73, 213};
static const char *const st_label[ST_GROUPS] = {"GIV VOICES", "GIV EFFECTS", "GIV MUSIC", "GII EFFECTS", "GII VOICES"};
static int st_group, st_num;
static int st_has(int g) { return g < ST_G2FX ? 1 : g == ST_G2FX ? g2_fxdata != NULL : g2_voice != NULL; }
static const char *g2fx_name(int n)                      /* the arcade's effects as traced (CLAUDE.md "IDENTIFIED") */
{
    static const char *const cls[4] = {"WARRIOR", "VALKYRIE", "WIZARD", "ELF"};
    static char b[40];
    if (n >= 9 && n <= 12) { snprintf(b, sizeof b, "%s: SPAWN", cls[n - 9]); return b; }   /* (user 2026-12-07: 10 = "the Valkyrie spawn sound") */
    if (n >= 14 && n <= 17) { snprintf(b, sizeof b, "EXIT: PLAYER %d", n - 13); return b; }
    if (n >= 20 && n <= 23) { snprintf(b, sizeof b, "%s: DEATH JINGLE", cls[n - 20]); return b; }
    if (n >= 24 && n <= 27) { snprintf(b, sizeof b, "HEARTBEAT: PLAYER %d", n - 23); return b; }
    if (n >= 34 && n <= 37) { snprintf(b, sizeof b, "%s: COIN", cls[n - 34]); return b; }   /* (user 2026-12-07: coin and spawn
                                                           were the wrong way round; per hero, order assumed W V Wz E) */
    if (n >= 69 && n <= 72) { static const char *const sh[4] = {"WARRIOR", "WIZARD", "VALKYRIE", "ELF"};
                              snprintf(b, sizeof b, "%s: SHOT", sh[n - 69]); return b; }
    switch (n) {
    case 13: return "FOOD";                 case 18: return "DOOR OPENS";        case 19: return "KEY";
    case 28: return "MESSAGE CHIME";        case 29: return "MAGIC POTION";      case 30: return "MONSTER HITS";
    case 31: return "GHOST HITS";           case 32: return "DEATH DRAINS / STUN TILE";
    case 40: return "TELEPORTER";           /* (user 2026-12-07, by ear: 40, 46, 61-64) */
    case 46: return "ELECTRIC FLOOR DAMAGE";
    case 61: return "TREASURE ROOM MUSIC: 1 PLAYER"; case 62: return "TREASURE ROOM MUSIC: 2 PLAYERS";
    case 63: return "TREASURE ROOM MUSIC: 3 PLAYERS"; case 64: return "TREASURE ROOM MUSIC: 4 PLAYERS";
    case 38: return "TREASURE";             case 39: return "WALLS BECOME EXITS"; case 41: return "THIEF APPEARS";
    case 42: return "CHEST OPENS";          case 43: return "MOVING WALLS";      case 44: return "SHOT REFLECTS";
    case 45: return "MUGGER APPEARS";       case 49: return "EXIT MOVES";        case 53: return "BECOMES IT";
    case 54: return "ACID";                 case 55: return "MONSTERS SLOWED";   case 56: return "SLOW WEARS OFF";
    case 58: return "DRAGON'S HEAD IS STRUCK"; case 59: return "TITLE TUNE";     case 66: return "MAZE START TUNE";
    case 67: return "CAN'T JOIN";           case 68: return "NO POTION";         case 73: return "LOBBER THROWS";
    }
    if (n <= 3 || (n >= 6 && n <= 8) || n == 33 || n == 47 || n == 57 || n == 60 || n == 65) return "SILENT";
    return "";
}
/* The hero sounds named by the user's matching of the two games (2026-12-07; sound_compare/hero_sounds uses the same
   names): the same name in GIV VOICES and GII VOICES is the same line. Sounds with no match keep their own names. */
static const struct { int group, num; const char *name; } st_hero_names[] = {
    {ST_G4PCM, 2, "WARRIOR: EAT 1"}, {ST_G2VO, 130, "WARRIOR: EAT 1"},
    {ST_G4PCM, 3, "WARRIOR: EAT 2"}, {ST_G2VO, 136, "WARRIOR: EAT 2"},
    {ST_G4PCM, 4, "WARRIOR: UGH!"}, {ST_G2VO, 129, "WARRIOR: UGH!"},
    {ST_G4PCM, 5, "WARRIOR: OH!"}, {ST_G2VO, 131, "WARRIOR: OH!"},
    {ST_G4PCM, 6, "WARRIOR: OOH!"}, {ST_G2VO, 132, "WARRIOR: OOH!"},
    {ST_G4PCM, 7, "WARRIOR: OOF!"}, {ST_G2VO, 133, "WARRIOR: OOF!"},
    {ST_G4PCM, 8, "WARRIOR: UH'HUH"}, {ST_G2VO, 134, "WARRIOR: UH'HUH"},
    {ST_G4PCM, 9, "WARRIOR: DEEP PAIN"}, {ST_G2VO, 135, "WARRIOR: DEEP PAIN"},
    {ST_G4PCM, 0, "WARRIOR: DEATH CRY"}, {ST_G2VO, 187, "WARRIOR: DEATH CRY"},
    {ST_G4PCM, 12, "VALKYRIE: EAT 1"}, {ST_G2VO, 138, "VALKYRIE: EAT 1"},
    {ST_G4PCM, 13, "VALKYRIE: EAT 2"}, {ST_G2VO, 169, "VALKYRIE: EAT 2"},
    {ST_G4PCM, 14, "VALKYRIE: OH!"}, {ST_G2VO, 137, "VALKYRIE: OH!"},
    {ST_G4PCM, 15, "VALKYRIE: OWW!"}, {ST_G2VO, 170, "VALKYRIE: OWW!"},
    {ST_G4PCM, 16, "VALKYRIE: OUCH!"}, {ST_G2VO, 171, "VALKYRIE: OUCH!"},
    {ST_G4PCM, 17, "VALKYRIE: UH!"}, {ST_G2VO, 172, "VALKYRIE: UH!"},
    {ST_G4PCM, 18, "VALKYRIE: OOH!"}, {ST_G2VO, 173, "VALKYRIE: OOH!"},
    {ST_G4PCM, 19, "VALKYRIE: OOH! HEAVIER"}, {ST_G2VO, 174, "VALKYRIE: OOH! HEAVIER"},
    {ST_G4PCM, 20, "VALKYRIE: OW!"}, {ST_G2VO, 175, "VALKYRIE: OW!"},
    {ST_G4PCM, 21, "VALKYRIE: YOWL!"}, {ST_G2VO, 176, "VALKYRIE: YOWL!"},
    {ST_G4PCM, 22, "VALKYRIE: AHH!"}, {ST_G2VO, 177, "VALKYRIE: AHH!"},
    {ST_G4PCM, 23, "VALKYRIE: OHHH!"}, {ST_G2VO, 178, "VALKYRIE: OHHH!"},
    {ST_G4PCM, 24, "VALKYRIE: OOOH!!"}, {ST_G2VO, 179, "VALKYRIE: OOOH!!"},
    {ST_G4PCM, 25, "VALKYRIE: AAHH!! DEEP PAIN"}, {ST_G2VO, 180, "VALKYRIE: AAHH!! DEEP PAIN"},
    {ST_G4PCM, 10, "VALKYRIE: DEATH CRY"}, {ST_G2VO, 185, "VALKYRIE: DEATH CRY"},
    {ST_G4PCM, 28, "WIZARD: EAT 1"}, {ST_G2VO, 105, "WIZARD: EAT 1"},
    {ST_G4PCM, 29, "WIZARD: EAT 2"}, {ST_G2VO, 113, "WIZARD: EAT 2"},
    {ST_G4PCM, 30, "WIZARD: UNGH!"}, {ST_G2VO, 106, "WIZARD: UNGH!"},
    {ST_G4PCM, 31, "WIZARD: UUMPH!"}, {ST_G2VO, 107, "WIZARD: UUMPH!"},
    {ST_G4PCM, 32, "WIZARD: UGH!"}, {ST_G2VO, 108, "WIZARD: UGH!"},
    {ST_G4PCM, 33, "WIZARD: OOH!"}, {ST_G2VO, 109, "WIZARD: OOH!"},
    {ST_G4PCM, 34, "WIZARD: OW!"}, {ST_G2VO, 110, "WIZARD: OW!"},
    {ST_G4PCM, 35, "WIZARD: AHH!"}, {ST_G2VO, 111, "WIZARD: AHH!"},
    {ST_G4PCM, 36, "WIZARD: SPEAKING PAIN 1"}, {ST_G2VO, 112, "WIZARD: SPEAKING PAIN 1"},
    {ST_G4PCM, 37, "WIZARD: SPEAKING PAIN 2"}, {ST_G2VO, 114, "WIZARD: SPEAKING PAIN 2"},
    {ST_G4PCM, 38, "WIZARD: SPEAKING PAIN 3"}, {ST_G2VO, 115, "WIZARD: SPEAKING PAIN 3"},
    {ST_G4PCM, 39, "WIZARD: SPEAKING PAIN 4"}, {ST_G2VO, 116, "WIZARD: SPEAKING PAIN 4"},
    {ST_G4PCM, 40, "WIZARD: UNGH! HEAVIER"}, {ST_G2VO, 117, "WIZARD: UNGH! HEAVIER"},
    {ST_G4PCM, 27, "WIZARD: DEATH CRY"}, {ST_G2VO, 186, "WIZARD: DEATH CRY"},
    {ST_G4PCM, 47, "ELF: EAT 1"}, {ST_G2VO, 118, "ELF: EAT 1"},
    {ST_G4PCM, 48, "ELF: EAT 2"}, {ST_G2VO, 119, "ELF: EAT 2"},
    {ST_G4PCM, 49, "ELF: AH! 1"}, {ST_G2VO, 120, "ELF: AH! 1"},
    {ST_G4PCM, 50, "ELF: OOH!"}, {ST_G2VO, 121, "ELF: OOH!"},
    {ST_G4PCM, 51, "ELF: OOH! HEAVIER"}, {ST_G2VO, 122, "ELF: OOH! HEAVIER"},
    {ST_G4PCM, 52, "ELF: AAH!"}, {ST_G2VO, 123, "ELF: AAH!"},
    {ST_G4PCM, 53, "ELF: AH! 2"}, {ST_G2VO, 124, "ELF: AH! 2"},
    {ST_G4PCM, 54, "ELF: OOF!"}, {ST_G2VO, 125, "ELF: OOF!"},
    {ST_G4PCM, 55, "ELF: OWW!"}, {ST_G2VO, 126, "ELF: OWW!"},
    {ST_G4PCM, 56, "ELF: YOWL!"}, {ST_G2VO, 127, "ELF: YOWL!"},
    {ST_G4PCM, 57, "ELF: DEEP PAIN"}, {ST_G2VO, 128, "ELF: DEEP PAIN"},
    {ST_G4PCM, 46, "ELF: DEATH CRY"}, {ST_G2VO, 188, "ELF: DEATH CRY"},
};
static void st_name(char *out, size_t sz)                /* the sound's name, as the game prints it */
{
    out[0] = 0;
    {   unsigned k;
        for (k = 0; k < sizeof st_hero_names / sizeof st_hero_names[0]; k++)
            if (st_hero_names[k].group == st_group && st_hero_names[k].num == st_num) { snprintf(out, sz, "%s", st_hero_names[k].name); return; } }
    if (st_group == ST_G4PCM) {                          /* a list of parts: word count-1, then word offsets */
        uint32_t rec = 0x0381CC + rd16(0x0381CC + 2u * (uint32_t)st_num); int k, n = rd16(rec) + 1;
        for (k = 0; k < n && k < 4; k++) {
            uint32_t a = rec + rd16(rec + 2 + 2u * (uint32_t)k); size_t l = strlen(out);
            if (l && l + 1 < sz) { out[l++] = ' '; out[l] = 0; }
            while (rd8(a) && l + 1 < sz) out[l++] = (char)rd8(a++);
            out[l] = 0;
        }
    } else if (st_group == ST_G4SE || st_group == ST_G4BGM) {
        uint32_t a = rd32((st_group == ST_G4SE ? 0x03856A : 0x038682) + 4u * (uint32_t)st_num); size_t l = 0;
        while (rd8(a) && l + 1 < sz) out[l++] = (char)rd8(a++);
        out[l] = 0;
    } else snprintf(out, sz, "%s", st_group == ST_G2VO ? G2T_NAME[st_num - 74] : g2fx_name(st_num));
}
static void st_put(int k, const char *t)                 /* a 23-column line into buffer k */
{
    int i; for (i = 0; i < 23; i++) wr8(g2t_line[k] + (uint32_t)i, (uint8_t)(*t ? *t++ : ' '));
    wr8(g2t_line[k] + 23, 0);
}
static void st_text(M68K *c, int k, int pal, int col, int row)
{
    SETW(c->d[1], pal); SETW(c->d[2], col); SETW(c->d[3], row); c->a[1] = g2t_line[k]; JSR(c, 0x0FD020, 0x01D0F2);
}
static void st_draw(M68K *c)
{
    char nm[80], ln[2][26]; int len, cut;
    st_name(nm, sizeof nm);
    len = (int)strlen(nm); cut = len;
    if (len > 23) { for (cut = 23; cut > 0 && nm[cut] != ' '; cut--) ; if (!cut) cut = 23; }
    snprintf(ln[0], sizeof ln[0], "%.*s", cut, nm);
    snprintf(ln[1], sizeof ln[1], "%s", cut < len ? nm + cut + (nm[cut] == ' ') : "");
    st_put(7, ""); st_text(c, 7, 2, 3, 13); st_text(c, 7, 2, 3, 19);   /* (the screen's own PCM / SE / BGM labels) */
    st_put(0, st_label[st_group]); st_text(c, 0, 1, 3, 7);
    st_put(1, "No."); st_text(c, 1, 2, 3, 9);
    c->d[0] = (uint32_t)st_num; SETW(c->d[1], 2); SETW(c->d[4], 3); SETW(c->d[2], 9); SETW(c->d[3], 9); JSR(c, 0x0FD020, 0x01CF70);
    st_put(2, ln[0]); st_text(c, 2, 1, 3, 11);
    st_put(3, ln[1]); st_text(c, 3, 1, 3, 12);
    st_put(4, "LEFT/RIGHT: SOUND"); st_text(c, 4, 2, 4, 15);
    st_put(5, "UP/DOWN: GROUP"); st_text(c, 5, 2, 4, 17);
    st_put(6, "A OR C: PLAY"); st_text(c, 6, 2, 4, 19);
}
static void st_step(int d)                               /* the next/previous sound, across the groups */
{
    int g = st_group, n = st_num + d, k;
    for (k = 0; k < 2 * ST_GROUPS; k++) {
        if (n > st_hi[g]) { g = (g + 1) % ST_GROUPS; n = st_lo[g]; }
        else if (n < st_lo[g]) { g = (g + ST_GROUPS - 1) % ST_GROUPS; n = st_hi[g]; }
        if (st_has(g)) break;
        n = d > 0 ? st_hi[g] + 1 : st_lo[g] - 1;
    }
    st_group = g; st_num = n;
}
static void st_group_step(int d)
{
    int g = st_group, k;
    for (k = 0; k < ST_GROUPS; k++) { g = (g + ST_GROUPS + d) % ST_GROUPS; if (st_has(g)) break; }
    st_group = g; st_num = st_lo[g];
}
static void (*orig_sound_test)(M68K *);
static void sound_test(M68K *c)                           /* 0x242CC, Gauntlet IV's Sound Test screen: the one list */
{
    M68K keep = *c; int redraw = 1;
    if (W(c->d[4])) { orig_sound_test(c); return; }
    if (getenv("G4G2TEST")) { int n = atoi(getenv("G4G2TEST")); st_group = n >= 74 ? ST_G2VO : ST_G2FX; st_num = n; }   /* test aid */
    if (getenv("G4STGROUP")) { st_group = atoi(getenv("G4STGROUP")) % ST_GROUPS; st_num = st_lo[st_group]; }   /* test aid */
    if (!st_has(st_group)) { st_group = ST_G4PCM; st_num = 0; }
    c->a[7] -= 4; wr32(c->a[7], rd8(0xFFE791) ? 0x03990E : 0x0396FA); JSR(c, 0x0FD020, 0x01CCFA); c->a[7] += 4;
    if (getenv("G4STDUMP")) {                            /* test aid (hero-sound extraction, user 2026-12-07): every GIV
                                                           voice (PCM) in turn, G4STDUMP frames apart, logged, for --wav */
        int k, f, gap = atoi(getenv("G4STDUMP")); if (gap < 30) gap = 180;
        for (k = st_lo[ST_G4PCM]; k <= st_hi[ST_G4PCM]; k++) {
            char nm[80]; st_group = ST_G4PCM; st_num = k; st_name(nm, sizeof nm);
            fprintf(stderr, "STDUMP f%ld pcm %d %s\n", cur_frame, k, nm);
            wr8(0xFFE82A, 0xFF); SETW(c->d[1], k); JSR(c, 0x0FD020, 0x01F5E8);
            for (f = 0; f < gap; f++) JSR(c, 0x0FD020, 0x020496);
        }
        fprintf(stderr, "STDUMP f%ld end\n", cur_frame);
    }
    for (;;) {
        int d0;
        if (redraw) { st_draw(c); redraw = 0; }
        JSR(c, 0x0FD020, 0x024792); d0 = (int)(c->d[0] & 0xFF);
        if (!(d0 & 0x01)) { st_group_step(-1); redraw = 1; }
        else if (!(d0 & 0x02)) { st_group_step(+1); redraw = 1; }
        else if (!(d0 & 0x04)) { st_step(-1); redraw = 1; }
        else if (!(d0 & 0x08)) { st_step(+1); redraw = 1; }
        else if (!(d0 & 0x80) || !(d0 & 0x20)) break;          /* Start or B: back to the Options */
        else if (~d0 & 0x50) {                                     /* A or C: play */
            static const uint32_t play[3] = {0x01F5E8, 0x01F616, 0x01F664};
            if (st_group >= ST_G2FX) g2t_play(st_num);
            else {                                                 /* (Gauntlet IV's own: no Gauntlet II swaps) */
                int g2 = level_set_g2, g3 = level_set_g3, mx = level_mix;
                level_set_g2 = level_set_g3 = level_mix = 0;
                wr8(0xFFE82A, 0xFF); SETW(c->d[1], st_num); JSR(c, 0x0FD020, play[st_group]);
                level_set_g2 = g2; level_set_g3 = g3; level_mix = mx;
            }
            if (getenv("G4VOICELOG")) fprintf(stderr, "sound test: %s %d\n", st_label[st_group], st_num);
        }
        JSR(c, 0x0FD020, 0x020496);                                /* a frame */
    }
    audio_voice_stop(); audio_sfx_stop();
    JSR(c, 0x0FD020, 0x01F694);
    SETW(c->d[1], 0x32); JSR(c, 0x0FD020, 0x01F616);
    c->a[7] -= 4; wr32(c->a[7], rd8(0xFFE791) ? 0x039852 : 0x03963E); JSR(c, 0x0FD020, 0x01CCFA); c->a[7] += 4;
    keep.a[7] = c->a[7]; *c = keep;
}


/* ------------------------------------------------------------------ CPU OPPONENT (user 2026-12-14: "start with one Normal CPU
   in Battle"; later maybe a Horde Mode). Battle needs two controllers (0x238CA counts hero records with +$D4, the pad type the
   game sets when it finds a pad -- 0x247E2): played offline with one, the CPU becomes player 2. g4host makes port 2 "plugged
   in" and feeds it the CPU's buttons (mods_cpu_buttons, read once a frame before the game reads its pads), so the game runs
   the CPU's hero exactly as a person's. Its choices use only game state and its own counter-based dice (no host time). */
static uint32_t cpu_dice = 0x2545F491u;
static int cpu_rnd(int n) { cpu_dice = cpu_dice * 1103515245u + 12345u; return (int)((cpu_dice >> 16) % (uint32_t)n); }
static uint32_t port_rec(int port)                       /* the hero record a controller port plays: $FFEAFC[port] (Battle's hero
                                                           choice moves a port onto another record -- user 2026-12-16: a P1 Elf
                                                           left the CPU waiting for the Warrior's record to join) */
{
    uint32_t r = rd32(0xFFEAFC + 4u * (uint32_t)(port & 3));
    if (r >= 0xFF0040 && r < 0xFF0040 + 4 * 0x2C4u && (r - 0xFF0040) % 0x2C4u == 0) return r;
    return 0xFF0040 + 0x2C4u * (uint32_t)(port & 3);
}
static int cpu_seats_n(void)                             /* CPUs that fit: the count, at most the seats people leave */
{
    int mx = 4 - host_human_seats();
    return cpu_count < mx ? cpu_count : mx < 1 ? 1 : mx;
}
static int cpu_pick[4];                                  /* the select screen: down presses still to make (-1 = not chosen yet) */
static void cpu_assign(void)                             /* the CPUs take the seats after the people's */
{
    int h = host_human_seats(), k;
    cpu_mask = 0;
    for (k = h; k < 4 && k < h + cpu_seats_n(); k++) cpu_mask |= 1u << k;
    for (k = 0; k < 4; k++) cpu_pick[k] = -1;
    wr16(0xFFE95C, (uint16_t)(h + cpu_seats_n() < 2 ? 2 : h + cpu_seats_n() > 4 ? 4 : h + cpu_seats_n()));   /* "How many players?"
                                                           (0x239F4) starts at people + CPUs: Battle places only that many */
}
unsigned mods_cpu_seats(void) { return cpu_on && mods_enabled && !mods_online ? cpu_mask : 0; }
static int cpu_count_pads(void)
{
    int k, n = 0;
    for (k = 0; k < 4; k++) if (rd16(0xFF0040 + 0x2C4u * (uint32_t)k + 0xD4)) n++;
    return n;
}
static void (*orig_battle_screen)(M68K *);
static void (*orig_battle_round)(M68K *);
static void battle_match(void);
static void battle_round(M68K *c)                        /* 0x3166 (from 0x2FBC): a Battle round is scored -- +$10C = 2 for a hero
                                                           who is still standing (0 out, 1 ring out), $FFE964 = how many */
{
    int p;
    orig_battle_round(c);
    if (!mods_enabled || rd16(0xFFE838) != 2 || horde_on) return;   /* (online too, user 2026-12-15: shop_award pays only this computer's own seat -- no game state changes) */
    if (getenv("G4CPULOG")) fprintf(stderr, "f%ld battle: round %d of %d scored, %d standing\n", cur_frame, (int16_t)rd16(0xFFE95A),
                                    (int16_t)rd16(0xFFE958), (int16_t)rd16(0xFFE964));
    if ((int16_t)rd16(0xFFE964) != 1) { battle_match(); return; }
    for (p = 0; p < 4; p++) {                            /* the sole survivor wins the round: 100K against a person; against the
                                                           CPU 25K / 50K / 100K by its difficulty (it earns nothing itself) */
        uint32_t pl = port_rec(p);                       /* (p = the seat; its hero's record) */
        if (!rd16(pl + 0xD0) || !rd8(pl + 0x11F) || rd16(pl + 0x10C) != 2) continue;
        if (cpu_on && (cpu_mask >> p & 1)) continue;
        {   long long pay = cpu_on ? (cpu_level == 0 ? 25000 : cpu_level == 1 ? 50000 : 100000) : 100000;
            shop_award(p, pay, cpu_on ? "battle round vs CPU" : "battle round");
            snprintf(banner, sizeof banner, "PLAYER %d WINS: +%lldK POINTS", p + 1, pay / 1000); banner_until = cur_frame + 240; }
    }
    battle_match();
}
static void battle_match(void)                           /* (from battle_round, every scored round) the last round of the match
                                                           ($FFE95A rounds played >= $FFE958, as 0x2FE4's d5): the highest
                                                           total score $FE -- what the final RESULT screen ranks by, 0x33A0 --
                                                           wins the match (user 2026-12-14): 250K against people, 50K / 100K /
                                                           200K against the Easy / Medium / Hard CPU; a tie at the top pays each */
{
    int p; int32_t best = -1;
    if ((int16_t)rd16(0xFFE95A) < (int16_t)rd16(0xFFE958)) return;
    for (p = 0; p < 4; p++) { uint32_t pl = port_rec(p);
        if (rd16(pl + 0xD0) && rd8(pl + 0x11F) && (int32_t)rd32(pl + 0xFE) > best) best = (int32_t)rd32(pl + 0xFE); }
    for (p = 0; p < 4; p++) { uint32_t pl = port_rec(p);
        long long pay = cpu_on ? (cpu_level == 0 ? 50000 : cpu_level == 1 ? 100000 : 200000) : 250000;
        if (!rd16(pl + 0xD0) || !rd8(pl + 0x11F) || (int32_t)rd32(pl + 0xFE) != best || (cpu_on && (cpu_mask >> p & 1))) continue;
        shop_award(p, pay, "battle match");
        snprintf(banner, sizeof banner, "PLAYER %d WINS MATCH: +%lldK", p + 1, pay / 1000); banner_until = cur_frame + 300; }
}
static void (*orig_battle_opts)(M68K *);
static jmp_buf horde_jb; static int horde_armed;
static void battle_opts(M68K *c)                         /* 0x23F52 (the shared Options screen); from Battle's menu lines 4-5 */
{
    if (mods_enabled && rd32(c->a[7]) == 0x02393Cu) {
        int ch = (int16_t)rd16(0xFFE966);                /* (the menu's choice, kept by 0x2392A) */
        if (ch == 3 && horde_armed) longjmp(horde_jb, 1);   /* HORDE MODE: out of the BATTLE screen (battle_screen) */
        if (ch == 4 && cpu_on) { cpu_level = (cpu_level + 1) % 3; return; }   /* (the CPU line: next difficulty, the menu comes back) */
        if (ch == 5 && cpu_on) {                         /* (the CPUs line: one more, back to 1 past the empty seats) */
            int mx = 4 - host_human_seats();
            cpu_count = cpu_seats_n() >= mx ? 1 : cpu_seats_n() + 1;
            cpu_assign(); return;
        }
    }
    orig_battle_opts(c);
}

static void battle_screen(M68K *c)                       /* 0x238CA: BATTLE (Normal / Equal / Password) */
{
    int k;
    cpu_on = 0; cpu_mask = 0;
    horde_unforce();
    if (mods_enabled) join_marks_clear();
    if (mods_enabled && !mods_online && !getenv("G4NOCPU") && host_human_seats() < 4) {
        cpu_on = 1;                                      /* (g4host plugs the CPU pads in; the game needs a few frames to find them) */
        if (getenv("G4CPULEVEL")) cpu_level = atoi(getenv("G4CPULEVEL")) % 3;   /* (test aid: 0 EASY, 1 MEDIUM, 2 HARD) */
        if (getenv("G4CPUS")) cpu_count = atoi(getenv("G4CPUS")) < 1 ? 1 : atoi(getenv("G4CPUS")) > 3 ? 3 : atoi(getenv("G4CPUS"));   /* (test aid: 1-3) */
        cpu_assign();
        for (k = 0; k < 20 && cpu_count_pads() < 2; k++) { M68K s2 = *c; JSR(c, 0x0FD020, 0x020496); s2.a[7] = c->a[7]; s2.a[6] = c->a[6]; *c = s2; }
        if (getenv("G4CPULOG")) fprintf(stderr, "f%ld battle: CPU seats %X (%d people; %d pads after %d frames)\n", cur_frame, cpu_mask, host_human_seats(), cpu_count_pads(), k);
    }
    {   M68K in = *c; uint16_t box = rd16(0x039796 + 20); jmp_buf keep; int was = horde_armed;
        memcpy(keep, horde_jb, sizeof keep);
        if (mods_enabled) wr16(0x039796 + 20, (uint16_t)(0x0B + (cpu_on ? 6 : 4) + 1));   /* (the box: a line taller
                                                           with the CPU line -- ROM image, put back below) */
        if (setjmp(horde_jb)) {                          /* HORDE MODE chosen: an Arcade game (co-op, monsters) in a Battle arena */
            uint32_t a6 = c->a[6]; uint16_t d1;
            *c = in; c->a[6] = a6;
            wr16(0x039796 + 20, box); horde_armed = was; memcpy(horde_jb, keep, sizeof keep);
            cpu_on = 0; horde_on = 1; horde_rec = 0;
            level_set_g2 = level_set_g3 = level_mix = level_my = 0;
            horde_seed = (uint32_t)rd16(0xFFE7E4) * 2654435761u + rd16(0xFFE7E8);   /* (game state only: online, every copy
                                                           must make the same waves -- lockstep) */
            horde_clock = 0;
            memset(battle_pts, 0, sizeof battle_pts); horde_over = 0;
            horde_arena = getenv("G4HORDEARENA") ? atoi(getenv("G4HORDEARENA")) % 13 : horde_rnd(13);   /* (test aid: that arena 0-12) */
            wr16(0xFFE838, 0);                           /* Arcade, with the Arcade screen's settings (0x237AA-0x237F0) */
            wr16(0xFFE77C, rd16(0xFFE786)); wr16(0xFFE774, rd16(0xFFE788));
            wr8(0xFFE78F, rd8(0xFFE78A)); wr8(0xFFE790, rd8(0xFFE78B));
            d1 = rd16(0xFFE784); wr16(0xFFE776, d1); wr32(0xFFE778, rd32(0x02667E + 4u * d1));
            {   M68K s2 = *c; JSR(c, 0x0FD020, 0x01F6D0); JSR(c, 0x0FD020, 0x01CE30); s2.a[7] = c->a[7]; s2.a[6] = c->a[6]; *c = s2; }
            fprintf(stderr, "f%ld HORDE MODE: arena %d (best wave %d)\n", cur_frame, horde_arena, horde_best);
            c->z = 1;                                    /* (played: the game follows) */
            return;
        }
        horde_armed = 1;
        orig_battle_screen(c);
        horde_armed = was; memcpy(horde_jb, keep, sizeof keep);
        wr16(0x039796 + 20, box);
    }
    if (!c->z) cpu_on = 0, cpu_mask = 0;                 /* (Z clear: backed out, no game -- set: the game follows) */
}
int mods_cpu_active(void) { return cpu_on && mods_enabled && !mods_online; }

/* the arena, as the CPU sees it */
static int cpu_walk_ok(int cell)                         /* a cell the CPU may walk on */
{
    int v = rd8(0xFFE246 + (uint32_t)(cell & 1023));
    if (rd32(0xFFC246 + 4u * (uint32_t)(cell & 1023)) & 0x80000000u) return 1;   /* (a hero: still ground) */
    return v == 0 || (v >= 0x01 && v <= 0x03) || v == 0x13 || (v >= 0x15 && v <= 0x2F && v != 0x1A);   /* (0x13: transporters) */
}
static int cpu_breakable(int cell)                       /* shot away (Battle's start boxes 0x0E, blocks 0x10) */
{
    int v = rd8(0xFFE246 + (uint32_t)(cell & 1023));
    return v == 0x0E || v == 0x10;
}
static int cpu_shot_ok(int cell)                         /* a shot flies over it */
{
    int v = rd8(0xFFE246 + (uint32_t)(cell & 1023));
    return !(v >= 0x07 && v <= 0x12);                    /* (doors, walls, blocks stop it) */
}
static const int cpu_dx[8] = {0, 1, 1, 1, 0, -1, -1, -1}, cpu_dy[8] = {-1, -1, 0, 1, 1, 1, 0, -1};
static int cpu_line(int fx, int fy, int tx, int ty, int *dir)   /* in one of the 8 shot lines, clear: 1 (+ the direction) */
{
    int dx = tx - fx, dy = ty - fy, ax = abs(dx), ay = abs(dy), k, sx, sy, n, cx, cy;
    static const int tol[3] = {3, 6, 8}, dtol[3] = {4, 8, 12};   /* (how well lined up it must be: EASY / MEDIUM / HARD) */
    int t1 = tol[cpu_level], t2 = dtol[cpu_level];
    if (ay <= t1) { sx = dx > 0 ? 1 : -1; sy = 0; n = ax; }
    else if (ax <= t1) { sx = 0; sy = dy > 0 ? 1 : -1; n = ay; }
    else if (abs(ax - ay) <= t2) { sx = dx > 0 ? 1 : -1; sy = dy > 0 ? 1 : -1; n = ax; }
    else return 0;
    for (k = 0; k < 8; k++) if (cpu_dx[k] == sx && cpu_dy[k] == sy) *dir = k;
    for (k = 8; k < n; k += 8) {                         /* (every half cell along the way) */
        cx = ((fx + 8 + sx * k) >> 4) & 31; cy = ((fy + 8 + sy * k) >> 4) & 31;
        if (!cpu_shot_ok(cy * 32 + cx)) return 0;
    }
    return 1;
}
static int cpu_seat = 1;                                 /* the CPU thinking now */
static int cpu_face_s[4] = {4, 4, 4, 4};                 /* the way each CPU's hero faces (its last move; down at the start) */
#define cpu_face cpu_face_s[cpu_seat]
static struct { int burst, rest, dodge, dodge_dir, magic_wait; uint8_t keep; } cpu_st[4];
static uint8_t cpu_aim(int dir, int fire_bit);
static uint8_t cpu_moved(uint8_t b);
static uint8_t cpu_dir_bits(int k) { return (uint8_t)((cpu_dy[k] < 0 ? 1 : 0) | (cpu_dy[k] > 0 ? 2 : 0) | (cpu_dx[k] < 0 ? 4 : 0) | (cpu_dx[k] > 0 ? 8 : 0)); }

/* Normal: thinks every 4 frames (a reaction time), fires in bursts, sidesteps shots coming at it, drinks a potion when low
   and close. Button bits as g4host's held[]: 1 up 2 down 4 left 8 right 16 A 32 B 64 C 128 Start. */
static uint8_t cpu_think(void)
{
    uint32_t me = port_rec(cpu_seat), op = 0, o;
    int k, mx, my, ox = 0, oy = 0, best = 1 << 30, dir, fire_bit = getenv("G4CPUFIRE") && getenv("G4CPUFIRE")[0] == 'a' ? 16 : 32;   /* (B fires) */
    int &burst = cpu_st[cpu_seat].burst, &rest = cpu_st[cpu_seat].rest, &dodge = cpu_st[cpu_seat].dodge,
        &dodge_dir = cpu_st[cpu_seat].dodge_dir, &magic_wait = cpu_st[cpu_seat].magic_wait;
    uint8_t &keep = cpu_st[cpu_seat].keep;
    if (!rd16(me + 0xD0) || !rd16(me + 0xB8)) return 0;
    mx = (int16_t)rd16(me + 2); my = (int16_t)rd16(me + 4);
    for (k = 0; k < 4; k++) {                            /* the nearest living opponent */
        o = 0xFF0040 + 0x2C4u * (uint32_t)k;
        if (o == me || !rd16(o + 0xD0) || !rd16(o + 0xB8)) continue;
        int x = (int16_t)rd16(o + 2), y = (int16_t)rd16(o + 4), d = abs(x - mx) + abs(y - my);
        if (d < best) { best = d; op = o; ox = x; oy = y; }
    }
    if (!op) return 0;
    if (cur_frame % (cpu_level == 0 ? 8 : cpu_level == 1 ? 4 : 2)) return keep;   /* (reaction time: 8 / 4 / 2 frames) */
    /* a shot coming at it: step aside (the opponent's shot +$69 active, its position +$6C/+$6E in 1/64 pixels) */
    if (dodge > 0) { dodge--; return keep = cpu_moved(cpu_dir_bits(dodge_dir)); }
    if (g4_mem[op + 0x69] && (cpu_level == 0 ? !cpu_rnd(4) : cpu_level == 1 ? cpu_rnd(4) != 0 : cpu_rnd(16) != 0)) {   /* (1/4, 3/4, 15/16) */
        int sx = rd16(op + 0x6C) >> 6, sy = rd16(op + 0x6E) >> 6, d2;
        if (abs(sx - (mx + 8)) + abs(sy - (my + 8)) < 56 && cpu_line(sx - 8, sy - 8, mx, my, &d2)) {
            int a = (d2 + 2) & 7, b = (d2 + 6) & 7, ca, cb;   /* (across its line: whichever side is open) */
            ca = cpu_walk_ok((((my + 8) >> 4) + cpu_dy[a]) * 32 + (((mx + 8) >> 4) + cpu_dx[a]));
            cb = cpu_walk_ok((((my + 8) >> 4) + cpu_dy[b]) * 32 + (((mx + 8) >> 4) + cpu_dx[b]));
            if (ca || cb) { dodge_dir = ca && (!cb || cpu_rnd(2)) ? a : b; dodge = 3; return keep = cpu_moved(cpu_dir_bits(dodge_dir)); }
        }
    }
    /* low and close: magic */
    if (magic_wait) magic_wait--;
    if (cpu_level && !magic_wait && rd16(me + 0xCE)
        && ((rd16(me + 0xB8) < 150 && best < 64) || (cpu_level == 2 && best < 48 && rd16(me + 0xCE) >= 2))) { magic_wait = 30; return keep = 64; }   /* (EASY: never;
                                                           HARD also up close with potions to spare) */
    /* lined up: fire (bursts of ~5 thinks, then a short rest) */
    if (cpu_line(mx, my, ox, oy, &dir)) {
        static const int bmin[3] = {2, 5, 8}, rmin[3] = {3, 1, 0}, rr[3] = {3, 3, 2};   /* (bursts 2-3 / 5-7 / 8-10, rests 3-5 / 1-3 / 0-1) */
        if (rest > 0) { rest--; return keep = 0; }
        if (++burst > bmin[cpu_level] + cpu_rnd(3)) { burst = 0; rest = rmin[cpu_level] + cpu_rnd(rr[cpu_level]); }
        return keep = cpu_aim(dir, fire_bit);
    }
    burst = 0;
    /* otherwise: walk to the nearest cell lined up with the opponent (breadth first over the arena) */
    {
        static int16_t from[1024]; static int q[1024];
        int h = 0, t = 0, start = (((my + 8) >> 4) & 31) * 32 + (((mx + 8) >> 4) & 31), goal = -1, c2, n, step;
        for (k = 0; k < 1024; k++) from[k] = -1;
        from[start] = (int16_t)start; q[t++] = start;
        int want_food = cpu_level == 2 && rd16(me + 0xB8) < 300;   /* (HARD, hurt: the nearest food first) */
        while (h < t && goal < 0) {
            c2 = q[h++];
            if (want_food && c2 != start && (rd8(0xFFE246 + (uint32_t)c2) == 0x22 || rd8(0xFFE246 + (uint32_t)c2) == 0x25)) { goal = c2; break; }
            if (cpu_breakable(c2)) {                     /* (a breakable cell: shot first, the way goes on beyond it) */
                for (k = 0; k < 8; k += 2) {
                    n = (((c2 >> 5) + cpu_dy[k]) & 31) * 32 + (((c2 & 31) + cpu_dx[k]) & 31);
                    if (from[n] >= 0 || !(cpu_walk_ok(n) || cpu_breakable(n))) continue;
                    from[n] = (int16_t)c2; q[t++] = n;
                }
                continue;
            }
            if (c2 != start && rd8(0xFFE246 + (uint32_t)c2) == 0x13) {   /* (a transporter: on to the nearest other one's sides,
                                                           as Gauntlet 4's 0x6D92 picks; the CPU plans again where it lands) */
                int e, bd = 99, be = -1;
                for (e = 32; e < 1024; e++) if (e != c2 && rd8(0xFFE246 + (uint32_t)e) == 0x13) {
                    int d3 = abs((e & 31) - (c2 & 31)) > abs((e >> 5) - (c2 >> 5)) ? abs((e & 31) - (c2 & 31)) : abs((e >> 5) - (c2 >> 5));
                    if (d3 < bd) { bd = d3; be = e; }
                }
                if (be >= 0) for (k = 0; k < 8; k += 2) {
                    n = (((be >> 5) + cpu_dy[k]) & 31) * 32 + (((be & 31) + cpu_dx[k]) & 31);
                    if (from[n] >= 0 || !cpu_walk_ok(n) || rd8(0xFFE246 + (uint32_t)n) == 0x13) continue;
                    from[n] = (int16_t)c2; q[t++] = n;
                }
                continue;
            }
            if (c2 != start) {
                int cx = (c2 & 31) * 16, cy = (c2 >> 5) * 16, dd = abs(cx - ox) + abs(cy - oy);
                if (dd >= 32 && cpu_line(cx, cy, ox, oy, &dir)) { goal = c2; break; }
            }
            for (k = 0; k < 8; k += 2) {                 /* (up, right, down, left) */
                n = (((c2 >> 5) + cpu_dy[k]) & 31) * 32 + (((c2 & 31) + cpu_dx[k]) & 31);
                if (from[n] >= 0 || !(cpu_walk_ok(n) || cpu_breakable(n))) continue;
                from[n] = (int16_t)c2; q[t++] = n;
            }
        }
        if (goal < 0) {                                  /* (none: toward the opponent's cell) */
            int oc = (((oy + 8) >> 4) & 31) * 32 + (((ox + 8) >> 4) & 31);
            if (from[oc] >= 0) goal = oc;
        }
        if (goal < 0 || goal == start) return keep = 0;
        for (step = goal; from[step] != start; step = from[step]) ;
        if (cpu_breakable(step)) {                       /* the way is a breakable wall: square in front of it, face it, shoot */
            int sx = (step & 31) - (start & 31), sy = (step >> 5) - (start >> 5), b = 0;
            for (k = 0; k < 8; k++) if (cpu_dx[k] == sx && cpu_dy[k] == sy) dir = k;
            if (sx && abs(my - (start >> 5) * 16) > 1) b = my > (start >> 5) * 16 ? 1 : 2;   /* (on its row first) */
            if (sy && abs(mx - (start & 31) * 16) > 1) b = mx > (start & 31) * 16 ? 4 : 8;   /* (on its column) */
            if (b) return keep = cpu_moved(b);
            return keep = cpu_aim(dir, fire_bit);
        }
        {   int tx = (step & 31) * 16, ty = (step >> 5) * 16, b = 0;
            if (ty < my - 1) b |= 1; else if (ty > my + 1) b |= 2;
            if (tx < mx - 1) b |= 4; else if (tx > mx + 1) b |= 8;
            if ((b & 3) && (b & 12)) b &= abs(ty - my) > abs(tx - mx) ? 3 : 12;   /* (one axis at a time: no corner snags) */
            return keep = cpu_moved((uint8_t)b);
        }
    }
}
static uint8_t cpu_aim(int dir, int fire_bit)            /* fire that way -- turning first: with fire held, Gauntlet 4 keeps
                                                           the hero's facing (user test 2026-12-14: shots went the old way,
                                                           bounced off the wall in front and hit the CPU) */
{
    if (cpu_face != dir) { cpu_face = dir; return cpu_dir_bits(dir); }
    return (uint8_t)(fire_bit | cpu_dir_bits(dir));
}
static uint8_t cpu_moved(uint8_t b)                      /* (a move: the hero now faces that way) */
{
    int k, dx = (b & 8) ? 1 : (b & 4) ? -1 : 0, dy = (b & 2) ? 1 : (b & 1) ? -1 : 0;
    if (dx || dy) for (k = 0; k < 8; k++) if (cpu_dx[k] == dx && cpu_dy[k] == dy) cpu_face = k;
    return b;
}
uint8_t mods_cpu_buttons(int seat)
{
    uint32_t me = port_rec(seat), p1 = port_rec(0);
    uint8_t b = 0;
    if (!mods_cpu_active() || rd16(0xFFE838) != 2 || !(cpu_mask >> seat & 1)) return 0;
    cpu_seat = seat & 3;
    if (seat == __builtin_ctz(cpu_mask) && hero_frame < cur_frame - 10) {   /* the select screen: once player 1 and every CPU are in,
                                                           a seat nobody takes for 5 s stops holding the battle up -- "How many
                                                           players?" ($FFE95C) drops to those in (user 2026-12-16: stuck waiting
                                                           for a player 2 who wasn't there) */
        static int wait; int k, in = 0, cpus_in = 1;
        for (k = 0; k < 4; k++) if (rd16(port_rec(k) + 0xD0)) in++; else if (cpu_mask >> k & 1) cpus_in = 0;
        if (rd16(p1 + 0xD0) && cpus_in && in >= 2 && in < (int16_t)rd16(0xFFE95C)) {
            if (++wait > 300) { wr16(0xFFE95C, (uint16_t)in); wait = 0; if (getenv("G4CPULOG")) fprintf(stderr, "f%ld battle: %d players in, not waiting\n", cur_frame, in); }
        } else wait = 0;
    }
    if (hero_frame < cur_frame - 30) cpu_face = 4;       /* (between rounds: a new round starts facing down) */
    if (!rd16(me + 0xD0)) {                              /* not in yet, once player 1 is (the hero select): a random hero (down
                                                           0-3 times, user 2026-12-16), then Start */
        int ph = (int)((cur_frame + 12 - 4 * seat) % 12);  /* (each CPU on its own frames: Start pressed by two at once left
                                                           one of them out of the arena) */
        if (rd16(p1 + 0xD0) && hero_frame < cur_frame - 10 && ph < 2) {   /* (all CPUs in the same stretch: the game starts
                                                           the battle a short while after player 1 is in) */
            if (cpu_pick[seat] < 0) cpu_pick[seat] = (cpu_rnd(4) + rd16(0xFFE7E4)) & 3;
            if (cpu_pick[seat] > 0) { if (ph == 1) cpu_pick[seat]--; b = 2; }   /* (down) */
            else b = 128;
        }
    } else if (hero_frame >= cur_frame - 2 && !rd16(0xFFE7EA) && !in_pause_loop) b = cpu_think();
    if (getenv("G4CPUMAP") && cur_frame == atol(getenv("G4CPUMAP"))) {   /* test aid: the arena's codes */
        int x, y; for (y = 0; y < 32; y++) { for (x = 0; x < 32; x++) fprintf(stderr, "%02X", rd8(0xFFE246 + (uint32_t)(y * 32 + x))); fprintf(stderr, "\n"); }
    }
    if (getenv("G4CPUHP")) {                             /* test aid: every change of the CPU's health, with its buttons */
        static int last_hp = -1; int hp = rd16(me + 0xB8);
        if (hp != last_hp) fprintf(stderr, "f%ld cpu hp %d -> %d, buttons %02X, at %d,%d, my shot %d at %d,%d\n", cur_frame, last_hp, hp, b,
            (int16_t)rd16(me + 2), (int16_t)rd16(me + 4), g4_mem[me + 0x69], rd16(me + 0x6C) >> 6, rd16(me + 0x6E) >> 6);
        last_hp = hp;
    }
    if (getenv("G4CPULOG") && cur_frame % 20 == 0) {
        fprintf(stderr, "f%ld cpu%d: buttons %02X (play %ld hint %d D0 %d/%d) me %d,%d hp %d shot %d | p1 %d,%d hp %d shot %d\n", cur_frame, seat + 1, b, cur_frame - hero_frame, rd16(0xFFE7EA), rd16(me + 0xD0), rd16(p1 + 0xD0),
            (int16_t)rd16(me + 2), (int16_t)rd16(me + 4), rd16(me + 0xB8), g4_mem[me + 0x69],
            (int16_t)rd16(p1 + 2), (int16_t)rd16(p1 + 4), rd16(p1 + 0xB8), g4_mem[p1 + 0x69]);
    }
    return b;
}

int mods_override(uint32_t addr, void (**fn)(M68K *))
{

    if (!mods_enabled) return 0;
    {
        unsigned i;
        for (i = 0; i < 6; i++)
            if (addr == pickup_fn[i]) {
                if (*fn != pickup_wrap[i]) { orig_pickup_fn[i] = *fn; *fn = pickup_wrap[i]; }
                return 1;
            }
        for (i = 0; i < N_MONSTER_FN; i++)
            if (addr == monster_fn[i]) {
                if (*fn != monster_wrap[i]) {
                    orig_monster_fn[i] = *fn; *fn = monster_wrap[i];
                    if (addr == 0x00F41C) { orig_thief_setup = orig_monster_fn[i]; orig_monster_fn[i] = thief_setup; }   /* the
                                                                  thief's set-up: the mugger choice too */
                    if (addr == 0x00AA82) { orig_generator = orig_monster_fn[i]; orig_monster_fn[i] = generator; }   /* the
                                                                  generators: the ZOOM count fix too (this loop took
                                                                  0xAA82 first, so the switch's case never ran -- zoomed,
                                                                  crowded mazes stopped spawning; user 2026-12-01 G1 93) */
                }
                return 1;
            }
    }
    switch (addr) {
    case FN_LEVEL_CHANGE: *fn = level_change; return 1;
    case FN_LEVEL_DRAW:   *fn = level_draw; return 1;
    case FN_ULT_CHANGE:   *fn = ult_change; return 1;
    case FN_ULT_DRAW:     *fn = ult_draw; return 1;
    case FN_G3MUS_CHANGE: *fn = g3mus_change; return 1;
    case FN_G3MUS_DRAW:   *fn = g3mus_draw; return 1;
    case FN_HERO_TEST:    *fn = hero_test; return 1;
    case FN_SCREEN_TEST:  *fn = screen_test_item; return 1;
    case FN_STATS:        *fn = stats_item; return 1;
    case FN_RESET_CHANGE: *fn = reset_hs_change; return 1;
    case FN_RESET_CHANGE2: *fn = reset_opt_change; return 1;
    case FN_RESET_DRAW:   *fn = reset_hs_draw; return 1;
    case FN_RESET_DRAW2:  *fn = reset_opt_draw; return 1;
    case 0x0133DA:        if (*fn != pad_read) { orig_pad_read = *fn; *fn = pad_read; } return 1;
    case 0x012986:        if (*fn != pw_make_q) { orig_pw_make_q = *fn; *fn = pw_make_q; } return 1;
    case 0x0183E6:        if (*fn != pw_make_r) { orig_pw_make_r = *fn; *fn = pw_make_r; } return 1;
    case 0x000EA2:        if (*fn != hiscore_init) { orig_hiscore_init = *fn; *fn = hiscore_init; } return 1;
    case 0x011680:        if (*fn != q_stats) { orig_q_stats = *fn; *fn = q_stats; } return 1;
    case 0x011770:        if (*fn != q_derived) { orig_q_derived = *fn; *fn = q_derived; } return 1;
    case 0x0244DE:        *fn = item_list; return 1;
    case 0x0242CC:        if (*fn != sound_test) { orig_sound_test = *fn; *fn = sound_test; } return 1;
    case 0x000C26:        if (*fn != setup_arcade) { orig_setup_arcade = *fn; *fn = setup_arcade; } return 1;
    case 0x01767C:        if (*fn != story) { orig_story = *fn; *fn = story; } return 1;
    case 0x017012:        if (*fn != staff_roll) { orig_staff_roll = *fn; *fn = staff_roll; } return 1;
    case 0x01719E:        if (*fn != staff_pic) { orig_staff_pic = *fn; *fn = staff_pic; } return 1;
    case 0x0169A2:        if (*fn != orb_question) { orig_orb_question = *fn; *fn = orb_question; } return 1;
    case 0x016C86:        if (*fn != orb_frame) { orig_orb_frame = *fn; *fn = orb_frame; } return 1;
    case 0x016F24:        if (*fn != orb_heir) { orig_orb_heir = *fn; *fn = orb_heir; } return 1;
    case 0x01690A:        if (*fn != dragon_dead) { orig_dragon_dead = *fn; *fn = dragon_dead; } return 1;
    case 0x0166EC:        if (*fn != merchant_end) { orig_merchant_end = *fn; *fn = merchant_end; } return 1;
    case 0x0174E2:        if (*fn != dlg_a) { orig_dlg_a = *fn; *fn = dlg_a; } return 1;
    case 0x017588:        if (*fn != dlg_b) { orig_dlg_b = *fn; *fn = dlg_b; } return 1;
    case 0x01792E:        if (*fn != text_hurry) { orig_text_hurry = *fn; *fn = text_hurry; } return 1;
    case 0x003D9A:        if (*fn != play_tick) { orig_play_tick = *fn; *fn = play_tick; } return 1;
    case 0x0067BE:        if (*fn != player_tiles) { orig_player_tiles = *fn; *fn = player_tiles; } return 1;
    case 0x006D92:        if (*fn != transporter) { orig_transporter = *fn; *fn = transporter; } return 1;
    case 0x006E98:        if (*fn != nes_tp_tick) { orig_tp_tick = *fn; *fn = nes_tp_tick; } return 1;
    case 0x006BFE:        if (*fn != exit_touch) { orig_exit = *fn; *fn = exit_touch; } return 1;
    case 0x008FF0:        if (*fn != shot_objects) { orig_shot_objects = *fn; *fn = shot_objects; } return 1;
    case 0x00671A:        if (*fn != door_touch) { orig_door = *fn; *fn = door_touch; } return 1;
    case 0x0088F6:        if (*fn != shot_bounce) { orig_shot_bounce = *fn; *fn = shot_bounce; } return 1;
    case 0x0088E8:        if (*fn != shot_wall) { orig_shot_wall = *fn; *fn = shot_wall; } return 1;
    case 0x0052BE:        if (*fn != player_damage) { orig_damage = *fn; *fn = player_damage; } return 1;
    case 0x0040D8:        if (*fn != level_ptr) { orig_level_ptr = *fn; *fn = level_ptr; } return 1;
    case 0x019340:        if (*fn != map_remap) { orig_map_remap = *fn; *fn = map_remap; } return 1;
    case 0x01D64A:        if (*fn != hero_setup) { orig_hero_setup = *fn; *fn = hero_setup; } return 1;
    case 0x01F694:        if (*fn != mcmd5) { orig_mcmd[5] = *fn; *fn = mcmd5; } return 1;
    case 0x01F69E:        if (*fn != mcmd0) { orig_mcmd[0] = *fn; *fn = mcmd0; } return 1;
    case 0x01F6A8:        if (*fn != mcmd1) { orig_mcmd[1] = *fn; *fn = mcmd1; } return 1;
    case 0x01F6B2:        if (*fn != mcmd2) { orig_mcmd[2] = *fn; *fn = mcmd2; } return 1;
    case 0x01F6BC:        if (*fn != mcmd3) { orig_mcmd[3] = *fn; *fn = mcmd3; } return 1;
    case 0x01F6C6:        if (*fn != mcmd4) { orig_mcmd[4] = *fn; *fn = mcmd4; } return 1;
    case 0x0FE00C:        if (*fn != music_driver) { orig_music_driver = *fn; *fn = music_driver; } return 1;
    case 0x0FE014:        if (*fn != sfx_a) { orig_sfx_a = *fn; *fn = sfx_a; } return 1;
    case 0x0FE018:        if (*fn != sfx_b) { orig_sfx_b = *fn; *fn = sfx_b; } return 1;
    case 0x01F664:        if (*fn != music_req) { orig_music = *fn; *fn = music_req; } return 1;
    case 0x0068A2:        if (*fn != tile_special) { orig_tile_special = *fn; *fn = tile_special; } return 1;
    case 0x006BEE:        if (*fn != tile_noshot) { orig_tile_noshot = *fn; *fn = tile_noshot; } return 1;
    case 0x006BF6:        if (*fn != tile_nomagic) { orig_tile_nomagic = *fn; *fn = tile_nomagic; } return 1;
    case 0x0087FE:        if (*fn != shot_corner) { orig_shot_corner = *fn; *fn = shot_corner; } return 1;
    case 0x0086A2:        if (*fn != hero_shot) { orig_hero_shot = *fn; *fn = hero_shot; } return 1;
    case 0x004C0C:        if (*fn != hero_fire) { orig_hero_fire = *fn; *fn = hero_fire; } return 1;
    case 0x004D12:        if (*fn != hero_magic) { orig_hero_magic = *fn; *fn = hero_magic; } return 1;
    case 0x00AA82:        if (*fn != generator) { orig_generator = *fn; *fn = generator; } return 1;
    case 0x01D6D8:        if (*fn != active_list) { orig_active_list = *fn; *fn = active_list; } return 1;
    case 0x005C0A:        if (*fn != hero_run) { orig_hero_run = *fn; *fn = hero_run; } return 1;
    case 0x003EB8:        if (*fn != camera) { orig_camera = *fn; *fn = camera; } return 1;
    case 0x004E3C:        if (*fn != magic) { orig_magic = *fn; *fn = magic; } return 1;
    case 0x01BA06:        if (*fn != sprite_build) { orig_sprite_build = *fn; *fn = sprite_build; } return 1;
    case 0x001C6E:        if (*fn != quest_tally) { orig_quest_tally = *fn; *fn = quest_tally; } return 1;
    case 0x01F2F0:        if (*fn != coin_start) { orig_coin_start = *fn; *fn = coin_start; } return 1;
    case 0x002ACE:        if (*fn != all_dead) { orig_all_dead = *fn; *fn = all_dead; } return 1;
    case 0x00829C:        if (*fn != rec_leave) { orig_rec_leave = *fn; *fn = rec_leave; } return 1;
    case 0x0FEA16:        if (*fn != nes_song_start) { orig_song_start = *fn; *fn = nes_song_start; } return 1;
    case 0x01F616:        if (*fn != sound_req) { orig_sound_req = *fn; *fn = sound_req; } return 1;
    case 0x023E96:        if (*fn != menu_wrap) { orig_menu = *fn; *fn = menu_wrap; } return 1;
    case 0x024792:        if (*fn != menu_pad_wrap) { orig_menu_pad = *fn; *fn = menu_pad_wrap; } return 1;
    case 0x0236A4:        if (*fn != mode_select) { orig_mode_select = *fn; *fn = mode_select; } return 1;
    case 0x02369A:        if (*fn != attract_clear) { orig_attract_clear = *fn; *fn = attract_clear; } return 1;
    case 0x0237A6:        if (*fn != arcade_screen) { orig_arcade_screen = *fn; *fn = arcade_screen; } return 1;
    case 0x0238CA:        if (*fn != battle_screen) { orig_battle_screen = *fn; *fn = battle_screen; } return 1;
    case 0x003166:        if (*fn != battle_round) { orig_battle_round = *fn; *fn = battle_round; } return 1;
    case 0x023F52:        if (*fn != battle_opts) { orig_battle_opts = *fn; *fn = battle_opts; } return 1;
    case 0x001A0E:        if (*fn != quest_from_hub) { orig_quest_from_hub = *fn; *fn = quest_from_hub; } return 1;
    case 0x006CFA:        if (*fn != hub_exit) { orig_hub_exit = *fn; *fn = hub_exit; } return 1;
    case 0x002266:        if (*fn != hero_place) { orig_hero_place = *fn; *fn = hero_place; } return 1;
    case 0x01EB1E:        if (*fn != dragon_pal) { orig_dragon_pal = *fn; *fn = dragon_pal; } return 1;
    case 0x013166:        if (*fn != floor_mem_build) { orig_floor_mem_build = *fn; *fn = floor_mem_build; } return 1;
    case 0x013302:        if (*fn != floor_mem_may) { orig_floor_mem_may = *fn; *fn = floor_mem_may; } return 1;
    case 0x013130:        if (*fn != floor_mem_set) { orig_floor_mem_set = *fn; *fn = floor_mem_set; } return 1;
    case 0x011E96:        if (*fn != tower_pw) { orig_tower_pw = *fn; *fn = tower_pw; } return 1;
    case 0x019122:        if (*fn != level_decode) { orig_level_decode = *fn; *fn = level_decode; } return 1;
    case 0x001B2E:        if (*fn != quest_from_stage) { orig_quest_from_stage = *fn; *fn = quest_from_stage; } return 1;
    case 0x002E8E:        if (*fn != pw_screen) { orig_pw_screen = *fn; *fn = pw_screen; } return 1;
    case 0x01EEC2:        if (*fn != pad_frame) { orig_pad_frame = *fn; *fn = pad_frame; } return 1;
    case 0x011A04:        if (*fn != quest_screen) { orig_quest_screen = *fn; *fn = quest_screen; } return 1;
    case 0x0179AA:        if (*fn != record_screen) { orig_record_screen = *fn; *fn = record_screen; } return 1;
    case 0x01BE3A:        if (*fn != panel_line) { orig_panel_line = *fn; *fn = panel_line; } return 1;
    case 0x012C08:        if (*fn != pw_decode) { orig_pw_decode = *fn; *fn = pw_decode; } return 1;
    case 0x018542:        if (*fn != rec_pw_decode) { orig_rec_pw_decode = *fn; *fn = rec_pw_decode; } return 1;
    case 0x012366:        if (*fn != pw_back) { orig_pw_back = *fn; *fn = pw_back; } return 1;
    case 0x011E00:        if (*fn != pw_question) { orig_pw_question = *fn; *fn = pw_question; } return 1;
    case 0x01217A:        if (*fn != name_back) { orig_name_back = *fn; *fn = name_back; } return 1;
    case 0x01D200:        if (*fn != hint_box) { orig_hint_box = *fn; *fn = hint_box; } return 1;
    case 0x017E70:        if (*fn != name_back_r) { orig_name_back_r = *fn; *fn = name_back_r; } return 1;
    case 0x0102B2:        if (*fn != camp) { orig_camp = *fn; *fn = camp; } return 1;
    case 0x010D18:        if (*fn != camp_draw) { orig_camp_draw = *fn; *fn = camp_draw; } return 1;
    case 0x010CEA:        if (*fn != camp_tick) { orig_camp_tick = *fn; *fn = camp_tick; } return 1;
    case 0x010CB8:        if (*fn != camp_close) { orig_camp_close = *fn; *fn = camp_close; } return 1;
    case 0x010A16:        if (*fn != camp_left) { orig_camp_left = *fn; *fn = camp_left; } return 1;
    case 0x010B36:        if (*fn != camp_right) { orig_camp_right = *fn; *fn = camp_right; } return 1;
    case 0x010802:        if (*fn != camp_up) { orig_camp_up = *fn; *fn = camp_up; } return 1;
    case 0x0108FC:        if (*fn != camp_down) { orig_camp_down = *fn; *fn = camp_down; } return 1;
    case 0x01057C:        if (*fn != camp_ac) { orig_camp_ac = *fn; *fn = camp_ac; } return 1;
    case 0x01049E:        if (*fn != camp_b) { orig_camp_b = *fn; *fn = camp_b; } return 1;
    case 0x01F416:        if (*fn != hero_up) { orig_hero_up = *fn; *fn = hero_up; } return 1;
    case 0x01F47A:        if (*fn != hero_down) { orig_hero_down = *fn; *fn = hero_down; } return 1;
    case 0x01F6D0:        if (*fn != panel_names) { orig_panel_names = *fn; *fn = panel_names; } return 1;
    case 0x023BD0:        if (*fn != panel_hero) { orig_panel_hero = *fn; *fn = panel_hero; } return 1;
    case 0x00F01C:        if (*fn != thief_contact) { orig_thief_contact = *fn; *fn = thief_contact; } return 1;
    case 0x00E654:        if (*fn != thief_frame) { orig_thief_frame = *fn; *fn = thief_frame; } return 1;
    case 0x00FA68:        if (*fn != thief_drop) { orig_thief_drop = *fn; *fn = thief_drop; } return 1;
    case 0x00F5CC:        if (*fn != thief_trail) { orig_thief_trail = *fn; *fn = thief_trail; } return 1;
    case 0x019B7A:        if (*fn != floor_draw) { orig_floor_draw = *fn; *fn = floor_draw; } return 1;
    case 0x019660:        if (*fn != wall_draw) { orig_wall_draw = *fn; *fn = wall_draw; } return 1;
    case 0x000F06:        if (*fn != next_level) { orig_next_level = *fn; *fn = next_level; } return 1;
    case 0x00288E:        if (*fn != level_music) { orig_level_music = *fn; *fn = level_music; } return 1;
    case 0x017B2C:        if (*fn != record_start) { orig_record_start = *fn; *fn = record_start; } return 1;
    }
    return 0;
}
