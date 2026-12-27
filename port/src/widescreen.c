// SPDX-License-Identifier: GPL-3.0-or-later
// mf-android — widescreen (more of the room on the sides instead of bars).
//
// The game keeps running exactly as on the GBA: its camera, its 240 px
// screen and its logic don't change. Only the picture is wider: the PPU draws
// the GBA screen at column `origin` of a wider frame and keeps going on both
// sides (port/ppu: ws_origin, ws_obj). For that to show real room:
//
//   - the game side (port/game/widescreen.c) keeps the tilemap columns just
//     outside the GBA screen loaded, draws the sprites that are in the extra
//     columns and tags every OAM entry (room object, left/right HUD, banner);
//   - here, the frame is placed inside the part of the room the camera may
//     show (the room's scroll bounds): normally the GBA screen is centered,
//     near an edge the picture stops at the edge and the GBA screen slides
//     off-center, and where the area is narrower than the frame (vertical
//     shafts, boss rooms) it is centered with black on the sides. The HUD
//     sticks to the edges of what is shown.
//
// Frames outside the in-game loop (title, menus, map, cutscenes) are drawn at
// 240 px and centered; on the 3DS the opening, the title and the file select
// are wide too (SceneFrame), and the rest, that have nothing past the GBA
// screen, are drawn as wide as the frame (Port_WideStretched).
#include "port.h"

#include "../ppu/include/cpu/mode1.h"
#include "../ppu/include/virtuappu.h"

#ifdef __3DS__
// include/globals.h
extern short gMainGameMode;
enum { GAME_MODE_TITLE = 0, GAME_MODE_IN_GAME = 1, GAME_MODE_FILE_SELECT_OR_INTRO = 7 };
#endif

static int sWidth = GBA_SCREEN_WIDTH;

// Reported by the game for the frame being drawn.
static struct {
    bool set;
    uint8_t tags[128];
    int room; // -1: between two
    int cameraX, left, right;
} sFrame;

// Placement of the last wide frame (-1: the last frame wasn't wide).
static int sOrigin = -1;
static int sLastRoom, sLastCameraX, sLastLeft, sLastRight;
static int sSlide; // how far the placement still is from where it belongs
static bool sArriving; // in a new room, not there yet
static int sVisL, sVisR; // columns of the frame that show room

static uint32_t sWide[PORT_MAX_SCREEN_WIDTH * GBA_SCREEN_HEIGHT];

void Port_WideSetWidth(int width)
{
    if (width < GBA_SCREEN_WIDTH)
        width = GBA_SCREEN_WIDTH;
    if (width > PORT_MAX_SCREEN_WIDTH)
        width = PORT_MAX_SCREEN_WIDTH;
    width &= ~1;
    if (width != sWidth)
        sOrigin = -1;
    sWidth = width;
}

int Port_WideWidth(void)
{
    return sWidth;
}

void Port_WideReset(void)
{
    sOrigin = -1;
}

int Port_WideExtra(void)
{
    return (sWidth - GBA_SCREEN_WIDTH) / 2;
}

int Port_WideOrigin(void)
{
    return sOrigin >= 0 ? sOrigin : Port_WideExtra();
}

void Port_WideSetFrame(const unsigned char* oamTags, int room, int cameraX, int left, int right)
{
    memcpy(sFrame.tags, oamTags, sizeof(sFrame.tags));
    sFrame.room = room;
    sFrame.cameraX = cameraX;
    sFrame.left = left;
    sFrame.right = right;
    sFrame.set = true;
}

static int Clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

