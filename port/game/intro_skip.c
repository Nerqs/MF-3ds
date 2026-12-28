// SPDX-License-Identifier: GPL-3.0-or-later
// Metroid Fusion 3DS — skipping the story of a new game (NewFileIntroHandler
// in src/new_file_intro.c), the way the game skips its opening (IntroHandler).
#include "types.h"
#include "globals.h"
#include "gba.h"
#include "macros.h"
#include "audio_wrappers.h"
#include "music_wrappers.h"

#include "constants/game_state.h"

#include "structs/cutscene.h"
#include "structs/intro.h"

#include "../include/port_intro.h"

enum {
    INTRO_FIRST_STAGE = 1,
    INTRO_LAST_STAGE = 11, // landing on the station
    INTRO_END = 12,        // fades to black, saves the file and ends
};

s32 Port_IntroPlaying(void)
{
    return gMainGameMode == GAME_MODE_FILE_SELECT_OR_INTRO && gSubGameMode2 == 1 &&
           gSubGameMode1 >= INTRO_FIRST_STAGE && gSubGameMode1 <= INTRO_LAST_STAGE;
}

void Port_IntroSkip(void)
{
    // A fade to black or from it goes on from where it is.
    if ((READ_16(REG_BLDCNT) & BLDCNT_BRIGHTNESS_DECREASE_EFFECT) != BLDCNT_BRIGHTNESS_DECREASE_EFFECT)
        gWrittenToBldy = 0;
    // Samus' nervous system: a window made line by line by an interrupt, which
    // the next scene would turn off. Without it there is nothing to fade.
    if (READ_16(REG_IE) & IF_HBLANK)
    {
        WRITE_16(REG_IME, FALSE);
        WRITE_16(REG_DISPSTAT, READ_16(REG_DISPSTAT) & ~DSTAT_IF_HBLANK);
        WRITE_16(REG_IE, READ_16(REG_IE) & ~IF_HBLANK);
        WRITE_16(REG_IME, TRUE);
        gWrittenToBldy = BLDY_MAX_VALUE;
    }
    WRITE_16(REG_BLDCNT, BLDCNT_SCREEN_FIRST_TARGET | BLDCNT_BRIGHTNESS_DECREASE_EFFECT);

    INTRO_DATA.unk_20E = 0;
    gSubGameMode1 = INTRO_END;
    FadeAllSounds(15);
    FadeMusic(15);
}

void Port_IntroSetStage(s32 scene, s32 stage)
{
    INTRO_DATA.stage = stage;
    INTRO_DATA.subStage = 0;
    INTRO_DATA.timer = 0;
    gSubGameMode1 = scene;
}
