/* nesquest.h -- GAUNTLET III (the NES quest): the five Labyrinths as the user planned them
   (levels/gauntlet3/labyrinthN_*.txt, 2026-11-27). Shared by the level-file builder (g2levels.cpp
   data_nes_levels) and the game (g4mods.cpp). Each stage: the NES room (1-104), or NQ_G1 + n for
   arcade Gauntlet maze n (from the Gauntlet 4 ROM), or NQ_BOSS for a Gauntlet IV boss chamber;
   the kind; and the look in Gauntlet II style numbers (wall type, wall colour, floor type, floor
   colour; wall type NQ_INVISIBLE = walls not drawn). The boss room always closes a Labyrinth. */
#ifndef NESQUEST_H
#define NESQUEST_H

#define NQ_G1        1000                  /* + n: arcade Gauntlet maze n */
#define NQ_BOSS      2000
#define NQ_INVISIBLE 99
enum { NQ_ROOM, NQ_TREASURE, NQ_CLUE, NQ_BOSSROOM };
enum { NQ_DRAGON_RED, NQ_DRAGON_GREEN, NQ_DRAGON_YELLOW, NQ_DRAGON_BLUE, NQ_DRAGON_GOLD };

typedef struct { short room; unsigned char kind, wall, wall_col, floor, floor_col; } nq_stage_t;
typedef struct {
    const char *name;
    int box;                               /* the hub doorway's area (0x1B0A): 0 Earth 1 Water 2 Fire 3 Wind 4 Castle */
    int boss_area;                         /* whose boss chamber closes it (Gauntlet IV tower top) */
    int dragon;                            /* NQ_DRAGON_* */
    int first;                             /* the number of its first stage (the NES map numbering) */
    int count;
    nq_stage_t stage[24];
} nq_labyrinth;

