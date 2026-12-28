/* SPDX-License-Identifier: GPL-3.0-or-later
 * Metroid Fusion 3DS — where the tanks of each area are, for the map of the
 * touch screen. No libc or game headers here: both sides include it. */
#ifndef PORT_TANK_MAP_H
#define PORT_TANK_MAP_H

#define PORT_TANK_MAP_MAX 32 /* in one area; the game has at most 21 */

struct PortTankSpot {
    unsigned char cellX, cellY; /* on the 32x32 map */
    unsigned char type;         /* PORT_TANK_* of port/platform.h */
    unsigned char taken;
};

/* Reads every room's blocks in the player's ROM, once. Any thread. */
void Port_FindTanks(void);

/* The tanks of an area 0-6, with what this file has taken; 0 until they were
 * looked for. Only during play, from the game's thread. */
int Port_AreaTanks(int area, struct PortTankSpot spots[PORT_TANK_MAP_MAX]);

#endif /* PORT_TANK_MAP_H */