// Where the GBA screen goes in the wide frame, and which of its columns are room.
static void Place(void)
{
    const int w = sWidth;
    const int extra = (w - GBA_SCREEN_WIDTH) / 2;
    const int cam = sFrame.cameraX;
    // The area the camera may show always contains the GBA screen.
    int left = sFrame.left < cam ? sFrame.left : cam;
    int right = sFrame.right > cam + GBA_SCREEN_WIDTH ? sFrame.right : cam + GBA_SCREEN_WIDTH;
    int target;

    if (right - left >= w)
        target = Clamp(extra, cam + w - right, cam - left);
    else
        target = cam - left + (w - (right - left)) / 2; // narrow: center it
    target = Clamp(target, 0, 2 * extra);

    // At an edge the picture stops with the camera's own pace: any lag shows
    // as a picture that goes too far and comes back. When the bounds change
    // (entering another scroll area) it keeps its place, and gets where it
    // belongs little by little as the camera moves, never against it. In a new
    // room it glides there at once, with the door still on its way over the
    // black screen, and it jumps when the camera does.
    const int moved = cam - sLastCameraX;
    if (sFrame.room >= 0 && sFrame.room != sLastRoom) {
        sLastRoom = sFrame.room;
        sArriving = true;
    }
    if (sOrigin < 0 || moved > 64 || moved < -64) {
        sSlide = 0;
    } else {
        if (sFrame.left != sLastLeft || sFrame.right != sLastRight)
            sSlide = sOrigin - target;
        if (sArriving)
            sSlide += Clamp(-sSlide, -2, 2);
        const int most = (moved < 0 ? 1 - moved : 1 + moved) / 2;
        const int step = moved == 0 ? 0 : Clamp(-sSlide, -most, most);
        const int view = sLastCameraX - sOrigin;
        if ((cam - target - sSlide - step - view) * moved >= 0)
            sSlide += step;
    }
    sOrigin = Clamp(target + sSlide, 0, 2 * extra);
    sSlide = sOrigin - target;
    if (sSlide == 0)
        sArriving = false;
    sLastLeft = sFrame.left;
    sLastRight = sFrame.right;
    sLastCameraX = cam;

    sVisL = Clamp(left - cam + sOrigin, 0, w);
    sVisR = Clamp(right - cam + sOrigin, sVisL, w);
}

static const uint32_t* RenderWide(void)
{
    const int w = sWidth;
    const int extra = (w - GBA_SCREEN_WIDTH) / 2;

    Place();
    const int origin = sOrigin, visL = sVisL, visR = sVisR;

    virtuappu_mode1_ws_active = 1;
    virtuappu_mode1_ws_origin = origin;
    for (int i = 0; i < 128; i++) {
        VirtuaPPUMode1WsObj* o = &virtuappu_mode1_ws_obj[i];
        o->wrap = GBA_SCREEN_WIDTH;
        o->clip_l = 0;
        o->clip_r = (int16_t)w;
        switch (sFrame.tags[i]) {
        case PORT_WIDE_OAM_WORLD:
            o->shift = (int16_t)origin;
            o->wrap = (int16_t)(w - origin);
            break;
        case PORT_WIDE_OAM_HUD_LEFT:
            o->shift = (int16_t)visL;
            break;
        case PORT_WIDE_OAM_HUD_RIGHT:
            o->shift = (int16_t)(visR - GBA_SCREEN_WIDTH);
            break;
        case PORT_WIDE_OAM_CENTER:
            o->shift = (int16_t)extra;
            break;
        default: // PORT_WIDE_OAM_SCREEN
            o->shift = (int16_t)origin;
            o->clip_l = (int16_t)origin;
            o->clip_r = (int16_t)(origin + GBA_SCREEN_WIDTH);
            break;
        }
    }

    uint32_t* frame = (uint32_t*)Port_PpuRenderFrame(w);
    virtuappu_mode1_ws_active = 0;

    // Outside the room's visible area: black, like the bars it replaces.
    if (visL > 0 || visR < w) {
        for (int y = 0; y < GBA_SCREEN_HEIGHT; y++) {
            uint32_t* row = frame + (size_t)y * w;
            for (int x = 0; x < visL; x++)
                row[x] = 0xFF000000u;
            for (int x = visR; x < w; x++)
                row[x] = 0xFF000000u;
        }
    }
    return frame;
}

const uint32_t* Port_WideRenderFrame(int* width)
{
    const bool wideFrame = sFrame.set;
    sFrame.set = false;

    *width = sWidth;
    if (sWidth == GBA_SCREEN_WIDTH)
        return Port_PpuRenderFrame(GBA_SCREEN_WIDTH);
    if (wideFrame)
        return RenderWide();

    // Not in game: the GBA picture in the middle.
    sOrigin = -1;
    const uint32_t* gba = Port_PpuRenderFrame(GBA_SCREEN_WIDTH);
    const int extra = (sWidth - GBA_SCREEN_WIDTH) / 2;
    for (int y = 0; y < GBA_SCREEN_HEIGHT; y++) {
        uint32_t* row = sWide + (size_t)y * sWidth;
        for (int x = 0; x < extra; x++)
            row[x] = row[sWidth - 1 - x] = 0xFF000000u;
        memcpy(row + extra, gba + (size_t)y * GBA_SCREEN_WIDTH, GBA_SCREEN_WIDTH * sizeof(uint32_t));
    }
    return sWide;
}

