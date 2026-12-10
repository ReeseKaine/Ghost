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
typedef struct { uint32_t key; int kind, loaded, w, h; uint8_t *rgba; long boff; uint32_t blen; } entry_t;   /* boff >= 0: in pictures.bin */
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

int pack_open(const char *base, const char *name)
{
    char path[1400], line[256]; FILE *f; DIR *d; struct dirent *de; int cap = 0, k;
    snprintf(pack_dir, sizeof pack_dir, "%spacks/%s", base, name);
    pack_scale = 1;
    snprintf(path, sizeof path, "%s/pack.txt", pack_dir);
    if ((f = fopen(path, "r"))) {
        while (fgets(line, sizeof line, f)) {
            int s;
            if (sscanf(line, " scale = %d", &s) == 1 && s >= 1 && s <= 8) pack_scale = s;
            if (sscanf(line, " frame_ticks = %d", &s) == 1 && s >= 1 && s <= 600) pack_frame_ticks = s;
            if (strstr(line, "colours") && strstr(line, "palette")) pack_palette = 1;
        }
        fclose(f);
    }
    if (!(d = opendir(pack_dir))) { fprintf(stderr, "pack: %s not found\n", pack_dir); pack_scale = 0; return 0; }
    while ((de = readdir(d))) {
        unsigned key, fr; int kind; char back[64];
        if (sscanf(de->d_name, "tile_%8x.png", &key) == 1) kind = PACK_TILE;
        else if (sscanf(de->d_name, "sprite_%8x.png", &key) == 1) kind = PACK_SPRITE;
        else if (sscanf(de->d_name, "attract_%8x.png", &key) == 1) kind = PACK_ATTRACT;
        else if (sscanf(de->d_name, "g2pic_%u_%u.png", &key, &fr) == 2 && key < 0x10000 && fr < 255) {   /* a frame */
            snprintf(back, sizeof back, "g2pic_%02u_%u.png", key, fr);
            if (strcmp(back, de->d_name)) continue;
            key |= (fr + 1) << 16; kind = PACK_PIC;
            goto add;
        }
        else if (sscanf(de->d_name, "g2pic_%u.png", &key) == 1) kind = PACK_PIC;
        else continue;
        snprintf(back, sizeof back, KIND_FMT[kind], key);
        if (strcmp(back, de->d_name)) continue;           /* exactly the expected spelling */
    add:
        if (n_entries == cap) { cap = cap ? cap * 2 : 256; entries = (entry_t *)realloc(entries, sizeof *entries * (size_t)cap); }
        entries[n_entries].key = key; entries[n_entries].kind = kind; entries[n_entries].loaded = 0; entries[n_entries].rgba = NULL; n_entries++;
    }
    closedir(d);
    for (k = 0; k < n_entries; k++) entries[k].boff = -1;
    qsort(entries, (size_t)n_entries, sizeof *entries, cmp_entry);
    /* pictures.bin: many palette-pack pictures in one file (g4upscale.cpp writes it): "G4PB", u32 version 1, u32 count,
       count x (u32 key, u32 kind, u32 offset, u32 length; little-endian), then each picture zlib-compressed: (8 x scale)
       squared bytes, one per pixel: 0xFF see-through, 0xFE shadow, else colour number (low 4 bits) + shade step (high:
       0-4, 2 = as is). A PNG of the same name wins. */
    snprintf(path, sizeof path, "%s/pictures.bin", pack_dir);
    if ((f = fopen(path, "rb"))) {
        long sz; fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
        free(bundle); bundle = (uint8_t *)malloc((size_t)sz > 0 ? (size_t)sz : 1); bundle_n = 0;
        if (bundle && sz > 12 && fread(bundle, 1, (size_t)sz, f) == (size_t)sz && !memcmp(bundle, "G4PB", 4)) {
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
                entries[n_entries].boff = (long)off; entries[n_entries].blen = len; n_entries++;
            }
            #undef LE32
            qsort(entries, (size_t)n_entries, sizeof *entries, cmp_entry);
        }
        fclose(f);
    }
    fprintf(stderr, "pack: %s, scale %d, %d pictures\n", name, pack_scale, n_entries);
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
        p = stbi_load(path, &iw, &ih, &n, 4);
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
