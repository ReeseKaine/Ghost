/* nesmusic.h -- the NES Gauntlet's music as Gauntlet 4 songs, from the player's own ROMs (nesmusic.c) */
#ifndef NESMUSIC_H
#define NESMUSIC_H
#define NES_MUSIC_AT  0x290000u                            /* where ghost loads nes_music.bin (free up to 0x2F0000) */
#define NES_MUSIC_MAX 0x60000
int data_nes_music(const char *nes_path, const char *g4_path, const char *out_path);
#endif
