/* g4pack.cpp -- graphics packs (user, 2026-11-22): replacement images for the game's background
   tiles (walls, floors, items, the panel...), drawn at the pack's own resolution.

   A pack is a folder packs/<name>/ next to the game with
     pack.txt          lines "name = ...", "author = ...", "scale = N" (1-8: images are 8N x 8N)
     tile_XXXXXXXX.png  a background tile picture; XXXXXXXX = the tile's fingerprint
     sprite_XXXXXXXX.png a sprite tile (heroes, monsters, shots), the same kind of fingerprint
     (pack.txt "colours = palette": tile_/sprite_ pictures are keyed by the tile's SHAPE -- its colours renumbered
      0, 1, 2.. in order of first appearance, packed like a tile, key = CRC32(those 32 bytes + byte 0) -- and hold
      shape-colour numbers: R = number x 17, G = shade (128 = as is, more = lighter, less = darker), B 255 = a
      see-through shadow darkening what is behind by G/128, A < 128 = the game's pixel; the game's palette
      colours them as it draws. make_hd_pack.py makes one from the XBLA version.)
     g2pic_NN.png       one of the port's own Gauntlet II pictures (g2_sprites.bin id NN: dragon,
                        acid, chest, poison, force-field posts), its size x scale
     g2pic_NN_F.png     frame F (0, 1, 2...) of picture NN: with frames, the picture is animated --
                        the next frame every "frame_ticks" game frames (pack.txt, default 8)
     attract_XXXXXXXX.png  a still Gauntlet II attract screen (title, credits, scores...), its full
                        size x scale; XXXXXXXX = a fingerprint of the screen (CRC32 of its pixels)
   The game reuses its tile slots for different pictures, so a tile is known by its picture:
   the fingerprint is a CRC32 of the tile's 32 bytes (8x8, 4 bits a pixel) and its palette line.
   Anything a pack leaves out keeps the game's own picture. A replacement pixel with alpha < 128
   shows the game's own pixel there.

   --dump-tiles DIR (for pack makers): while playing, every background tile seen on screen is
   written once as DIR/tile_XXXXXXXX.png (8x8, the colours it is shown with, colour 0
   transparent): a pack's starting point with the right names. Those pictures come from the
   player's own ROM: they are for their own use, not for sharing.
   PNG reading/writing: stb_image / stb_image_write (host/stb, public domain or MIT). */
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <dirent.h>
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include "stb/stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb/stb_image_write.h"
#include "g4pack.h"
#include "g4data.h"                                    /* inflate_raw (pictures.bin) */
#include <atomic>
#ifdef G4_SDL
#include <SDL3/SDL.h>                                  /* the background loader thread */
#endif

int pack_scale;                                        /* 0 = no pack */
int pack_frame_ticks = 8;
int pack_palette;                                       /* "colours = palette": pictures by shape, coloured by the game (above) */
static char pack_dir[1200], dump_dir[1200];
int pack_dumping;
typedef struct { uint32_t key; int kind, loaded, w, h; uint8_t *rgba; long boff; uint32_t blen; long zm; } entry_t;   /* zm >= 0: zip member */   /* boff >= 0: in pictures.bin */
static uint8_t *bundle; static size_t bundle_n;          /* pictures.bin (see pack_open) */   /* kind: PACK_TILE / SPRITE / PIC */
static entry_t *entries; static int n_entries;
/* Per entry: 0 not loaded, 1 being loaded, 2 done (rgba set or NULL). Pictures used to be read and decoded the first
   time a frame needed them -- 30-110 at once when walking into a new part of a maze, up to 0.6 s per 2 s with the XBLA
   pack (user 2026-12-08: "the game was slowing down around 5-10%, with the audio slowing with it"). Now a low-priority
   thread loads every tile/sprite picture from the start (preload_main); a frame that needs one not loaded yet still
   loads it itself, and one that the thread is loading at that moment is waited for. */
static std::atomic<unsigned char> *est;
#ifdef G4_SDL
static int SDLCALL preload_main(void *arg);
#endif
static uint32_t *dumped; static int n_dumped, cap_dumped;