#define R(m, k, wt, wc, ft, fc) { m, NQ_##k, wt, wc, ft, fc }
static const nq_labyrinth nq_labs[5] = {
    { "COURT", 2, 2, NQ_DRAGON_RED, 1, 19, {
        R(1, ROOM, 1, 7, 3, 0), R(2, ROOM, 1, 9, 1, 5), R(3, ROOM, 1, 14, 6, 6), R(4, TREASURE, 1, 4, 3, 9),
        R(5, ROOM, 4, 12, 3, 13), R(6, ROOM, 4, 8, 1, 10), R(7, ROOM, 4, 6, 7, 12), R(8, TREASURE, 1, 4, 3, 9),
        R(9, ROOM, 1, 2, 3, 1), R(10, ROOM, 1, 2, 6, 8), R(11, ROOM, 1, 13, 6, 6), R(12, ROOM, 1, 12, 3, 13),
        R(13, TREASURE, 1, 4, 3, 9), R(14, ROOM, 2, 14, 7, 7), R(15, ROOM, 2, 14, 1, 0), R(19, TREASURE, 1, 4, 3, 9),
        R(17, ROOM, 1, 9, 3, 11), R(18, ROOM, 1, 14, 5, 7), R(NQ_BOSS, BOSSROOM, 1, 8, 1, 13) } },
    { "FOREST", 0, 0, NQ_DRAGON_GREEN, 20, 22, {
        R(20, ROOM, 8, 7, 6, 1), R(21, ROOM, 8, 7, 2, 12), R(22, ROOM, 8, 3, 4, 1), R(23, ROOM, 14, 3, 7, 12),
        R(24, TREASURE, 2, 14, 8, 9), R(25, ROOM, 8, 3, 2, 6), R(33, ROOM, 14, 14, 0, 4), R(27, ROOM, 8, 7, 1, 3),
        R(28, ROOM, 8, 7, 6, 6), R(29, TREASURE, 2, 14, 8, 9), R(30, ROOM, 14, 7, 7, 1), R(31, ROOM, 2, 7, 2, 1),
        R(32, ROOM, 14, 3, 4, 6), R(41, TREASURE, 2, 14, 8, 9), R(34, ROOM, 14, 3, 6, 12), R(35, ROOM, 8, 3, 7, 3),
        R(36, TREASURE, 2, 14, 8, 9), R(37, ROOM, 14, 7, 2, 6), R(38, ROOM, 14, 7, 1, 12), R(39, ROOM, 14, 3, 4, 1),
        R(40, ROOM, 14, 7, 6, 3), R(NQ_BOSS, BOSSROOM, 8, 7, 2, 4) } },
    { "DUNGEON", 3, 3, NQ_DRAGON_YELLOW, 42, 21, {
        R(42, ROOM, 4, 14, 2, 0), R(43, ROOM, 1, 7, 4, 13), R(49, TREASURE, 1, 7, 3, 3), R(45, ROOM, 4, 9, 4, 11),
        R(44, ROOM, 4, 14, 5, 13), R(47, ROOM, 2, 12, 2, 13), R(48, ROOM, 2, 10, 4, 6), R(49, TREASURE, 1, 7, 3, 3),
        R(50, ROOM, 4, 14, 6, 0), R(51, ROOM, 4, 14, 2, 5), R(52, ROOM, 4, 14, 4, 13), R(53, ROOM, 2, 10, 3, 1),
        R(59, ROOM, 2, 14, 5, 0), R(55, TREASURE, 1, 7, 3, 3), R(56, ROOM, 2, 12, 6, 13), R(57, ROOM, 2, 14, 2, 11),
        R(58, ROOM, 4, 9, 5, 5), R(62, TREASURE, 1, 7, 3, 3), R(60, ROOM, 4, 14, 3, 0), R(61, ROOM, 2, 6, 2, 0),
        R(NQ_BOSS, BOSSROOM, 4, 9, 1, 9) } },
    { "WATER", 1, 1, NQ_DRAGON_BLUE, 63, 16, {
        R(63, ROOM, NQ_INVISIBLE, 0, 4, 5), R(64, ROOM, NQ_INVISIBLE, 0, 5, 11), R(65, ROOM, NQ_INVISIBLE, 0, 4, 7),
        R(75, ROOM, 4, 5, 4, 5), R(67, TREASURE, 4, 14, 2, 9), R(68, ROOM, 11, 2, 5, 0), R(69, ROOM, 11, 13, 4, 13),
        R(70, ROOM, 4, 12, 5, 7), R(71, TREASURE, 4, 14, 2, 9), R(72, ROOM, 4, 13, 2, 7), R(73, ROOM, NQ_INVISIBLE, 0, 5, 5),
        R(74, ROOM, 4, 13, 3, 0), R(78, TREASURE, 4, 14, 2, 9), R(76, ROOM, 4, 12, 4, 13), R(77, ROOM, 4, 6, 5, 11),
        R(NQ_BOSS, BOSSROOM, 2, 13, 1, 11) } },
    { "VAULT", 4, 4, NQ_DRAGON_GOLD, 79, 23, {
        R(79, ROOM, 2, 4, 3, 13), R(80, ROOM, 4, 12, 6, 9), R(95, ROOM, 11, 13, 6, 6), R(82, ROOM, 4, 14, 3, 5),
        R(83, TREASURE, 2, 7, 1, 9), R(84, ROOM, 6, 4, 3, 13), R(85, ROOM, 1, 9, 1, 10), R(86, ROOM, 6, 4, 1, 0),
        R(87, ROOM, 6, 4, 3, 5), R(88, TREASURE, 2, 7, 1, 9), R(89, ROOM, 6, 4, 6, 13), R(NQ_G1 + 17, ROOM, 2, 6, 3, 0),
        R(91, ROOM, 6, 4, 3, 9), R(92, TREASURE, 2, 7, 1, 9), R(93, ROOM, 6, 4, 1, 13), R(94, ROOM, 6, 4, 6, 5),
        R(81, CLUE, 4, 9, 3, 11), R(96, ROOM, 4, 14, 1, 13), R(97, ROOM, 2, 7, 3, 9), R(98, ROOM, NQ_INVISIBLE, 0, 3, 14),
        R(99, ROOM, 6, 4, 1, 5), R(100, ROOM, 6, 11, 3, 13), R(NQ_BOSS, BOSSROOM, 3, 11, 3, 12) } },
};
#undef R
#endif
