/* g4mods.h -- optional extras outside the original game (see g4mods.c); off with --original */
#ifndef G4MODS_H
#define G4MODS_H
#include "../c/g4_m68k.h"
extern int mods_enabled;
void mods_init(void);                                       /* after the ROM is loaded */
int  mods_override(uint32_t addr, void (**fn)(M68K *));     /* from the dispatcher hook */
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
void mods_use_g3(void);                                     /* --level-set gauntlet3 */
extern int level_set_g3;
uint32_t mods_g2_size(void);                                /* bytes loaded (0: none) */
void mods_after_vblank(long frame);                         /* Gauntlet II features: player effects */
int mods_mugger_box(int *x0, int *y0, const uint8_t **rgba);   /* the mugger's own picture (24x24 RGBA) on screen */
int mods_poison_boxes(int *xy, int max, const uint8_t **rgba);   /* skull flasks over poisoned food (24x24 RGBA) */
int mods_tint_boxes(int *box, int max);                     /* super sorcerers: screen boxes x0,y0,x1,y1 to tint */
uint32_t mods_overlay_px(int wx, int wy, long frame);       /* ... and drawing (0 or 0x1rrggbb) */
const char *mods_banner(long frame);
const uint32_t *mods_g2_attract_frame(int *w, int *h);    /* Gauntlet II attract picture to show instead, or NULL */
extern int mods_online;                                     /* online: skip the Gauntlet II attract screens */
int mods_quest_nes(void);                                   /* Quest Mode is GAUNTLET III (the NES quest) */
int mods_atari_colours(void);                                /* Deeper Dungeons: the Atari 8-bit colours */
int mods_logo_kind(void);                                   /* panel logo: 0 as is, 1 no number, 2 "II", 3 "III" */                        /* pickup message to show, or NULL */
int mods_lobby_lines(const char **out, int max);   /* the lobby box's lines (0 = none) */
extern int mods_menu_host_only;
int mods_take_camp_quit(void);                         /* the CAMP's EXIT TO MENU: the pause loop ends the game */
extern int camp_opt_shown[4];                         /* Quest CAMP "Options" page open, by player (g4mods.c) */
void host_volume_step(int kind, int d);               /* 0 music 1 effects 2 voice, saved to launcher.cfg (g4host.c) */
extern char mods_base[1024];
extern int mods_floor_on;                              /* Gauntlet II floors (g4mods.c): host_render checks the tile */
extern uint8_t mods_floor_tiles[256];                  /* bit per VRAM tile: one of Gauntlet IV's floor tiles here */
uint32_t mods_floor_px(int wx, int wy);                /* its colour | 0x1000000, 0 = leave it */
uint16_t host_plane_b_entry(int tx, int ty);           /* g4host */
void host_plane_a_swap(int lo, int hi, uint16_t entry);    /* g4host */
int mods_zoom_now(void);
int mods_zoom_wide(void);                              /* widescreen applies now (a bought zoom + the setting; online the host's) */
int host_widescreen(void);                             /* g4host: --widescreen */
int mods_zoom_records(uint16_t *rec, int max);         /* ZOOM: active objects' sprite records (y, size, attr, x) */                               /* ZOOM: view size in 1/1000 (1000 = normal) while playing */
uint16_t host_cram(int i);                             /* g4host */
#endif