static uint32_t crc_tab[256];
uint32_t pack_key(const uint8_t *pattern, int pal)
{
    uint32_t c = 0xFFFFFFFFu; int i;
    if (!crc_tab[1]) { uint32_t k, v; int b; for (k = 0; k < 256; k++) { v = k; for (b = 0; b < 8; b++) v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1; crc_tab[k] = v; } }
    for (i = 0; i < 32; i++) c = crc_tab[(c ^ pattern[i]) & 255] ^ (c >> 8);
    c = crc_tab[(c ^ (uint8_t)pal) & 255] ^ (c >> 8);
    return ~c;
}
static int cmp_entry(const void *a, const void *b)
{
    const entry_t *x = (const entry_t *)a, *y = (const entry_t *)b;
    if (x->kind != y->kind) return x->kind < y->kind ? -1 : 1;
    return x->key < y->key ? -1 : x->key > y->key;
}
static const char *KIND_FMT[4] = {"tile_%08x.png", "sprite_%08x.png", "g2pic_%02u.png", "attract_%08x.png"};

/* ZIPPED PACKS (user 2026-12-10: "re-pack the HD packs into zips ... to save space"): packs/<name>.zip holds the same
   files (at its top or in one folder; members count by their name). The XBLA pack is 42,719 small files = 18 MB of
   data but ~169 MB on disk (4 KB clusters); one zip is ~18 MB and opens faster. The zip is read into memory once and
   indexed; members are stored (pack_zip_folder writes them so: PNGs are compressed already) or deflated (other zip
   tools) -- both work. A folder of the same name wins (that is the one being drawn in). Zip64 (65,535+ files) too. */
