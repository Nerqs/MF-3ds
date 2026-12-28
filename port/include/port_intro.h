// SPDX-License-Identifier: GPL-3.0-or-later
// Metroid Fusion 3DS — skipping the story of a new game (port/game/intro_skip.c).
#ifndef PORT_INTRO_H
#define PORT_INTRO_H

// Whether the story is being told, and can be skipped.
int Port_IntroPlaying(void);
// Ends it as its last scene does: black, the file saved, then the station.
// Between two frames only (Port_HostFrameBoundary).
void Port_IntroSkip(void);
// Development: goes on from another scene (2-11 of NewFileIntroHandler) and stage of it.
void Port_IntroSetStage(int scene, int stage);

#endif // PORT_INTRO_H
