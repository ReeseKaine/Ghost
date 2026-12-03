/* matdisc.h -- arcade ROM files from a Midway Arcade Treasures disc image (see matdisc.cpp) */
#ifndef MATDISC_H
#define MATDISC_H
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {                       /* (C names: the Python tests and C libraries link to them) */
#endif
int mat_disc_name(const char *path);   /* 1 = a file name the scan should look into (.iso, .gcm) */
/* the ROM files the disc yields, like a zip's directory; 0 = not a Gauntlet disc */
int mat_disc_members(const char *path, void (*cb)(const char *disc, const char *name, uint32_t crc, uint32_t size, void *ud), void *ud);
uint8_t *mat_disc_read(const char *path, const char *name, size_t *size);   /* one file, malloc'd; NULL = none */
int mat_disc_has_g2(const char *disc);   /* 1 = Gauntlet II's archive is on it */
int mat_disc_g2_voice(const char *disc, const char *out_path);   /* g2_speech.bin from the recordings; 1 = done */
int mat_disc_g2_sfx(const char *disc, const char *out_path);     /* g2_sfx.bin from the recordings; 1 = done */
uint32_t mat_crc32(const uint8_t *p, size_t n);
#ifdef __cplusplus
}
#endif
#endif
