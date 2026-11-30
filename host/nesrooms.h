/* nesrooms.h -- the NES Gauntlet's rooms from the player's own ROM (nesrooms.c) */
#ifndef NESROOMS_H
#define NESROOMS_H
#include <stdint.h>
#define NES_ROOMS 104
int nes_is_gauntlet(const char *path);
int nes_read_rooms(const char *path, uint8_t rooms[NES_ROOMS][0x800]);
#endif
