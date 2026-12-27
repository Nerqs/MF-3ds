// SPDX-License-Identifier: GPL-3.0-or-later
// Metroid Fusion 3DS — the save states on the SD card (states.c).
#ifndef STATES_H
#define STATES_H

#include <stdbool.h>
#include <stdint.h>

void States_Init(void);
// Waits for the last one to be on the card.
void States_Exit(void);
// The picture a new state gets: the top screen as it is now. While the game
// is paused the screen has the sign on it, so it is kept from before.
void States_KeepPicture(void);
// At a frame boundary: does what the touch screen asked for. True if the
// machine is now another one (a state was loaded). `paused`: use the picture
// States_KeepPicture kept.
bool States_Update(bool paused);

#endif // STATES_H
