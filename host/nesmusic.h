/* nesmusic.h -- the NES Gauntlet's music as Gauntlet 4 songs, from the player's own ROMs (nesmusic.cpp) */
#ifndef NESMUSIC_H
#define NESMUSIC_H
#ifdef __cplusplus
extern "C" {                       /* (C names: the Python tests and C libraries link to them) */
#endif
#define NES_MUSIC_AT  0x290000u                            /* where ghost loads nes_music.bin (free up to 0x2F0000) */
#define NES_MUSIC_MAX 0x60000
int data_nes_music(const char *nes_path, const char *g4_path, const char *out_path);
#ifdef __cplusplus
}
#endif
#endif
