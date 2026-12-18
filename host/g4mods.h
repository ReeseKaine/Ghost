/* g4mods.h -- optional extras outside the original game (see g4mods.cpp); off with --original */
#ifndef G4MODS_H
#define G4MODS_H
#include "../c/g4_m68k.h"
#ifdef __cplusplus
extern "C" {                       /* (C names: the Python tests and C libraries link to them) */
#endif
extern int mods_enabled;
void mods_init(void);                                       /* after the ROM is loaded */
int  mods_override(uint32_t addr, void (**fn)(M68K *));     /* from the dispatcher hook */
extern FILE *mods_music_log;                               /* --music-log FILE: every music track the game starts */
extern int mods_no_music;                                   /* --nomusic: sound effects and voices only */
extern int level_set_g2;                                    /* --level-set gauntlet2 */
int  mods_load_g2(const char *path);                        /* host/gauntlet2_levels.bin */
int  mods_load_g3(const char *path);                        /* gauntlet3_levels.bin (GAUNTLET III) */
uint32_t mods_g3_size(void);
int  mods_load_nes(const char *path);                       /* nes_levels.bin (GAUNTLET III, the NES quest) */
uint32_t mods_nes_size(void);
int  mods_load_nes_music(const char *path);                 /* nes_music.bin (Battle Mode's music shuffle) */
uint32_t mods_nes_music_size(void);
void mods_shop_mine(uint8_t *out);                    /* the shop upgrades this computer brings online (NET_UPG bytes) */
int mods_hero_colour(int seat, int *rgb3);               /* HERO COLOURS: the colour a seat wears (0..7 per channel), 0 = own */
void mods_use_g3(void);                                     /* --level-set gauntlet3 */
extern int level_set_g3;
uint32_t mods_g2_size(void);                                /* bytes loaded (0: none) */
void mods_after_vblank(long frame);                         /* Gauntlet II features: player effects */
int mods_mugger_box(int *x0, int *y0, const uint8_t **rgba);   /* the mugger's own picture (24x24 RGBA) on screen */
int mods_poison_boxes(int *xy, int max, const uint8_t **rgba);   /* skull flasks over poisoned food (24x24 RGBA) */
const char *mods_music_base(void);                          /* music sets (g4music.h): the folder holding "music" */
const char *mods_music_set_get(void);
void mods_music_set(const char *set);
int mods_tint_boxes(int *box, int max);                     /* super sorcerers: x0,y0,x1,y1 (screen box), sprite attribute */
uint32_t mods_overlay_px(int wx, int wy, long frame, int slot);   /* (slot: 0 main thread, 1.. zoom helpers) */       /* ... and drawing (0 or 0x1rrggbb) */
const char *mods_banner(long frame);
const uint32_t *mods_g2_attract_frame(int *w, int *h);    /* Gauntlet II attract picture to show instead, or NULL */
extern int mods_walls16;                                    /* 16-bit Gauntlet II walls (pause menu WALLS; launcher.cfg walls=) */
int mods_g2_walls_here(long frame);                         /* a Gauntlet II wall was drawn lately (the WALLS line shows) */
uint32_t mods_shade_rgb(uint32_t c, int s);                 /* brightness s / 256 (lighter = towards white) */
extern int mods_online;                                     /* online: skip the Gauntlet II attract screens */
int mods_quest_nes(void);                                   /* Quest Mode is GAUNTLET III (the NES quest) */
int mods_atari_colours(void);                                /* Deeper Dungeons: the Atari 8-bit colours */
int mods_logo_kind(void);                                   /* panel logo: 0 as is, 1 no number, 2 "II", 3 "III" */                        /* pickup message to show, or NULL */
int mods_lobby_lines(const char **out, int max);   /* the lobby box's lines (0 = none) */
extern int mods_menu_host_only;
int mods_take_camp_quit(void);                         /* the CAMP's EXIT TO MENU: the pause loop ends the game */
void mods_quest_quit(M68K *c);                           /* a quit from the pause loop: Quest play names off */
extern int camp_opt_shown[4];                         /* Quest CAMP "Options" page open, by player (g4mods.cpp) */
void host_volume_step(int kind, int d);               /* 0 music 1 effects 2 voice, saved to launcher.cfg (g4host.cpp) */
void host_music_set_step(int d);                      /* the next / previous music set, saved (g4host.cpp) */
extern char mods_base[1024];
extern int mods_floor_on;                              /* Gauntlet II floors (g4mods.cpp): host_render checks the tile */
extern uint8_t mods_floor_tiles[256];                  /* bit per VRAM tile: one of Gauntlet IV's floor tiles here */
uint32_t mods_floor_px(int wx, int wy, int slot);                /* its colour | 0x1000000, 0 = leave it */
uint16_t host_plane_b_entry(int tx, int ty);           /* g4host */
void host_plane_a_swap(int lo, int hi, uint16_t entry);    /* g4host */
int mods_zoom_now(void);
int mods_layout_zoom(void);                            /* display layout: compact/zoomed shape for the whole game (0 = original) */
int mods_layout_wide(void);
const char *mods_map_label(void);
int mods_room_seconds(int p);           /* the secret room's time left for player p (-1 none) */
int mods_editor_on(void);                              /* MAZE EDITOR (g4mods.cpp): editing now */
int mods_editor_mode(void);                            /* an editor session (the pause menu's BACK TO EDITOR) */
void mods_editor_resume(void);
int mods_editor_quit_take(void);                       /* 1 once: end the game (SAVE + EXIT) */
void mods_editor_mouse(int cx, int cy, int buttons);   /* the cell under the mouse (-1 none), buttons bit 0 left 1 right */
int mods_editor_cursor(int *x, int *y);
int mods_editor_lines(char (*l)[16], int max);
int mods_editor_pieces(void);                           /* PIECE PICKER: how many pieces */
int mods_editor_piece_cell(int k, int *big);            /* piece k's cell in the catalogue (big: the dragon's 2 x 2) */
int mods_editor_piece_now(void);                        /* the piece chosen */
int mods_editor_piece_is_start(int k);
void mods_editor_pick(int k);                           /* (a mouse click on the grid) */
void mods_editor_set_cols(int n);                       /* the grid's columns (the d-pad's up/down) */
void mods_editor_set_pos(int k, int row, int col);      /* piece k's row and column in the grid */
int mods_editor_section(int k, const char **name);      /* piece k's group (name: when k starts it)*/
int mods_editor_catalog_now(void);                      /* copy the catalogue's cells this frame */
int mods_editor_catalog_busy(void);                     /* the catalogue is up: don't show the frame */
void mods_editor_catalog_request(void);
int mods_editor_menu_open(void);
const int *mods_pic(int slot);
int mods_wall_colours(uint32_t pal[16]);               /* the Gauntlet II walls' colours now (0 = none) */
const uint8_t *mods_wall_sheet_up(int id, int scale);
int mods_zoom_menu(int *cur);                           /* ZOOM line (pause menu / CAMP): highest owned, 0 = no line */
void mods_zoom_step(int d);                             /* one zoom step down / up, saved to the joined players' shop */
void mods_zoom_label(char *out, int n, int t);          /* OFF, 5%..75%, FULL */  /* wall sheet 180-185 enlarged, palette format */
int mods_played_now(void);                          /* the last pixel's Gauntlet II picture: id, x, y, scale */
int mods_zoom_edge(int axis);                            /* 16: show column/row 0 again past the maze's end */                       /* e.g. "GII 17", "DD 52 T", "G4 A12" */                            /* display layout: widescreen shape for the whole game */
int mods_zoom_wide(void);                              /* widescreen applies now (a bought zoom + the setting; online the host's) */
int host_widescreen(void);                             /* g4host: --widescreen */
int host_compact_panel(void);
int host_split_screen(void);                          /* g4host: --split-screen (launcher Video: Player cameras) */
int mods_pcam(void);
int mods_cpu_active(void);                              /* CPU OPPONENT: a CPU plays player 2 (Battle, offline) */
uint8_t mods_cpu_buttons(int seat);                     /* a CPU seat's buttons this frame (held[] bits) */
unsigned mods_cpu_seats(void);                          /* the seats CPUs play (bit per seat) */
int host_human_seats(void);                             /* g4host: seats people use offline */
uint8_t mods_data_out(int p);                         /* SAVES: this computer's next data byte for player p (0 = none) */
void mods_data_in(const uint8_t d[4]);                /* SAVES: every player's data byte this frame (the same on every copy) */                                 /* player cameras on (game logic) */
int mods_save_view(int p, char line[3][32], int *cls, uint16_t *pal);   /* SAVES: player p's save list, if open (display) */
int mods_pcam_hero(int k, int *x, int *y);           /* k-th hero in play: position, returns its record 0-3 */
int host_screen_wrap(void);                            /* g4host: --screen-wrap (launcher Video: Screen wrap) */                          /* g4host: --compact-panel */
int mods_compact(void);                                /* the compact HD panel applies (online: the host's setting) */
int mods_view_zoom(void);                              /* while playing: the view's zoom x1000 (1000 = none) when a zoom or
                                                          the compact panel changes the view, else 0 */
int mods_zoom_start(int axis, int start, int size); /* zoomed view's start (maze px), held inside a maze that doesn't wrap */
int mods_view_width(void);                             /* the play view's width at zoom 1: 216 (+52 compact, +78 wide) */
int mods_zoom_records(uint16_t *rec, int max);         /* ZOOM: active objects' sprite records (y, size, attr, x) */                               /* ZOOM: view size in 1/1000 (1000 = normal) while playing */
uint16_t host_cram(int i);
void host_cram_set(int i, uint16_t v);
uint8_t *host_vram(void);                              /* g4host: VDP memory (HERO VIEWER) */
void host_plain_src(int tile, uint32_t addr, int n);   /* g4host: tiles tile.. copied as is from the cartridge (monster pictures) */
void host_hero_src(int tile, uint32_t addr, int recolour);   /* g4host: hero tiles tile..tile+8 copied from cartridge addr (0 = none) */
int mods_test_colours(uint32_t rgb[64], uint64_t *mask);   /* g4mods: SCREEN TEST colours, nonzero while shown */
int host_vdp_reg(int r);
void host_vdp_set(int r, int v);
int host_vsram(int i);                             /* g4host */
#ifdef __cplusplus
}
#endif
int mods_editor_cell_tint(int cell);   /* MAZE EDITOR: 1 secret wall, 2-4 trap wall group 1-3 (and trap tiles 1-3), 0 none (tinted while editing) */
#endif
