/* g4net.h -- online play (lockstep input exchange), see g4net.cpp */
#ifndef G4NET_H
#define G4NET_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {                       /* (C names: the Python tests and C libraries link to them) */
#endif
extern int net_active, net_player, net_players, net_delay, net_teamplayer, net_seat[4];
extern void (*net_idle)(void);
extern int net_delay_fixed;                    /* --delay given */
#define NET_UPG 32                             /* shop upgrade bytes per player (g4mods.cpp "SHOP") */
extern uint8_t net_upg_mine[NET_UPG], net_upg[4][NET_UPG];
void net_host(int port, int players, uint32_t rom_hash);    /* blocks until everyone has joined */
void net_join(const char *host, int port, uint32_t rom_hash, int seat);   /* seat 1-3 asked for (0 any) */
void net_fine_timing(void);   /* Windows: 1 ms timer, no background slow-down (call once at start) */
void net_frame(long frame, uint8_t local, uint8_t local_data, uint8_t held[4], uint8_t data[4]); /* send ours, wait for
                                                            everyone's (+ a data byte a player: a loaded save, g4mods) */
void net_hash(long frame, uint32_t h);                      /* every 60 frames: state check */
/* the lobby (g4net.cpp) */
int  lobby_host_open(int port, uint32_t rom_hash);
int  lobby_join_open(const char *host, int port, uint32_t rom_hash);
int  lobby_poll(void);             /* 0 waiting, 1 GO (joiner), -1 refused (ROM), -2 lost, -3 full */
void lobby_want(int seat);
int  lobby_go(void);               /* host: returns the players */
void lobby_close(void);
int  lobby_seats(void), lobby_my(void), lobby_players(void);
int  lobby_local_addrs(char out[][16], int max);   /* this computer's IPv4 addresses, best first */
#ifdef __cplusplus
}
#endif
#endif
