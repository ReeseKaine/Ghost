/* g4launch.h -- the launcher (see g4launch.cpp) */
#ifndef G4LAUNCH_H
#define G4LAUNCH_H
#define GHOST_VERSION "0.2.4"          /* shown in the launcher and window titles, and by --version */
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {                       /* (C names: the Python tests and C libraries link to them) */
#endif
typedef struct {
    char dir[1024];
    int g4_kind;                       /* 0 none, 1 September 1993, 2 August 1993, 3 other */
    uint32_t g4_crc;
    char g4_path[1024];
    char arcade_zip[31][1024];         /* per needed arcade file: the zip holding it ("" = missing) */
    int have_g1, have_g2;              /* every file the Gauntlet / Gauntlet II data needs is there */
    int have_g2_snd;                   /* Gauntlet II's sound board ROMs (voice, effects; not on the MAT discs) */
    char g2_disc[1024];                /* a Midway Arcade Treasures 2 disc: the board's sounds as recordings ("" = none) */
    char atr_orig[1024], atr_dd[1024]; /* Atari 8-bit Gauntlet maze disks: its side 2, Deeper Dungeons ("" = none) */
    char tap_dd[1024];                 /* or the C64 Deeper Dungeons tape (side 2, raw .tap) */
    char crt_orig[1024];               /* or the C64 Gauntlet cartridge (.crt): the Atari's own mazes */
    char nes[1024];                    /* the NES Gauntlet (Tengen, .nes): GAUNTLET III, the NES quest ("" = none) */
} launch_roms;
void launch_scan(const char *dir, launch_roms *r);
const char *launch_zip_for(const launch_roms *r, const char *name);   /* the zip holding a needed file */
int  launch_missing(const launch_roms *r, int set, const char **names, int max);
int  launch_scan_cli(const char *dir);
enum { LAUNCH_QUIT, LAUNCH_PLAY, LAUNCH_HOST, LAUNCH_JOIN };
typedef struct {
    int mode, vol_music, vol_sfx, vol_voice, players;
    int res, display, aspect;          /* video: index into launch_resolutions, 0 window 1 fullscreen 2 borderless,
                                          0 4:3 1 square pixels 2 stretch 3 sharp (whole-number scaling) */
    int wide;                          /* widescreen: a 16:9 picture with a wider play area (needs a bought zoom) */
    int panel;                         /* status panel: 0 classic, 1 compact HD (narrow, sharp; more maze shown) */
    int split;                         /* player cameras: 1 = a view per hero (split screen; online: own view) */
    int wrap;                          /* screen wrap: 1 = the Gauntlet II random rules' wrapping stays with SEE ENTIRE MAP
                                          (0: then only mazes that wrap by themselves do; user 2026-12-02) */
    int teamplayer;                    /* players on this PC: 0 = 1-2 (ports 1, 2), 1 = 1-4 (Sega Team Player) */
    int pads_bg;                       /* gamepads work while the game window is not in front (default 1) */
    int sound_ms;                      /* sound buffer in ms, 0 = automatic (the game's --sound-buffer) */
    int net_delay;                     /* online input delay in frames when hosting, 0 = automatic (--delay) */
    int music_log, dump_tiles;         /* Tools, for this start only (not saved): music_log.txt, tiles_dump */
    int frame_log;                     /* Tools, this start only: frame_log.txt (frame times, for slowdowns) */
    char rom_dir[1024], rom[1024], join[256], pack[128];   /* pack: graphics pack folder name, "" none */
    int walls_arcade;                  /* walls=arcade: Gauntlet II walls without the 16-bit shading */
    char music_set[128];               /* music set (g4music.h): "" MP3s in "music", "original", or a folder in "music" */
} launch_choice;
extern const int launch_resolutions[][2]; extern const int launch_n_resolutions;
int  launch_run(const char *base, launch_choice *ch);   /* the launcher screen; 1 = start the game */
void launch_load_volumes(const char *base, int *music, int *sfx, int *voice);   /* from launcher.cfg, if any */
void launch_save_volumes(const char *base, int music, int sfx, int voice);
void launch_load_music_set(const char *base, char *out, size_t n);
int launch_load_walls16(const char *base);                  /* walls= from launcher.cfg: 1 16-bit (default), 0 arcade */
void launch_save_walls16(const char *base, int on);   /* music_set= from launcher.cfg ("" if none) */
void launch_save_music_set(const char *base, const char *set);
void launch_load_join(const char *base, char *out, size_t n);
void launch_save_join(const char *base, const char *addr);
#ifdef __cplusplus
}
#endif
#endif