typedef struct { const char *name; unsigned nl; uint64_t off, csize, usize; unsigned method; uint32_t crc; } zmem_t;
static uint8_t *zbuf; static size_t zbuf_n; static zmem_t *zmem; static long n_zmem;
static unsigned zr16(const uint8_t *p) { return (unsigned)p[0] | (unsigned)p[1] << 8; }
static uint32_t zr32(const uint8_t *p) { return zr16(p) | (uint32_t)zr16(p + 2) << 16; }
static uint64_t zr64(const uint8_t *p) { return zr32(p) | (uint64_t)zr32(p + 4) << 32; }
static long zip_index(const uint8_t *b, size_t n, zmem_t **out)   /* members of a zip in memory; -1 = not a zip */
{
    size_t k, e = (size_t)-1, o; uint64_t cnt, cd_off, cd_size; long m = 0; zmem_t *z;
    if (n < 22) return -1;
    for (k = n - 22 + 1; k-- > 0 && n - k <= 65557; ) if (zr32(b + k) == 0x06054b50) { e = k; break; }
    if (e == (size_t)-1) return -1;
    cnt = zr16(b + e + 10); cd_size = zr32(b + e + 12); cd_off = zr32(b + e + 16);
    if ((cnt == 0xFFFF || cd_off == 0xFFFFFFFFu || cd_size == 0xFFFFFFFFu) && e >= 20 && zr32(b + e - 20) == 0x07064b50) {
        uint64_t e64 = zr64(b + e - 20 + 8);            /* zip64 end record */
        if (e64 + 56 > n || zr32(b + e64) != 0x06064b50) return -1;
        cnt = zr64(b + e64 + 32); cd_size = zr64(b + e64 + 40); cd_off = zr64(b + e64 + 48);
    }
    if (cd_off + cd_size > n || cnt > 10000000) return -1;
    z = (zmem_t *)calloc(cnt ? (size_t)cnt : 1, sizeof *z);
    if (!z) return -1;
    for (o = (size_t)cd_off; m < (long)cnt && o + 46 <= cd_off + cd_size; ) {
        unsigned nl = zr16(b + o + 28), xl = zr16(b + o + 30), cl = zr16(b + o + 32);
        uint64_t cs = zr32(b + o + 20), us = zr32(b + o + 24), lo = zr32(b + o + 42); size_t x;
        if (zr32(b + o) != 0x02014b50 || o + 46 + nl + xl + cl > n) break;
        for (x = o + 46 + nl; x + 4 <= o + 46 + nl + xl; ) {   /* zip64 sizes / offset */
            unsigned id = zr16(b + x), sz = zr16(b + x + 2); size_t q = x + 4;
            if (id == 1) {
                if (us == 0xFFFFFFFFu && q + 8 <= x + 4 + sz) { us = zr64(b + q); q += 8; }
                if (cs == 0xFFFFFFFFu && q + 8 <= x + 4 + sz) { cs = zr64(b + q); q += 8; }
                if (lo == 0xFFFFFFFFu && q + 8 <= x + 4 + sz) { lo = zr64(b + q); q += 8; }
            }
            x += 4 + sz;
        }
        if (lo + 30 <= n && zr32(b + lo) == 0x04034b50) {
            uint64_t d = lo + 30 + zr16(b + lo + 26) + zr16(b + lo + 28);
            const char *nm = (const char *)b + o + 46, *sl; unsigned ln = nl;
            for (sl = nm + nl; sl > nm && sl[-1] != '/' && sl[-1] != '\\'; sl--) ;   /* (by its name, any folder) */
            ln = (unsigned)(nm + nl - sl);
            if (ln && d + cs <= n) { z[m].name = sl; z[m].nl = ln; z[m].off = d; z[m].csize = cs; z[m].usize = us;
                z[m].method = zr16(b + o + 10); z[m].crc = zr32(b + o + 16); m++; }
        }
        o += 46 + nl + xl + cl;
    }
    *out = z;
    return m;
}
static uint8_t *zmem_get(long i, size_t *len, int *owned)   /* a member's bytes (stored: in the zip itself) */
{
    zmem_t *z = &zmem[i];
    *owned = 0;
    if (z->method == 0) { *len = (size_t)z->usize; return zbuf + z->off; }
    if (z->method == 8) { size_t got = 0; uint8_t *p = inflate_raw(zbuf + z->off, (size_t)z->csize, &got);
        if (p && got == z->usize) { *len = got; *owned = 1; return p; } free(p); }
    return NULL;
}
static long zmem_find(const char *name)
{
    long i; size_t l = strlen(name);
    for (i = 0; i < n_zmem; i++) if (zmem[i].nl == l && !memcmp(zmem[i].name, name, l)) return i;
    return -1;
}
static uint8_t *read_all(const char *path, size_t *n)   /* a whole file (NULL if none) */
{
    FILE *f = fopen(path, "rb"); long sz; uint8_t *b;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
    b = (uint8_t *)malloc(sz > 0 ? (size_t)sz : 1);
    if (!b || (sz > 0 && fread(b, 1, (size_t)sz, f) != (size_t)sz)) { free(b); fclose(f); return NULL; }
    fclose(f); *n = (size_t)(sz > 0 ? sz : 0);
    return b;
}
static int entries_cap;
static void add_name(const char *nm0, size_t nl, long zm)   /* a pack file's name -> an entry (if it is a picture) */
{
    char nm[64], back[64]; unsigned key, fr; int kind;
    if (nl == 0 || nl >= sizeof nm) return;
    memcpy(nm, nm0, nl); nm[nl] = 0;
    if (sscanf(nm, "tile_%8x.png", &key) == 1) kind = PACK_TILE;
    else if (sscanf(nm, "sprite_%8x.png", &key) == 1) kind = PACK_SPRITE;
    else if (sscanf(nm, "attract_%8x.png", &key) == 1) kind = PACK_ATTRACT;
    else if (sscanf(nm, "g2pic_%u_%u.png", &key, &fr) == 2 && key < 0x10000 && fr < 255) {   /* a frame */
        snprintf(back, sizeof back, "g2pic_%02u_%u.png", key, fr);
        if (strcmp(back, nm)) return;
        key |= (fr + 1) << 16; kind = PACK_PIC;
        goto add;
    }
    else if (sscanf(nm, "g2pic_%u.png", &key) == 1) kind = PACK_PIC;
    else return;
    snprintf(back, sizeof back, KIND_FMT[kind], key);
    if (strcmp(back, nm)) return;                         /* exactly the expected spelling */
add:
    if (n_entries == entries_cap) { entries_cap = entries_cap ? entries_cap * 2 : 256; entries = (entry_t *)realloc(entries, sizeof *entries * (size_t)entries_cap); }
    entries[n_entries].key = key; entries[n_entries].kind = kind; entries[n_entries].loaded = 0; entries[n_entries].rgba = NULL;
    entries[n_entries].zm = zm; n_entries++;
}
/* a pack folder -> one zip (stored members, sorted names, zip64 when needed); written as .part, read back and every
   member's CRC checked, then renamed. Returns the number of files, or -1 with msg set. */
