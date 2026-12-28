// SPDX-License-Identifier: GPL-3.0-or-later
// Included before every file of the GPU renderer, which comes from the Zero
// Mission 3DS port (tinaut1986/mzm): gives it Metroid Fusion's emulated video
// memory, and neutral values for the Zero Mission variables it looks at, so
// none of its special cases for that game's scenes is ever taken.
#ifndef MF_SHIM_H
#define MF_SHIM_H

#include <stdbool.h>
#include <stdint.h>

extern uint8_t gPortIo[], gPortVram[], gPortPalram[], gPortOam[];
#define gIoMem gPortIo
#define gVram gPortVram
#define gBgPltt gPortPalram
#define gObjPltt (gPortPalram + 0x200)
#define gOamMem gPortOam

// Never read for real: every user is behind a stub that says no (mf_glue.c).
extern uint8_t gMzmNoMemory[];
#define gEwram gMzmNoMemory

enum { MZM_NO_GAME_MODE = 2 }; // a mode the renderer has no special case for
#define gMainGameMode MZM_NO_GAME_MODE
#define gSubGameMode1 0
#define gCurrentArea 0
#define gCurrentRoom 0

// Variables with the same name in both games, or only in Zero Mission.
#define gSamusOnTopOfBackgrounds mzm_gSamusOnTopOfBackgrounds
#define gCurrentCutscene mzm_gCurrentCutscene
#define gCurrentPowerBomb mzm_gCurrentPowerBomb
#define gCurrentRoomEntry mzm_gCurrentRoomEntry
#define gTilemapAndClipPointers mzm_gTilemapAndClipPointers
#define gBgPointersAndDimensions mzm_gBgPointersAndDimensions
#define gBg0XPosition mzm_gBg0XPosition
#define gBg0YPosition mzm_gBg0YPosition
#define gBg1XPosition mzm_gBg1XPosition
#define gBg1YPosition mzm_gBg1YPosition
#define gBg2XPosition mzm_gBg2XPosition
#define gBg2YPosition mzm_gBg2YPosition

// Scroll of each BG on each of the 160 lines, NULL while it is the same on all
// of them; the backdrop colour likewise. Set by main_3ds.c for each picture.
extern const int16_t* gMfLineH[4];
extern const int16_t* gMfLineV[4];
extern const uint16_t* gMfLineBackdrop;
// WIN1H of each line (0 where WIN1V leaves the line out), when it doesn't cover
// the whole screen.
extern const uint16_t* gMfLineWin1;
// WININ's byte for it: 0x49, or 0x48 when it is WIN0 (Samus' nervous system).
extern int gMfLineWinIn;

// Whether the OBJ window (sprites whose shape is a window) says what is seen where.
extern bool gMfObjWindow;

// Whether the picture is of the game being played (not a cutscene or a menu).
extern bool gMfInPlay;

void Port_DebugLog_Note(const char* text);

#endif // MF_SHIM_H
