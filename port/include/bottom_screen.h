// SPDX-License-Identifier: GPL-3.0-or-later
// Metroid Fusion 3DS — the touch screen: MAPA, SAMUS and MENU pages in the
// look of the game's own pause screen (port/src/bottom_screen.c).
//
// The game's thread feeds it touches and buttons and takes a snapshot of what
// to show; any other thread can then draw that snapshot.
#ifndef BOTTOM_SCREEN_H
#define BOTTOM_SCREEN_H

#include <stdbool.h>
#include <stdint.h>

#define PORT_BOTTOM_W 320
#define PORT_BOTTOM_H 240

enum {
    PORT_PICTURE_WIDE,   // more of the room on the sides: the whole screen
    PORT_PICTURE_SCALED, // the GBA's picture, 360x240
    PORT_PICTURE_PIXELS, // the GBA's picture, 240x160
    PORT_PICTURE_COUNT
};
#define PORT_PICTURE_WIDE_W 268 // 402 pixels when enlarged 1.5 times

typedef struct PortBottomSettings {
    int spoilers;    // show every room of the map
    int picture;     // top screen, one of PORT_PICTURE_*
    int volume;      // 0-10
    int swapButtons; // A shoots and B jumps
    int armToggle;   // R switches missiles on and off instead of being held
    int hudBelow;    // energy, missiles and map only on the touch screen
    int language;    // of the game's texts, one of PORT_LANGUAGE_*
} PortBottomSettings;

extern PortBottomSettings gPortBottomSettings;

// Once per frame. x, y only matter while held.
void Port_BottomTouch(bool held, int x, int y);
// Buttons while the game is paused (PORT_KEY_*): the D-pad moves the map, L
// and R change page.
void Port_BottomKeys(uint16_t down, uint16_t held);
void Port_BottomSetPaused(bool paused);
void Port_BottomSetClock(int hours, int minutes);
void Port_BottomSetInfo(const char* version, const char* console);
// Adds or removes R from the game's buttons, for the missile and power bomb
// switches.
uint16_t Port_BottomGameKeys(uint16_t keys);
// True once after a setting changed (to save them).
bool Port_BottomSettingsChanged(void);

// ---- save states (MENU > ESTADOS SALVOS) ----
// The host keeps the files; this side shows them and says what was asked for.
enum { PORT_STATE_READY, PORT_STATE_OTHER_VERSION, PORT_STATE_WRITING, PORT_STATE_FAILED };
typedef struct PortStateInfo {
    int id;    // of the file; the number shown is the place in the list
    int state; // PORT_STATE_READY...
    int area;  // -1: not in a room
    int energy, maxEnergy, missiles, maxMissiles, powerBombs, maxPowerBombs;
    int hours, minutes;                           // of the game
    int year, month, day, clockHours, clockMinutes; // when it was made
    char version[16];
} PortStateInfo;

#define PORT_STATE_SHOT_W 200
#define PORT_STATE_SHOT_H 120

typedef enum PortStateAction {
    PORT_STATE_ACTION_NONE,
    PORT_STATE_ACTION_NEW,
    PORT_STATE_ACTION_OPEN, // it will be shown in full: needs Port_BottomSetStateShot
    PORT_STATE_ACTION_LOAD,
    PORT_STATE_ACTION_OVERWRITE,
    PORT_STATE_ACTION_DELETE,
} PortStateAction;

// What was asked for since the last call, and the state's id.
PortStateAction Port_BottomStateAction(int* id);
// The list, newest first. It must stay there; call again after changing it.
void Port_BottomSetStates(const PortStateInfo* list, int count);
// The picture of the state shown in full: RGB565, or NULL if there is none.
void Port_BottomSetStateShot(const uint16_t* pixels);
// Back to the map, once a state was loaded.
void Port_BottomStateLoaded(void);

// Keeps what the screen should show now. False if it is what it shows already.
// Not while Port_BottomDraw runs.
bool Port_BottomSnapshot(void);
// Draws the last snapshot: ABGR8888, 320x240.
void Port_BottomDraw(uint32_t* pixels, int pitch);

// The sign shown over the paused game: ABGR8888, opaque, at most 256 wide.
// Returns its width.
#define PORT_BOTTOM_PAUSED_H 48
int Port_BottomPausedText(uint32_t* pixels, int pitch);
// The same for the question asked before skipping the story, in the game's language.
#define PORT_BOTTOM_SKIP_H 72
int Port_BottomSkipText(uint32_t* pixels, int pitch);

#endif // BOTTOM_SCREEN_H