#ifdef __3DS__
static bool sPlaced;
static bool sScene;
static uint8_t sSides[4];

// The opening, the title and the file select, whose layers go on past the GBA
// screen: up to column 256, and those are spread over the whole width, or only
// as far as the screen, and then they are mirrored on both sides. Told apart by the registers each one sets.
static bool SceneFrame(void)
{
    const unsigned dispcnt = Port_IoRead16(IO_DISPCNT);
    const unsigned bg0 = Port_IoRead16(0x08), bg1 = Port_IoRead16(0x0A);
    const unsigned bg2 = Port_IoRead16(0x0C), bg3 = Port_IoRead16(0x0E);
    const bool files = bg0 == 0x1E08 && bg1 == 0x1D09 && bg2 == 0x1C0A;

    memset(sSides, 0, sizeof(sSides));
    if (gMainGameMode != GAME_MODE_TITLE && gMainGameMode != GAME_MODE_FILE_SELECT_OR_INTRO)
        return false;
    if (bg3 != 0x1F03)
        return false;
    if (gMainGameMode == GAME_MODE_FILE_SELECT_OR_INTRO && !files && bg1 != 0x1E09)
        return false; // the story of a new game
    if (files) {
        sSides[3] = PORT_WIDE_MIRROR_LEFT | PORT_WIDE_MIRROR_RIGHT;
    } else if (bg2 == 0x5D02 && dispcnt & 0x400) {
        // The station goes by: its sky repeats without a seam. Then Samus.
        sSides[1] = PORT_WIDE_SPREAD;
    } else {
        sSides[3] = PORT_WIDE_SPREAD;
        if (bg1 == 0x1E01 || bg1 == 0x1D08) // the asteroids' chart
            sSides[1] = PORT_WIDE_MIRROR_LEFT | PORT_WIDE_MIRROR_RIGHT;
    }
    return true;
}

void Port_WideNextFrame(void)
{
    const bool room = sFrame.set && sWidth > GBA_SCREEN_WIDTH;
    const bool wasScene = sScene;

    sFrame.set = false;
    sScene = !room && sWidth > GBA_SCREEN_WIDTH && SceneFrame();
    sPlaced = room || sScene;
    if (!sPlaced || wasScene != sScene)
        sOrigin = -1;
    if (room) {
        memset(sSides, 0, sizeof(sSides));
        Place();
    } else if (sScene) {
        memset(sFrame.tags, PORT_WIDE_OAM_WORLD, sizeof(sFrame.tags));
        sOrigin = Port_WideExtra();
        sVisL = 0;
        sVisR = sWidth;
    }
}

// The story, the monologues, the talks with the computer, the endings: pictures
// 240 columns wide in all their layers.
bool Port_WideStretched(void)
{
    return !sPlaced && sWidth > GBA_SCREEN_WIDTH && gMainGameMode != GAME_MODE_IN_GAME;
}

int Port_WideLayerSides(int bg)
{
    return sSides[bg];
}

bool Port_WidePlacement(int* origin, int* left, int* right)
{
    *origin = sPlaced ? sOrigin : Port_WideExtra();
    *left = sPlaced ? sVisL : *origin;
    *right = sPlaced ? sVisR : *origin + GBA_SCREEN_WIDTH;
    return sPlaced;
}

int Port_WideSpriteColumn(int slot, int x)
{
    int wrap = GBA_SCREEN_WIDTH, shift = 0;

    switch (sFrame.tags[slot]) {
    case PORT_WIDE_OAM_WORLD:
        wrap = sWidth - sOrigin;
        break;
    case PORT_WIDE_OAM_HUD_LEFT:
        shift = sVisL - sOrigin;
        break;
    case PORT_WIDE_OAM_HUD_RIGHT:
        shift = sVisR - GBA_SCREEN_WIDTH - sOrigin;
        break;
    case PORT_WIDE_OAM_CENTER:
        shift = Port_WideExtra() - sOrigin;
        break;
    }
    return (x >= wrap ? x - 512 : x) + shift;
}
#endif