static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static void zw16(FILE *f, unsigned v) { fputc((int)(v & 255), f); fputc((int)(v >> 8 & 255), f); }
static void zw32(FILE *f, uint32_t v) { zw16(f, v & 0xFFFF); zw16(f, v >> 16); }
static void zw64(FILE *f, uint64_t v) { zw32(f, (uint32_t)v); zw32(f, (uint32_t)(v >> 32)); }
int pack_zip_folder(const char *dir, const char *zip, char *msg, size_t msgn)
{
    DIR *d; struct dirent *de; char **names = NULL, path[1400], part[1400]; int n = 0, cap = 0, i, ok = 0;
    uint32_t *crc = NULL, *len = NULL; uint64_t *off = NULL, pos = 0, cd_start, cd_end; FILE *f;
    if (!(d = opendir(dir))) { snprintf(msg, msgn, "No pack folder %s.", dir); return -1; }
    while ((de = readdir(d))) {
        FILE *t;
        if (de->d_name[0] == '.' || strlen(de->d_name) > 200) continue;
        snprintf(path, sizeof path, "%s/%s", dir, de->d_name);
        { DIR *sub = opendir(path); if (sub) { closedir(sub); continue; } }   /* (files only) */
        if (!(t = fopen(path, "rb"))) continue;
        fclose(t);
        if (n == cap) { cap = cap ? cap * 2 : 1024; names = (char **)realloc(names, sizeof *names * (size_t)cap); }
        names[n++] = strdup(de->d_name);
    }
    closedir(d);
    if (!n) { snprintf(msg, msgn, "The pack folder is empty."); free(names); return -1; }
    qsort(names, (size_t)n, sizeof *names, cmp_str);
    crc = (uint32_t *)calloc((size_t)n, 4); len = (uint32_t *)calloc((size_t)n, 4); off = (uint64_t *)calloc((size_t)n, 8);
    snprintf(part, sizeof part, "%s.part", zip);
    if (!crc || !len || !off || !(f = fopen(part, "wb"))) { snprintf(msg, msgn, "Could not write %s.", part); goto done; }
    for (i = 0; i < n; i++) {
        size_t sz = 0; uint8_t *b; unsigned nl = (unsigned)strlen(names[i]);
        snprintf(path, sizeof path, "%s/%s", dir, names[i]);
        if (!(b = read_all(path, &sz)) || sz >= 0xFFFFFFFFu) { free(b); fclose(f); remove(part); snprintf(msg, msgn, "Could not read %s.", names[i]); goto done; }
        if (!crc_tab[1]) pack_key((const uint8_t *)"\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0", 0);   /* (fills crc_tab) */
        { uint32_t c = 0xFFFFFFFFu; size_t k; for (k = 0; k < sz; k++) c = crc_tab[(c ^ b[k]) & 255] ^ (c >> 8); crc[i] = ~c; }
        len[i] = (uint32_t)sz; off[i] = pos;
        zw32(f, 0x04034b50); zw16(f, 20); zw16(f, 0); zw16(f, 0); zw16(f, 0); zw16(f, 0x21);   /* stored, 1980-01-01 */
        zw32(f, crc[i]); zw32(f, len[i]); zw32(f, len[i]); zw16(f, nl); zw16(f, 0);
        fwrite(names[i], 1, nl, f); if (sz) fwrite(b, 1, sz, f);
        pos += 30 + nl + sz; free(b);
        if (pos >= 0xF0000000ull) { fclose(f); remove(part); snprintf(msg, msgn, "The pack is too big for one zip (4 GB)."); goto done; }
    }
    cd_start = pos;
    for (i = 0; i < n; i++) {
        unsigned nl = (unsigned)strlen(names[i]);
        zw32(f, 0x02014b50); zw16(f, 20); zw16(f, 20); zw16(f, 0); zw16(f, 0); zw16(f, 0); zw16(f, 0x21);
        zw32(f, crc[i]); zw32(f, len[i]); zw32(f, len[i]); zw16(f, nl); zw16(f, 0); zw16(f, 0); zw16(f, 0); zw16(f, 0);
        zw32(f, 0); zw32(f, (uint32_t)off[i]); fwrite(names[i], 1, nl, f);
        pos += 46 + nl;
    }
    cd_end = pos;
    if (n >= 0xFFFF) {                                    /* zip64 end record + locator */
        zw32(f, 0x06064b50); zw64(f, 44); zw16(f, 45); zw16(f, 45); zw32(f, 0); zw32(f, 0);
        zw64(f, (uint64_t)n); zw64(f, (uint64_t)n); zw64(f, cd_end - cd_start); zw64(f, cd_start);
        zw32(f, 0x07064b50); zw32(f, 0); zw64(f, cd_end); zw32(f, 1);
    }
    zw32(f, 0x06054b50); zw16(f, 0); zw16(f, 0); zw16(f, n >= 0xFFFF ? 0xFFFF : (unsigned)n); zw16(f, n >= 0xFFFF ? 0xFFFF : (unsigned)n);
    zw32(f, (uint32_t)(cd_end - cd_start)); zw32(f, (uint32_t)cd_start); zw16(f, 0);
    if (fclose(f)) { remove(part); snprintf(msg, msgn, "Could not finish %s (disk full?).", part); goto done; }
    {   size_t zn = 0; uint8_t *zb = read_all(part, &zn); zmem_t *zm = NULL; long m = zb ? zip_index(zb, zn, &zm) : -1, k; int bad = m != n;
        for (k = 0; k < m && !bad; k++) {                /* read back: every member's name, length and CRC */
            uint32_t c = 0xFFFFFFFFu; uint64_t q;
            if (zm[k].method || zm[k].usize != len[k] || zm[k].nl != strlen(names[k]) || memcmp(zm[k].name, names[k], zm[k].nl)) { bad = 1; break; }
            for (q = 0; q < zm[k].usize; q++) c = crc_tab[(c ^ zb[zm[k].off + q]) & 255] ^ (c >> 8);
            if (~c != crc[k]) bad = 1;
        }
        free(zm); free(zb);
        if (bad) { remove(part); snprintf(msg, msgn, "The zip did not check out; nothing changed."); goto done; }
    }
    remove(zip);
    if (rename(part, zip)) { snprintf(msg, msgn, "Could not rename %s.", part); goto done; }
    ok = 1;
    snprintf(msg, msgn, "Packed %d files into the zip and checked it.", n);
done:
    for (i = 0; i < n; i++) free(names[i]);
    free(names); free(crc); free(len); free(off);
    return ok ? n : -1;
}

