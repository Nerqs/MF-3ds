// SPDX-License-Identifier: GPL-3.0-or-later
// Metroid Fusion 3DS — game side of the bottom screen (port/src/bottom_screen.c):
// where the pause screen's graphics and texts are, and the maps of the areas.
#include "types.h"
#include "globals.h"
#include "macros.h"
#include "minimap.h"
#include "oam.h"

#include "data/text_data.h"
#include "data/menus/pause_debug.h"
#include "data/menus/pause_screen_map_data.h"
#include "navigation.h"
#include "pause_screen.h"

#include "constants/connection.h"

#include "structs/event.h"
#include "structs/minimap.h"

#include "../include/bottom_art.h"

void Port_BottomArt(struct PortBottomArt* pArt)
{
    pArt->gfxLz = sPauseScreenStatusGfx;
    pArt->frameLz = sPauseScreenTilemap_e954;
    pArt->statusLz = sPauseScreenTilemap_f104;
    pArt->basePal = sPauseScreenBgPal_Base;
    pArt->statusPal = sPauseScreenBgPal_Status;
    pArt->objGfxLz = sPauseScreenObjGfx;
    pArt->objPal = sPauseScreenObjPal;
    pArt->mapTiles = sMinimapTilesGfx;
    pArt->font = sCharactersGfx;
    pArt->fontWidths = sCharacterWidths;
    pArt->fontWidthCount = ARRAY_SIZE(sCharacterWidths);
}

const unsigned short* Port_PauseSprite(int id, int frame)
{
    const struct FrameData* pFrames = sPauseScreenOamFramePointers[id];
    s32 count;

    for (count = 0; pFrames[count].timer != 0; count++)
        ;
    return pFrames[count != 0 ? frame % count : 0].pFrame;
}

int Port_SecuritySprite(int level, int open)
{
    return sPauseScreenSecurityOam[(level - 1) * 2 + 1] + open;
}

const unsigned short* Port_ObjectiveText(void)
{
    if (gLanguage < 0)
        return NULL;
    return sPauseScreenTextPointers[gLanguage][gEventCounter];
}

void Port_AreaMap(int area, unsigned short* known, unsigned short* all)
{
    static u16 sSaved[MINIMAP_SIZE];
    s32 i;

    // The game's functions work on its own buffer: lend it, then put it back.
    for (i = 0; i < MINIMAP_SIZE; i++)
        sSaved[i] = gMinimapData_Visited[i];
    GetMinimapData(area, gMinimapData_Visited);
    for (i = 0; i < MINIMAP_SIZE; i++)
        all[i] = gMinimapData_Visited[i];
    MinimapSetVisitedTilesAndCollectedItems(area);
    for (i = 0; i < MINIMAP_SIZE; i++) {
        known[i] = gMinimapData_Visited[i];
        gMinimapData_Visited[i] = sSaved[i];
    }
}
