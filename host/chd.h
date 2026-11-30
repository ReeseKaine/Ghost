/* chd.h -- reading MAME CHD (v5) disc images (see chd.c) */
#ifndef CHD_H
#define CHD_H
#include <stdint.h>
#include <stddef.h>
typedef struct chd chd;
chd *chd_open(const char *path);                       /* NULL = not a CHD this reader handles */
int  chd_read(chd *c, uint64_t off, void *buf, size_t n);   /* the disc as 2048-byte sectors; 1 = ok */
void chd_close(chd *c);
int  chd_check_all(chd *c, int (*progress)(uint32_t done, uint32_t total));   /* test: blocks failing their CRC */
#endif