int pack_open(const char *base, const char *name)
{
    char path[1400], line[256]; FILE *f; DIR *d; struct dirent *de; int cap = 0, k, zipped = 0; uint8_t *txt = NULL; size_t txt_n = 0; int txt_own = 0;
    snprintf(pack_dir, sizeof pack_dir, "%spacks/%s", base, name);
    pack_scale = 1;
    (void)cap;
    if (!(d = opendir(pack_dir))) {                      /* no folder: packs/<name>.zip */
        snprintf(path, sizeof path, "%s.zip", pack_dir);
        if (!(zbuf = read_all(path, &zbuf_n)) || (n_zmem = zip_index(zbuf, zbuf_n, &zmem)) < 0) {
            fprintf(stderr, "pack: %s not found\n", pack_dir); free(zbuf); zbuf = NULL; n_zmem = 0; pack_scale = 0; return 0; }
        zipped = 1;
    }
    if (zipped) { long i = zmem_find("pack.txt"); if (i >= 0) txt = zmem_get(i, &txt_n, &txt_own); }
    else { snprintf(path, sizeof path, "%s/pack.txt", pack_dir); if ((txt = read_all(path, &txt_n))) txt_own = 1; }
    if (txt) {
        size_t a = 0, b;
        while (a < txt_n) {
            int s;
            for (b = a; b < txt_n && txt[b] != '\n'; b++) ;
            snprintf(line, sizeof line, "%.*s", (int)(b - a < sizeof line - 1 ? b - a : sizeof line - 1), (const char *)txt + a);
            if (sscanf(line, " scale = %d", &s) == 1 && s >= 1 && s <= 8) pack_scale = s;
            if (sscanf(line, " frame_ticks = %d", &s) == 1 && s >= 1 && s <= 600) pack_frame_ticks = s;
            if (strstr(line, "colours") && strstr(line, "palette")) pack_palette = 1;
            a = b + 1;
        }
        if (txt_own) free(txt);
    }
    if (zipped) { long i; for (i = 0; i < n_zmem; i++) add_name(zmem[i].name, zmem[i].nl, i); }
    else { while ((de = readdir(d))) add_name(de->d_name, strlen(de->d_name), -1); closedir(d); }
    cap = entries_cap;
    for (k = 0; k < n_entries; k++) entries[k].boff = -1;
    qsort(entries, (size_t)n_entries, sizeof *entries, cmp_entry);
    /* pictures.bin: many palette-pack pictures in one file (g4upscale.cpp writes it): "G4PB", u32 version 1, u32 count,
       count x (u32 key, u32 kind, u32 offset, u32 length; little-endian), then each picture zlib-compressed: (8 x scale)
       squared bytes, one per pixel: 0xFF see-through, 0xFE shadow, else colour number (low 4 bits) + shade step (high:
       0-4, 2 = as is). A PNG of the same name wins. */
    snprintf(path, sizeof path, "%s/pictures.bin", pack_dir);
    free(bundle); bundle = NULL; bundle_n = 0;
    if (zipped) { long i = zmem_find("pictures.bin"); size_t bn = 0; int own = 0; uint8_t *p = i >= 0 ? zmem_get(i, &bn, &own) : NULL;
        if (p) { bundle = (uint8_t *)malloc(bn ? bn : 1); if (bundle) { memcpy(bundle, p, bn); bundle_n = bn; } if (own) free(p); } }
    else bundle = read_all(path, &bundle_n);
    f = NULL;
    {
        long sz = (long)bundle_n;
        if (bundle && sz > 12 && !memcmp(bundle, "G4PB", 4)) {
            uint32_t cnt, i, n_png = (uint32_t)n_entries; bundle_n = (size_t)sz;
            #define LE32(o) ((uint32_t)bundle[o] | (uint32_t)bundle[(o) + 1] << 8 | (uint32_t)bundle[(o) + 2] << 16 | (uint32_t)bundle[(o) + 3] << 24)
            cnt = LE32(8);
            for (i = 0; i < cnt && 12 + 16 * (size_t)(i + 1) <= bundle_n; i++) {
                uint32_t key = LE32(12 + 16 * i), kind = LE32(16 + 16 * i), off = LE32(20 + 16 * i), len = LE32(24 + 16 * i);
                int lo = 0, hi = (int)n_png - 1, dup = 0;
                if (kind > PACK_SPRITE || (size_t)off + len > bundle_n) continue;
                while (lo <= hi) { int mid = (lo + hi) / 2; entry_t *e = &entries[mid];   /* a PNG of the same name? */
                    int c = e->kind != (int)kind ? (e->kind < (int)kind ? -1 : 1) : (e->key < key ? -1 : e->key > key);
                    if (!c) { dup = 1; break; } if (c < 0) lo = mid + 1; else hi = mid - 1; }
                if (dup) continue;
                if (n_entries == cap) { cap = cap ? cap * 2 : 256; entries = (entry_t *)realloc(entries, sizeof *entries * (size_t)cap); }
                entries[n_entries].key = key; entries[n_entries].kind = (int)kind; entries[n_entries].loaded = 0; entries[n_entries].rgba = NULL;
                entries[n_entries].boff = (long)off; entries[n_entries].blen = len; entries[n_entries].zm = -1; n_entries++;
            }
            #undef LE32
            qsort(entries, (size_t)n_entries, sizeof *entries, cmp_entry);
        }
        entries_cap = cap;
    }
    (void)f;
    fprintf(stderr, "pack: %s%s, scale %d, %d pictures\n", name, zipped ? " (zip)" : "", pack_scale, n_entries);
    est = new std::atomic<unsigned char>[n_entries > 0 ? n_entries : 1]();
    for (k = 0; k < n_entries; k++) est[k].store(0);
#ifdef G4_SDL
    if (!getenv("G4NOPRELOAD")) {                      /* test aid: G4NOPRELOAD=1 = the old load-when-needed only */
        SDL_Thread *t = SDL_CreateThread(preload_main, "packload", NULL);
        if (t) SDL_DetachThread(t);
    }
#endif
    return 1;
}
/* a replacement picture: kind, key (fingerprint, or the Gauntlet II picture number), its size at
   scale 1 (8x8 for tiles and sprites) -> RGBA at the pack's scale, or NULL */
