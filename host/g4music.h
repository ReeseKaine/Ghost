/* g4music.h -- player-supplied MP3 music (see g4music.cpp) */
#ifndef G4MUSIC_H
#define G4MUSIC_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {                       /* (C names: the Python tests and C libraries link to them) */
#endif
typedef struct { int16_t *pcm; uint64_t frames; int channels; unsigned rate; int loop; uint64_t loop_at; int gain; } music_track;
/* gain: of 256, 0 = the player-MP3 default (audio_music_gain) */
int music_decode(const char *path, music_track *t);   /* 1 = loaded; 0 = no file or not an MP3 */
int music_extracted(const char *path, int track, music_track *t);   /* from a g4_music.bin (g4extract.cpp); 1 = found */
int music_to_wav(const char *bin, const char *dir);   /* --music-wav: each track as a WAV */
/* MUSIC SETS (user 2026-12-09): a set = a folder of MP3s inside "music" next to the game. Set names as stored in
   launcher.cfg (music_set=): "original" = no MP3s (the game's own music), "" = the MP3s straight in "music" (the old
   way, and the default), else a subfolder's name. music_sets lists the choices (original first, then "" when "music"
   holds any MP3, then the subfolders, sorted); music_set_label is what menus show. */
int music_sets(const char *base, char names[][128], int max);
const char *music_set_label(const char *set);
void music_track_free(music_track *t);
#ifdef __cplusplus
}
#endif
#endif