int pack_timing;                                     /* set by the host when it logs frame times */
double pack_load_ms; std::atomic<int> pack_load_n; std::atomic<unsigned> pack_preload_done_ms;               /* test aid (G4FRAMELOG): time spent loading pictures */
static const uint8_t *pack_get_1(int kind, uint32_t key, int w, int h);
const uint8_t *pack_get(int kind, uint32_t key, int w, int h)
{
    static int flog = -1; struct timespec t0, t1; const uint8_t *r; int before = pack_load_n;
    if (flog < 0) flog = pack_timing;
    if (!flog) return pack_get_1(kind, key, w, h);
    clock_gettime(CLOCK_MONOTONIC, &t0);
    r = pack_get_1(kind, key, w, h);
    if (pack_load_n != before) { clock_gettime(CLOCK_MONOTONIC, &t1); pack_load_ms += (t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6; }
    return r;
}
/* load one entry's picture (from pictures.bin or its PNG); any thread */
static void entry_load(entry_t *e, int kind, uint32_t key, int w, int h)
{
    if (e->boff >= 0) {                                /* from pictures.bin */
        size_t outn = 0; uint8_t *px; int side = 8 * pack_scale, i;
        static const uint8_t shade[5] = {255, 192, 128, 77, 41};
        px = e->blen > 2 ? inflate_raw(bundle + e->boff + 2, e->blen - 2, &outn) : NULL;   /* (after zlib's 2 bytes) */
        if (px && outn == (size_t)(side * side) && w == 8 && h == 8 && (e->rgba = (uint8_t *)malloc(outn * 4))) {
            for (i = 0; i < side * side; i++) {
                uint8_t v = px[i], *o = e->rgba + 4 * i;
                if (v == 0xFF) { o[0] = o[1] = o[2] = o[3] = 0; }
                else if (v == 0xFE) { o[0] = 0; o[1] = 64; o[2] = 255; o[3] = 255; }
                else { o[0] = (uint8_t)((v & 15) * 17); o[1] = shade[(v >> 4) < 5 ? v >> 4 : 2]; o[2] = 0; o[3] = 255; }
            }
        }
        free(px);
    } else {                                           /* its PNG */
        char path[1400], fn[64]; int iw, ih, n; uint8_t *p;
        if (kind == PACK_PIC && (key >> 16)) snprintf(fn, sizeof fn, "g2pic_%02u_%u.png", key & 0xFFFF, (key >> 16) - 1);
        else snprintf(fn, sizeof fn, KIND_FMT[kind], key);
        snprintf(path, sizeof path, "%s/%s", pack_dir, fn);
        if (e->zm >= 0) { size_t zl = 0; int own = 0; const uint8_t *zb = zmem_get(e->zm, &zl, &own);
            p = zb && zl < 0x7FFFFFFF ? stbi_load_from_memory(zb, (int)zl, &iw, &ih, &n, 4) : NULL;
            if (own) free((void *)zb); }
        else p = stbi_load(path, &iw, &ih, &n, 4);
        if (p && iw == w * pack_scale && ih == h * pack_scale) e->rgba = p;
        else if (p) { stbi_image_free(p); fprintf(stderr, "pack: %s is %dx%d, not %dx%d -- skipped\n", path, iw, ih, w * pack_scale, h * pack_scale); }
    }
}
#ifdef G4_SDL
static int SDLCALL preload_main(void *arg)
{
    int k;
    (void)arg;
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
    for (k = 0; k < n_entries; k++) {
        entry_t *e = &entries[k]; unsigned char z = 0;
        if (e->kind != PACK_TILE && e->kind != PACK_SPRITE) continue;
        if (est[k].compare_exchange_strong(z, 1)) { entry_load(e, e->kind, e->key, 8, 8); est[k].store(2, std::memory_order_release); }
    }
    pack_preload_done_ms = (unsigned)SDL_GetTicks() | 1;   /* (the frame log says when) */
    return 0;
}
#endif
static const uint8_t *pack_get_1(int kind, uint32_t key, int w, int h)
{
    int lo = 0, hi = n_entries - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2; entry_t *e = &entries[mid];
        int c = e->kind != kind ? (e->kind < kind ? -1 : 1) : (e->key < key ? -1 : e->key > key);
        if (!c) {
            unsigned char v = est[mid].load(std::memory_order_acquire), z = 0;
            if (v == 2) return e->rgba;
            if (v == 0 && est[mid].compare_exchange_strong(z, 1)) {   /* the first time it is needed: load it here */
                entry_load(e, kind, key, w, h); pack_load_n++;
                est[mid].store(2, std::memory_order_release);
                return e->rgba;
            }
            while (est[mid].load(std::memory_order_acquire) != 2) {}   /* the thread is loading it: a moment */
            return e->rgba;
        }
        if (c < 0) lo = mid + 1; else hi = mid - 1;
    }
    if (kind == PACK_SPRITE && pack_palette) return pack_get_1(PACK_TILE, key, w, h);   /* palette packs: one picture serves both */
    return NULL;
}
const uint8_t *pack_tile(uint32_t key) { return pack_get(PACK_TILE, key, 8, 8); }
static int has_entry(int kind, uint32_t key);
int pack_has(uint32_t key) { return has_entry(PACK_TILE, key) || has_entry(PACK_SPRITE, key); }   /* tile or sprite */
static int has_entry(int kind, uint32_t key)
{
    int lo = 0, hi = n_entries - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2; entry_t *e = &entries[mid];
        int c = e->kind != kind ? (e->kind < kind ? -1 : 1) : (e->key < key ? -1 : e->key > key);
        if (!c) return 1;
        if (c < 0) lo = mid + 1; else hi = mid - 1;
    }
    return 0;
}
const uint8_t *pack_pic_anim(uint32_t id, int w, int h, long frame)   /* frames 0, 1, 2... if the pack has them */
{
    static uint32_t ids[64]; static int counts[64], n_ids;
    int k, n = -1;
    for (k = 0; k < n_ids; k++) if (ids[k] == id) { n = counts[k]; break; }
    if (n < 0) {                                         /* count them once */
        n = 0; while (n < 255 && has_entry(PACK_PIC, id | (uint32_t)(n + 1) << 16)) n++;
        if (n_ids < 64) { ids[n_ids] = id; counts[n_ids] = n; n_ids++; }
    }
    if (n > 0) {
        const uint8_t *p = pack_get(PACK_PIC, id | (uint32_t)((frame / pack_frame_ticks) % n + 1) << 16, w, h);
        if (p) return p;
    }
    return pack_get(PACK_PIC, id, w, h);
}
void pack_dump_open(const char *dir) { snprintf(dump_dir, sizeof dump_dir, "%s", dir); pack_dumping = 1; }
static int dumped_has(uint32_t k)                     /* remember (sorted) what was written */
{
    int lo = 0, hi = n_dumped - 1;
    while (lo <= hi) { int mid = (lo + hi) / 2; if (dumped[mid] == k) return 1; if (dumped[mid] < k) lo = mid + 1; else hi = mid - 1; }
    if (n_dumped == cap_dumped) { cap_dumped = cap_dumped ? cap_dumped * 2 : 1024; dumped = (uint32_t *)realloc(dumped, sizeof *dumped * (size_t)cap_dumped); }
    memmove(dumped + lo + 1, dumped + lo, sizeof *dumped * (size_t)(n_dumped - lo)); dumped[lo] = k; n_dumped++;
    return 0;
}
void pack_dump_kind(int kind, uint32_t key, const uint8_t *pattern, const uint32_t pal_rgb[16])
{
    int i; uint8_t px[8 * 8 * 4]; char path[1400], fn[64];
    if (dumped_has(key ^ (uint32_t)kind * 0x9E3779B9u)) return;
    for (i = 0; i < 64; i++) {
        int v = (pattern[i >> 1] >> ((i & 1) ? 0 : 4)) & 15; uint32_t c = pal_rgb[v];
        px[4 * i] = (uint8_t)(c >> 16); px[4 * i + 1] = (uint8_t)(c >> 8); px[4 * i + 2] = (uint8_t)c; px[4 * i + 3] = v ? 255 : 0;
    }
    snprintf(fn, sizeof fn, KIND_FMT[kind], key);
    snprintf(path, sizeof path, "%s/%s", dump_dir, fn);
    stbi_write_png(path, 8, 8, 4, px, 8 * 4);
}
void pack_dump(uint32_t key, const uint8_t *pattern, const uint32_t pal_rgb[16]) { pack_dump_kind(PACK_TILE, key, pattern, pal_rgb); }
void pack_dump_pic(int id, int w, int h, const uint8_t *rgba)   /* a Gauntlet II picture, whole */
{
    char path[1400], fn[64];
    if (dumped_has((uint32_t)id ^ 2u * 0x9E3779B9u)) return;
    snprintf(fn, sizeof fn, KIND_FMT[PACK_PIC], (unsigned)id);
    snprintf(path, sizeof path, "%s/%s", dump_dir, fn);
    stbi_write_png(path, w, h, 4, rgba, w * 4);
}
void pack_dump_attract(uint32_t key, int w, int h, const uint32_t *xrgb)   /* a still attract screen, whole */
{
    char path[1400], fn[64]; uint8_t *px; int i;
    if (dumped_has(key ^ 3u * 0x9E3779B9u)) return;
    px = (uint8_t *)malloc((size_t)w * h * 4);
    if (!px) return;
    for (i = 0; i < w * h; i++) { px[4 * i] = (uint8_t)(xrgb[i] >> 16); px[4 * i + 1] = (uint8_t)(xrgb[i] >> 8); px[4 * i + 2] = (uint8_t)xrgb[i]; px[4 * i + 3] = 255; }
    snprintf(fn, sizeof fn, KIND_FMT[PACK_ATTRACT], key);
    snprintf(path, sizeof path, "%s/%s", dump_dir, fn);
    stbi_write_png(path, w, h, 4, px, w * 4);
    free(px);
}
void pack_dump_shape(int id, int w, int h, const uint8_t *rgba)   /* a drawn shape, as seen so far (rewritten as it fills in) */
{
    char path[1400], fn[64];
    snprintf(fn, sizeof fn, KIND_FMT[PACK_PIC], (unsigned)id);
    snprintf(path, sizeof path, "%s/%s", dump_dir, fn);
    stbi_write_png(path, w, h, 4, rgba, w * 4);
}
