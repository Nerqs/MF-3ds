// SPDX-License-Identifier: GPL-3.0-or-later
// Metroid Fusion 3DS — the touch screen, 320x240.
//
// Everything is made of the pause screen's own graphics, read from the
// player's ROM: the metal frame (stretched from 240x160), the map tiles, the
// status page's Samus and numbers, and the two fonts.
#include "bottom_screen.h"
#include "port_intro.h"
#include "port_language.h"
#include "bottom_art.h"
#include "tank_map.h"
#include "port.h"

#include <stdio.h>
#include <stdlib.h>

void LZ77UncompWram(const void* src, void* dst);

#define W PORT_BOTTOM_W
#define H PORT_BOTTOM_H
#define PANEL_H 208 // above the buttons
#define ART_W 240
#define ART_H 160

static int MaxI(int a, int b) { return a > b ? a : b; }
static int MinI(int a, int b) { return a < b ? a : b; }
static int ClampI(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

#define RGB(r, g, b) (0xFF000000u | (uint32_t)(b) << 16 | (uint32_t)(g) << 8 | (uint32_t)(r))
#define NAVY RGB(32, 32, 72)
#define CYAN RGB(16, 248, 248)
#define TEXT_ON CYAN
#define PANEL RGB(16, 40, 192)
#define PANEL_EDGE RGB(16, 104, 112)
#define DARK RGB(8, 16, 96)

PortBottomSettings gPortBottomSettings = { .volume = 10 };

// ---- what is shown --------------------------------------------------------------

enum { PAGE_MAP, PAGE_SAMUS, PAGE_MENU };
enum { MENU_STATES, MENU_CONTROLS, MENU_GAME, MENU_SCREEN, MENU_SOUND, MENU_ITEMS, MENU_ABOUT, MENU_COUNT, MENU_ROOT = MENU_COUNT };

// Whatever a finger can be on.
enum {
    HIT_NONE,
    HIT_TAB, // + page
    HIT_MISSILES = HIT_TAB + 3,
    HIT_POWER_BOMBS,
    HIT_OBJECTIVE,
    HIT_PREV_AREA,
    HIT_NEXT_AREA,
    HIT_MAP,
    HIT_BACK,
    HIT_STATE_NEW,
    HIT_STATE_CARD, // + card on the screen
    HIT_STATE_LOAD = HIT_STATE_CARD + 3,
    HIT_STATE_OVERWRITE,
    HIT_STATE_DELETE,
    HIT_ROW, // + menu row
};

#define STATE_CARDS 3 // at once on the screen

typedef struct View {
    bool title; // no game yet: only the menu works
    bool dark;  // a scene: nothing to show
    bool intro; // the story of a new game, which START skips
    int page, menu;
    int zoom;       // 1 or 2
    int camX, camY; // map pixel at the middle of the page
    int area;
    bool ownArea; // Samus is there
    bool objective;
    int pressed;
    int icon; // Samus' animation
    int clockH, clockM;
    bool paused, armMissiles, armBombs;
    PortBottomSettings settings;
    struct PortGameStatus s;
    unsigned short known[PORT_MAP_SIZE * PORT_MAP_SIZE], all[PORT_MAP_SIZE * PORT_MAP_SIZE];
    int tankCount; // with SPOILERS: the area's tanks
    struct PortTankSpot tanks[PORT_TANK_MAP_MAX];
    unsigned short text[256]; // the mission
    int stateCount, stateFirst; // the list, and its first card on the screen
    PortStateInfo cards[STATE_CARDS];
    int stateOpen; // place in the list + 1 of the one shown in full, 0 = none
    PortStateInfo state;
    int stateArmed;  // HIT_STATE_* that waits for its second tap
    unsigned shot;   // changes with the picture
    bool hasShot;
} View;

static View sNow = { .title = true, .menu = MENU_ROOT, .zoom = 1 }, sShown;

static struct {
    int startX, startY, lastX, lastY;
    bool held, dragging;
    uint64_t lastTap;
    int tapX, tapY;
} sTouch;
static const PortStateInfo* sStates;
static PortStateAction sStateAction;
static int sStateActionId;
static uint16_t sShotNext[PORT_STATE_SHOT_W * PORT_STATE_SHOT_H], sShotShown[PORT_STATE_SHOT_W * PORT_STATE_SHOT_H];
static bool sManual; // the map was moved: it stays until Samus walks to another cell
static int sLastX, sLastY, sLastArea = -1;
static bool sSettingsChanged;
static bool sHeldR;
static const char* sVersion = "";
static const char* sConsole = "";

// The words of this screen follow the game's language.
static const char* T(const char* portuguese, const char* english)
{
    return gPortBottomSettings.language == PORT_LANGUAGE_PT_BR ? portuguese : english;
}

// ---- graphics, once ----------------------------------------------------------------

static bool sReady;
static struct PortBottomArt sArt;
static uint32_t sPal[256], sObjPal[256];
static uint32_t sSpoilerPal[16]; // the unexplored rooms' gray turned blue
static uint32_t* sFrame;  // W x PANEL_H, 0 = transparent
static uint32_t* sStatus; // 256x160, the status page
static uint8_t* sObj;     // sprite tiles

static uint32_t Color(const uint8_t* p)
{
    const unsigned c = p[0] | p[1] << 8;
    const int r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31;
    return RGB(r << 3, g << 3, b << 3);
}

static void ComposeLayer(const uint8_t* gfx, const void* mapLz, uint32_t* out)
{
    static uint16_t map[32 * 32];

    LZ77UncompWram(mapLz, map);
    for (int y = 0; y < ART_H; y++) {
        for (int x = 0; x < 256; x++) {
            const unsigned e = map[y / 8 * 32 + x / 8];
            const int tx = e & 0x400 ? 7 - x % 8 : x % 8, ty = e & 0x800 ? 7 - y % 8 : y % 8;
            const int v = gfx[(e & 0x3FF) * 32 + ty * 4 + tx / 2] >> (tx & 1) * 4 & 15;
            out[y * 256 + x] = v ? sPal[(e >> 12) * 16 + v] : 0;
        }
    }
}

static bool Prepare(void)
{
    if (sReady)
        return true;
    uint8_t* gfx = malloc(0x8000);
    uint32_t* layer = malloc(256 * ART_H * sizeof(*layer));

    sFrame = malloc(W * PANEL_H * sizeof(*sFrame));
    sStatus = malloc(256 * ART_H * sizeof(*sStatus));
    sObj = calloc(1, 0x8000);
    if (!gfx || !layer || !sFrame || !sStatus || !sObj) {
        Port_Log("no memory for the bottom screen");
        return false; // tries again, the game goes on without it
    }
    Port_BottomArt(&sArt);
    for (int i = 0; i < 48; i++)
        sPal[i] = Color(sArt.basePal + i * 2);
    for (int i = 48; i < 256; i++)
        sPal[i] = Color(sArt.statusPal + (i - 48) * 2);
    for (int i = 0; i < 16; i++) {
        const int red = sPal[i] & 0xFF, green = sPal[i] >> 8 & 0xFF, blue = sPal[i] >> 16 & 0xFF;
        const bool gray = red == green && green == blue && red > 64 && red < 200;
        sSpoilerPal[i] = gray ? RGB(56, 96, 152) : sPal[i];
    }
    for (int i = 0; i < 256; i++)
        sObjPal[i] = Color(sArt.objPal + i * 2);
    LZ77UncompWram(sArt.gfxLz, gfx);
    LZ77UncompWram(sArt.objGfxLz, sObj);
    ComposeLayer(gfx, sArt.statusLz, sStatus);
    ComposeLayer(gfx, sArt.frameLz, layer);

    // The frame's straight stretches get longer: 40 columns on each side of the
    // title and 48 rows in the middle.
    for (int y = 0; y < PANEL_H; y++) {
        const int sy = y < 72 ? y : y < 120 ? 72 : y - 48;
        for (int x = 0; x < W; x++) {
            const int sx = x < 53 ? x : x < 93 ? 52 : x < 228 ? x - 40 : x < 268 ? 187 : x - 80;
            sFrame[y * W + x] = layer[sy * 256 + sx];
        }
    }
    free(gfx);
    free(layer);
    Port_FindTanks();
    sReady = true;
    return true;
}

// ---- drawing -----------------------------------------------------------------------

static uint32_t* sPx;
static int sPitch;

static void Fill(int x, int y, int w, int h, uint32_t c)
{
    const int x1 = MinI(x + w, W), y1 = MinI(y + h, H);

    x = MaxI(x, 0);
    for (y = MaxI(y, 0); y < y1; y++) {
        uint32_t* p = sPx + y * sPitch;
        for (int i = x; i < x1; i++)
            p[i] = c;
    }
}

static void Dot(int x, int y, uint32_t c)
{
    if (x >= 0 && y >= 0 && x < W && y < H)
        sPx[y * sPitch + x] = c;
}

// 8 pixels of a 4bpp font row in two colors: ink and outline.
static void GlyphRow(const uint8_t* src, int x, int y, uint32_t ink, uint32_t outline, int scale)
{
    for (int i = 0; i < 8; i++) {
        const int v = src[i / 2] >> (i & 1) * 4 & 15;
        if (v == 2 || (v == 3 && outline)) {
            if (scale == 1)
                Dot(x + i, y, v == 2 ? ink : outline);
            else
                Fill(x + i * scale, y, scale, scale, v == 2 ? ink : outline);
        }
    }
}

// The small capitals of the pause screen's titles.
static void Small(int x, int y, const char* s, uint32_t ink)
{
    for (; *s; s++, x += 8) {
        const char* const marks = ":-/";
        const char* m;
        int n;
        if (*s >= '0' && *s <= '9')
            n = *s - '0';
        else if (*s >= 'A' && *s <= 'Z')
            n = *s - 'A' + 10;
        else if ((m = strchr(marks, *s)) != NULL)
            n = 36 + (int)(m - marks);
        else
            continue;
        for (int r = 0; r < 8; r++)
            GlyphRow(sArt.font + n * 32 + r * 4, x, y + r, ink, 0, 1);
    }
}

static int GameCharWidth(unsigned code)
{
    return code < sArt.fontWidthCount ? sArt.fontWidths[code] : 8;
}

static void GameChar(int x, int y, unsigned code, uint32_t ink, uint32_t outline, int scale)
{
    const int width = GameCharWidth(code);

    for (int part = 0; part * 8 < width; part++) {
        const uint8_t* g = sArt.font + (code + part) * 32;
        for (int r = 0; r < 16; r++)
            GlyphRow(g + (r & 7) * 4 + (r > 7 ? 0x400 : 0), x + part * 8 * scale, y + r * scale, ink, outline, scale);
    }
}

// One character of a UTF-8 string (Latin-1 only) as a code of the game's font.
static unsigned NextChar(const char** s)
{
    unsigned c = (unsigned char)*(*s)++;

    if (c >= 0xC0 && **s)
        c = (c & 3) << 6 | (*(*s)++ & 0x3F);
    if (c >= 0xE0)
        return 960 + (c - 0xE0);
    if (c >= 0xC0)
        return 896 + (c - 0xC0);
    return c >= 0x60 ? 192 + (c - 0x60) : c >= 0x40 ? 128 + (c - 0x40) : 64 + (c - 0x20);
}

static int BigWidth(const char* s)
{
    int w = 0;
    while (*s)
        w += GameCharWidth(NextChar(&s));
    return w;
}

static void Big(int x, int y, const char* s, uint32_t ink, uint32_t outline)
{
    while (*s) {
        const unsigned code = NextChar(&s);
        GameChar(x, y, code, ink, outline, 1);
        x += GameCharWidth(code);
    }
}

// A rectangle with cut corners.
static void Chamfer(int x, int y, int w, int h, int cut, uint32_t c)
{
    for (int r = 0; r < h; r++) {
        const int in = MaxI(0, cut - MinI(r, h - 1 - r));
        Fill(x + in, y + r, w - 2 * in, 1, c);
    }
}

// The metal-rimmed buttons: blue, or pink when it is the current one.
static void Plate(int x, int y, int w, int h, bool on, bool pressed)
{
    Chamfer(x, y, w, h, 5, RGB(88, 88, 88));
    Chamfer(x + 1, y + 1, w - 2, h - 2, 5, pressed ? RGB(255, 255, 255) : RGB(216, 240, 232));
    Chamfer(x + 2, y + 2, w - 4, h - 4, 5, RGB(168, 192, 184));
    Chamfer(x + 3, y + 3, w - 6, h - 6, 5, RGB(24, 24, 48));
    Chamfer(x + 4, y + 4, w - 8, h - 8, 5, on ? RGB(168, 24, 88) : RGB(16, 64, 136));
    for (int r = 4; r < h / 2; r++) {
        const int in = MaxI(4, 9 - (r - 4));
        Fill(x + in, y + r, w - 2 * in, 1, on ? RGB(216, 32, 112) : RGB(24, 96, 184));
    }
    Fill(x + 9, y + 4, w - 18, 1, on ? RGB(248, 152, 200) : RGB(80, 216, 216));
}

static uint32_t PlateInk(bool on) { return on ? RGB(255, 240, 250) : RGB(80, 248, 216); }
static uint32_t PlateOutline(bool on) { return on ? RGB(72, 0, 40) : RGB(0, 24, 64); }

static void PlateText(int x, int y, int w, int h, bool on, bool pressed, const char* text)
{
    Plate(x, y, w, h, on, pressed);
    Big(x + (w - BigWidth(text)) / 2, y + (h - 15) / 2 - 1, text, PlateInk(on), PlateOutline(on));
}

static void Sprite(int id, int frame, int x, int y)
{
    static const uint8_t sizes[3][4][2] = { { { 1, 1 }, { 2, 2 }, { 4, 4 }, { 8, 8 } },
                                            { { 2, 1 }, { 4, 1 }, { 4, 2 }, { 8, 4 } },
                                            { { 1, 2 }, { 1, 4 }, { 2, 4 }, { 4, 8 } } };
    const unsigned short* p = Port_PauseSprite(id, frame);

    // The first ones are in front.
    for (int part = *p - 1; part >= 0; part--) {
        const unsigned a0 = p[1 + part * 3], a1 = p[2 + part * 3], a2 = p[3 + part * 3];
        const unsigned shape = a0 >> 14;
        if (shape > 2)
            continue;
        const int w = sizes[shape][a1 >> 14][0] * 8, h = sizes[shape][a1 >> 14][1] * 8;
        const int px = x + (int)(a1 & 0x1FF) - (a1 & 0x100 ? 512 : 0), py = y + (int)(a0 & 0xFF) - (a0 & 0x80 ? 256 : 0);
        for (int r = 0; r < h; r++) {
            for (int c = 0; c < w; c++) {
                const int sx = a1 & 0x1000 ? w - 1 - c : c, sy = a1 & 0x2000 ? h - 1 - r : r;
                const unsigned tile = ((a2 & 0x3FF) + sy / 8 * 32 + sx / 8) & 0x3FF;
                const int v = sObj[tile * 32 + sy % 8 * 4 + sx % 8 / 2] >> (sx & 1) * 4 & 15;
                if (v)
                    Dot(px + c, py + r, sObjPal[(a2 >> 12) * 16 + v]);
            }
        }
    }
}

// The metal frame around a page, with the title and the two clocks.
static void DrawFrame(const View* v, const char* title)
{
    char text[24];

    for (int y = 0; y < PANEL_H; y++) {
        const uint32_t* src = sFrame + y * W;
        uint32_t* dst = sPx + y * sPitch;
        for (int x = 0; x < W; x++) {
            if (src[x])
                dst[x] = src[x];
        }
    }

    const int w = (int)strlen(title) * 8 + 6, x0 = W / 2 - w / 2;
    for (int y = 0; y < 8; y++) {
        for (int x = x0 - 3; x < x0 + w + 3; x++) {
            const uint32_t c = sFrame[y * W + (x < x0 ? 136 : x >= x0 + w ? 183 : 138)];
            Dot(x, y, c ? c : NAVY);
        }
    }
    Fill(x0 - 2, 0, w + 4, 8, RGB(24, 24, 48));
    Fill(x0 - 1, 0, w + 2, 7, RGB(8, 104, 56));
    Small(x0 + 3, 0, title, RGB(24, 248, 128));

    for (int side = 0; side < 2; side++) {
        const int x = side ? 271 : 2;
        // The game's time has no meaning before one is loaded, but the frame
        // has its own label below: keep the plate.
        for (int r = 1; r <= 10; r++) {
            const int in = (r - 1) * 6 / 9;
            Fill(side ? x + in * 2 / 3 : x, r, 47 - (side ? in * 2 / 3 : in), 1, r == 1 ? RGB(80, 216, 216) : RGB(24, 96, 184));
        }
        if (!side && v->title)
            continue;
        if (side)
            snprintf(text, sizeof(text), "%02d:%02d", v->clockH, v->clockM);
        else
            snprintf(text, sizeof(text), "%d:%02d", v->s.hours, v->s.minutes);
        Small(x + 4, 2, text, RGB(80, 248, 216));
    }
}

static void DrawTabs(const View* v)
{
    const char* const names[] = { T("MAPA", "MAP"), "SAMUS", "MENU" };

    Fill(0, PANEL_H, W, H - PANEL_H, RGB(8, 8, 24));
    if (v->title) {
        PlateText(110, 211, 100, 27, v->page == PAGE_MENU, v->pressed >= HIT_TAB && v->pressed < HIT_TAB + 3, "MENU");
        return;
    }
    for (int i = 0; i < 3; i++)
        PlateText(6 + i * 104, 211, 100, 27, i == v->page, v->pressed == HIT_TAB + i, names[i]);
}

// ---- map -----------------------------------------------------------------------------

#define MAP_CX (W / 2)
#define MAP_CY 101
#define MAP_SAMUS_DOWN 18 // Samus' cell is this far below it: 60% of the panel above, 40% below
#define MAP_TILE_BLANK 0xA0
#define MAP_SPOILER 3 // the palette of a room the player doesn't know of: sSpoilerPal

static const char* AreaTitle(int area)
{
    static const char* const names[] = { "MAIN DECK",    "SECTOR 1 SRX", "SECTOR 2 TRO", "SECTOR 3 PYR",
                                         "SECTOR 4 AQA", "SECTOR 5 ARC", "SECTOR 6 NOC" };
    return area >= 0 && area < 7 ? names[area] : T("MAPA", "MAP");
}

// Tile 0 isn't empty: it is the corner of the big rooms.
static bool IsBlank(unsigned entry)
{
    return (entry & 0x3FF) == MAP_TILE_BLANK;
}

static unsigned Cell(const View* v, int x, int y)
{
    if (x < 0 || y < 0 || x >= PORT_MAP_SIZE || y >= PORT_MAP_SIZE)
        return MAP_TILE_BLANK;
    const unsigned known = v->known[y * PORT_MAP_SIZE + x];
    const unsigned all = v->all[y * PORT_MAP_SIZE + x];
    if (v->settings.spoilers && IsBlank(known) && !IsBlank(all))
        return (all & 0xFFF) | MAP_SPOILER << 12;
    return known;
}

static void MapTile(unsigned entry, int x, int y, int zoom)
{
    const uint32_t* pal = entry >> 12 == MAP_SPOILER ? sSpoilerPal : sPal + (entry >> 12 < 3 ? entry >> 12 : 0) * 16;
    const uint8_t* gfx = sArt.mapTiles + (entry & 0x3FF) * 32;
    const int size = 8 * zoom;

    for (int r = MaxI(0, -y); r < size && y + r < PANEL_H; r++) {
        const int sy = entry & 0x800 ? 7 - r / zoom : r / zoom;
        uint32_t* dst = sPx + (y + r) * sPitch;
        for (int c = MaxI(0, -x); c < size && x + c < W; c++) {
            const int sx = entry & 0x400 ? 7 - c / zoom : c / zoom;
            dst[x + c] = pal[gfx[sy * 4 + sx / 2] >> (sx & 1) * 4 & 15];
        }
    }
}

static void Bounds(const View* v, int* x0, int* y0, int* x1, int* y1)
{
    *x0 = *y0 = PORT_MAP_SIZE;
    *x1 = *y1 = -1;
    for (int y = 0; y < PORT_MAP_SIZE; y++) {
        for (int x = 0; x < PORT_MAP_SIZE; x++) {
            if (IsBlank(Cell(v, x, y)))
                continue;
            *x0 = MinI(*x0, x), *x1 = MaxI(*x1, x);
            *y0 = MinI(*y0, y), *y1 = MaxI(*y1, y);
        }
    }
    if (*x1 < 0) {
        *x0 = *y0 = 0;
        *x1 = *y1 = PORT_MAP_SIZE - 1;
    }
}

// The camera on another sector's map: all of it if it fits, else its middle.
static int Middle(int first, int last)
{
    return (first + last + 1) * 8 / 2;
}

// On Samus' own map she is always at the same place, also at the edges of the
// map: what lies over the panel's corners never covers her.
static void UpdateCamera(View* v)
{
    int x0, y0, x1, y1;

    if (!sManual && v->ownArea) {
        v->camX = v->s.mapX * 8 + 4;
        v->camY = v->s.mapY * 8 + 4 - MAP_SAMUS_DOWN / v->zoom;
        return;
    }
    Bounds(v, &x0, &y0, &x1, &y1);
    if (sManual) {
        v->camX = ClampI(v->camX, x0 * 8, (x1 + 1) * 8);
        v->camY = ClampI(v->camY, y0 * 8 - MAP_SAMUS_DOWN, (y1 + 1) * 8);
        return;
    }
    v->camX = Middle(x0, x1);
    v->camY = Middle(y0, y1);
}

static void Arrow(int x, int y, int dir, bool pressed)
{
    for (int i = 0; i < 7; i++) {
        const int half = MinI(i, 6);
        Fill(dir < 0 ? x + i : x + 6 - i, y - half - 1, 1, half * 2 + 3, NAVY);
        Fill(dir < 0 ? x + i : x + 6 - i, y - half, 1, half * 2 + 1, pressed ? RGB(255, 255, 255) : RGB(248, 200, 32));
    }
}

static void DrawObjective(const View* v)
{
    const unsigned short* p = v->text;
    const int left = 30, right = 290;
    int x = left, y = 88;

    Fill(20, 58, 280, 104, PANEL_EDGE);
    Fill(21, 59, 278, 102, PANEL);
    Fill(21, 59, 278, 13, CYAN);
    Small(27, 61, T("OBJETIVO", "OBJECTIVE"), NAVY);
    if (!p[0] || p[0] == 0xFF00) {
        Big(left, y, T("Nenhum objetivo agora.", "No objective now."), TEXT_ON, DARK);
        return;
    }
    // Word by word: the game's own lines are for a wider space.
    while (*p != 0xFF00 && y < 146) {
        int w = 0, n = 0;
        if (*p == 0xFE00 || *p == 64) { // new line or space
            x += x > left ? 5 : 0;
            p++;
            continue;
        }
        if (*p & 0x8000) { // a color, a pause...
            p++;
            continue;
        }
        for (; p[n] != 64 && !(p[n] & 0x8000); n++)
            w += GameCharWidth(p[n]);
        if (x + w > right && x > left) {
            x = left;
            y += 18;
        }
        for (; n > 0; n--, p++) {
            GameChar(x, y, *p, RGB(248, 248, 248), DARK, 1);
            x += GameCharWidth(*p);
        }
    }
}

static void TankMark(int type, int x, int y)
{
    static const uint32_t colors[PORT_TANK_KINDS] = { [PORT_TANK_ENERGY] = RGB(248, 64, 152),
                                                      [PORT_TANK_MISSILE] = RGB(72, 248, 72),
                                                      [PORT_TANK_POWER_BOMB] = RGB(248, 144, 24) };

    Fill(x - 3, y - 2, 7, 5, NAVY);
    Fill(x - 2, y - 3, 5, 7, NAVY);
    Fill(x - 2, y - 1, 5, 3, colors[type]);
    Fill(x - 1, y - 2, 3, 5, colors[type]);
}

// SPOILERS: the tanks still to be taken, and how many of each.
static void DrawTankMarks(const View* v, int ox, int oy, int cell)
{
    for (int i = 0; i < v->tankCount; i++) {
        const struct PortTankSpot* t = &v->tanks[i];
        int same = 0, before = 0;

        if (t->taken)
            continue;
        for (int j = 0; j < v->tankCount; j++) {
            if (!v->tanks[j].taken && v->tanks[j].cellX == t->cellX && v->tanks[j].cellY == t->cellY) {
                same++;
                before += j < i;
            }
        }
        // Side by side when a screen has more than one.
        TankMark(t->type, ox + t->cellX * cell + cell / 2 + before * 6 - (same - 1) * 3, oy + t->cellY * cell + cell / 2);
    }
}

static void DrawTankCounts(const View* v)
{
    int left[PORT_TANK_KINDS] = { 0 };
    char text[8];

    for (int i = 0; i < v->tankCount; i++)
        left[v->tanks[i].type] += !v->tanks[i].taken;
    Fill(273, 72, 34, 39, PANEL_EDGE);
    Fill(274, 73, 32, 37, PANEL);
    for (int kind = 0; kind < PORT_TANK_KINDS; kind++) {
        TankMark(kind, 281, 80 + kind * 11);
        snprintf(text, sizeof(text), "%d", left[kind]);
        Small(290, 77 + kind * 11, text, RGB(248, 248, 248));
    }
}

// ---- the HUD: a line at the bottom of the map ----

#define HUD_Y 176
#define HUD_H 25
#define HUD_MISSILES_X 190
#define HUD_MISSILES_W 60
#define HUD_BOMBS_X 252
#define HUD_BOMBS_W 54

static void HudIcon(int x, int y, bool bomb)
{
    static const char* const missile[] = {
        "kkkk............", "krrrk...........", "kdrrkkkkkkkk....", ".kkwwwwwwkrrkk..", "kggwwwwwwkrrrrk.",
        "kssggggggkrrrrk.", ".kksssssskddkk..", "kdrrkkkkkkkk....", "krrrk...........", "kkkk............",
    };
    static const char* const powerBomb[] = {
        "....kkkkkk....", "..kkwwggggkk..", ".kwwgkkkkgssk.", ".kwgkyyyyksdk.", "kwgkyywwyyksdk", "kggkywwooyksdk",
        "kggkyywooyksdk", "kgskyyooyyksdk", ".ksskyyyykddk.", ".ksddkkkkdddk.", "..kkddddddkk..", "....kkkkkk....",
    };
    const char* const* art = bomb ? powerBomb : missile;
    const int rows = bomb ? 12 : 10;

    for (int r = 0; r < rows; r++) {
        for (int c = 0; art[r][c]; c++) {
            uint32_t p;
            switch (art[r][c]) {
                case 'k': p = RGB(16, 16, 40); break;
                case 'w': p = RGB(248, 248, 248); break;
                case 'g': p = RGB(200, 208, 216); break;
                case 's': p = RGB(136, 144, 160); break;
                case 'd': p = art == missile ? RGB(160, 16, 80) : RGB(88, 96, 120); break;
                case 'r': p = RGB(248, 56, 136); break;
                case 'y': p = RGB(248, 216, 56); break;
                case 'o': p = RGB(248, 128, 24); break;
                default: continue;
            }
            Dot(x + c, y + r + (bomb ? 0 : 1), p);
        }
    }
}

// Icon and number on one line, a button.
static void HudArm(int x, int y, int w, int h, bool on, bool pressed, bool bomb, int count)
{
    char text[8];

    snprintf(text, sizeof(text), "%d", count);
    const int inner = 16 + 3 + BigWidth(text), x0 = x + (w - inner) / 2;
    Plate(x, y, w, h, on, pressed);
    HudIcon(x0 + bomb, y + (h - 12) / 2, bomb);
    Big(x0 + 19, y + (h - 15) / 2 - 1, text, PlateInk(on), PlateOutline(on));
}

static void HudTanks(const View* v, int x, int y)
{
    const int tanks = MinI(v->s.maxEnergy / 100, 20), full = v->s.energy / 100;
    // Up to ten, two rows of five; more are two rows of ten thinner ones.
    const int perRow = tanks > 10 ? 10 : 5, w = tanks > 10 ? 4 : 8, step = w + 1;

    if (tanks <= 5)
        y += 4;
    for (int i = 0; i < tanks; i++) {
        const int tx = x + i % perRow * step, ty = y + i / perRow * 9;
        const bool on = i < full;
        Fill(tx, ty, w, 8, on ? RGB(248, 64, 152) : RGB(56, 72, 120));
        if (on)
            Fill(tx, ty, w, 2, RGB(255, 168, 208));
        else
            Fill(tx + 1, ty + 1, w - 2, 6, RGB(8, 16, 56));
    }
}

// A sunken plate: shows something, isn't a button.
static void HudGlass(int x, int y, int w, int h)
{
    Chamfer(x, y, w, h, 5, RGB(88, 88, 88));
    Chamfer(x + 1, y + 1, w - 2, h - 2, 5, RGB(168, 192, 184));
    Chamfer(x + 2, y + 2, w - 4, h - 4, 5, RGB(24, 24, 48));
    Chamfer(x + 3, y + 3, w - 6, h - 6, 5, RGB(8, 24, 72));
}

static void HudEnergyNumber(const View* v, int x, int y)
{
    char text[8];
    snprintf(text, sizeof(text), "%02d", v->s.energy % 100);
    Big(x, y, text, v->s.energy < 30 ? RGB(248, 72, 72) : RGB(248, 248, 248), RGB(0, 24, 64));
}

static void DrawHud(const View* v)
{
    PlateText(14, HUD_Y, 84, HUD_H, v->objective, v->pressed == HIT_OBJECTIVE, T("OBJETIVO", "OBJECTIVE"));
    if (v->settings.hudBelow && v->s.maxEnergy > 0) {
        HudGlass(100, HUD_Y, 88, HUD_H);
        HudEnergyNumber(v, 109, HUD_Y + 4);
        HudTanks(v, 130, HUD_Y + 4);
    }
    if (v->s.items & PORT_ITEM_MISSILES)
        HudArm(HUD_MISSILES_X, HUD_Y, HUD_MISSILES_W, HUD_H, v->armMissiles, v->pressed == HIT_MISSILES, false, v->s.missiles);
    if (v->s.items & PORT_ITEM_POWER_BOMBS)
        HudArm(HUD_BOMBS_X, HUD_Y, HUD_BOMBS_W, HUD_H, v->armBombs, v->pressed == HIT_POWER_BOMBS, true, v->s.powerBombs);
}

static void DrawMap(const View* v)
{
    const int cell = 8 * v->zoom;
    const int ox = MAP_CX - v->camX * v->zoom, oy = MAP_CY - v->camY * v->zoom;
    const int cx0 = (ox > 0 ? -((ox + cell - 1) / cell) : -ox / cell), cy0 = (oy > 0 ? -((oy + cell - 1) / cell) : -oy / cell);

    for (int cy = cy0; oy + cy * cell < PANEL_H; cy++) {
        for (int cx = cx0; ox + cx * cell < W; cx++)
            MapTile(Cell(v, cx, cy), ox + cx * cell, oy + cy * cell, v->zoom);
    }
    if (v->settings.spoilers)
        DrawTankMarks(v, ox, oy, cell);
    if (v->ownArea) {
        const int x = ox + v->s.mapX * cell + cell / 2, y = oy + v->s.mapY * cell + cell / 2;
        Sprite(1, v->icon, x, y);
    }
    for (int level = 1; level <= 4; level++)
        Sprite(Port_SecuritySprite(level, v->s.securityLevel >= level), 0, 289, 41);

    DrawFrame(v, AreaTitle(v->area));
    if (v->settings.spoilers && v->tankCount > 0)
        DrawTankCounts(v);
    {
        const int half = (int)strlen(AreaTitle(v->area)) * 4 + 3;
        Arrow(W / 2 - half - 23, 7, -1, v->pressed == HIT_PREV_AREA);
        Arrow(W / 2 + half + 16, 7, 1, v->pressed == HIT_NEXT_AREA);
    }
    DrawHud(v);
    if (v->objective)
        DrawObjective(v);
}

// ---- Samus -----------------------------------------------------------------------------

static void CopyStatus(int sx, int sy, int w, int h, int x, int y, uint32_t skip)
{
    for (int r = 0; r < h; r++) {
        for (int c = 0; c < w; c++) {
            const uint32_t p = sStatus[(sy + r) * 256 + sx + c];
            if (p && p != skip)
                Dot(x + c, y + r, p);
        }
    }
}

typedef struct Item {
    unsigned item;
    const char* name;
} Item;

static int EquipmentPanel(const View* v, int x, int y, int w, int rowH, const char* title, const Item* items, int count)
{
    const int h = 9 + count * rowH + 4;

    Fill(x - 1, y - 1, w + 2, h + 2, PANEL_EDGE);
    Fill(x, y, w, h, PANEL);
    Fill(x, y, w, 9, CYAN);
    Small(x + 2, y + 1, title, NAVY);
    for (int i = 0; i < count; i++) {
        const int row = y + 11 + i * rowH;
        const bool have = (v->s.items & items[i].item) != 0;
        Fill(x + 3, row + rowH - 2, w - 6, 1, NAVY);
        Fill(x + 4, row + 1, 5, 6, have ? CYAN : RGB(16, 64, 112));
        if (have)
            Small(x + 11, row, items[i].name, CYAN);
    }
    return h;
}

// The current value over the header's sample digits, in its own yellow.
static void Amount(int x, int y, int value, int max)
{
    char text[16];

    snprintf(text, sizeof(text), "%d", value);
    Small(x + 32 - (int)strlen(text) * 8, y, text, RGB(248, 224, 64));
    snprintf(text, sizeof(text), "/%d", max);
    Small(x + 32, y, text, RGB(24, 248, 128));
}

// Before a game is loaded: Samus in her ship, as in the intro. 240x160 pixels
// enlarged 1.5 times, like the top screen's.
enum { SHIP_W = 240, SHIP_H = 160 };

static uint32_t* sShip;

static bool PrepareShip(void)
{
    static bool failed;
    struct PortShipArt art;
    uint32_t pal[128];
    uint16_t map[32 * 32];

    if (sShip || failed)
        return sShip != NULL;
    uint8_t* gfx = calloc(PORT_SHIP_GFX_PARTS, 0x1000);
    uint32_t* out = malloc(SHIP_W * SHIP_H * sizeof(uint32_t));
    if (!gfx || !out) {
        Port_Log("no memory for the title's picture");
        free(gfx);
        free(out);
        failed = true;
        return false;
    }

    Port_ShipArt(&art);
    for (int i = 0; i < PORT_SHIP_GFX_PARTS; i++)
        LZ77UncompWram(art.gfxLz[i], gfx + i * 0x1000);
    memset(map, 0, sizeof(map));
    LZ77UncompWram(art.mapLz, map);
    for (int i = 0; i < 128; i++)
        pal[i] = Color(art.pal + i * 2);
    for (int y = 0; y < SHIP_H; y++) {
        for (int x = 0; x < SHIP_W; x++) {
            const unsigned e = map[y / 8 * 32 + x / 8], tile = e & 0x3FF;
            const int tx = e & 0x400 ? 7 - x % 8 : x % 8, ty = e & 0x800 ? 7 - y % 8 : y % 8;
            const int v = tile < PORT_SHIP_GFX_PARTS * 0x80 ? gfx[tile * 32 + ty * 4 + tx / 2] >> (tx & 1) * 4 & 15 : 0;
            out[y * SHIP_W + x] = v ? pal[(e >> 12 & 7) * 16 + v] : 0xFF000000u;
        }
    }
    free(gfx);
    sShip = out;
    return true;
}

static void DrawTitle(const View* v)
{
    if (PrepareShip()) {
        for (int y = 0; y < PANEL_H; y++) {
            const uint32_t* ship = sShip + y * 2 / 3 * SHIP_W;
            const uint32_t* frame = sFrame + y * W;
            uint32_t* dst = sPx + y * sPitch;
            for (int x = 0; x < W; x++)
                dst[x] = frame[x] ? frame[x] : ship[(x + 20) * 2 / 3];
        }
    } else {
        Fill(0, 0, W, PANEL_H, NAVY);
        CopyStatus(80, 40, 64, 112, 128, 48, CYAN); // without the lines to the equipment
    }
    DrawFrame(v, "METROID FUSION");
    if (v->intro) {
        const char* s = T("START: pular a história", "START: skip the story");
        const int w = BigWidth(s);
        Chamfer((W - w) / 2 - 10, 170, w + 20, 22, 4, PANEL_EDGE);
        Chamfer((W - w) / 2 - 9, 171, w + 18, 20, 4, PANEL);
        Big((W - w) / 2, 173, s, RGB(248, 248, 248), DARK);
    }
}

static void DrawSamus(const View* v)
{
    static const Item beams[] = { { PORT_ITEM_CHARGE_BEAM, "CHARGE" }, { PORT_ITEM_WIDE_BEAM, "WIDE" },
                                  { PORT_ITEM_PLASMA_BEAM, "PLASMA" }, { PORT_ITEM_WAVE_BEAM, "WAVE" },
                                  { PORT_ITEM_ICE_BEAM, "ICE" } };
    static const Item missiles[] = { { PORT_ITEM_SUPER_MISSILES, "SUPER" }, { PORT_ITEM_ICE_MISSILES, "ICE" },
                                     { PORT_ITEM_DIFFUSION_MISSILES, "DIFFUSION" } };
    static const Item bombs[] = { { PORT_ITEM_POWER_BOMBS, "POWER" } };
    static const Item suits[] = { { PORT_ITEM_VARIA_SUIT, "VARIA" }, { PORT_ITEM_GRAVITY_SUIT, "GRAVITY" } };
    static const Item misc[] = { { PORT_ITEM_MORPH_BALL, "MORPH BALL" }, { PORT_ITEM_HIGH_JUMP, "HI-JUMP" },
                                 { PORT_ITEM_SPEED_BOOSTER, "SPEED" }, { PORT_ITEM_SPACE_JUMP, "SPACE JUMP" },
                                 { PORT_ITEM_SCREW_ATTACK, "SCREW" } };
    int y;

    Fill(0, 0, W, PANEL_H, NAVY);
    for (int x = 0; x < W; x += 8)
        Fill(x, 38, 1, PANEL_H - 38, PANEL);
    for (y = 40; y < PANEL_H; y += 8)
        Fill(0, y, W, 1, PANEL);

    // Samus, with the lines that reach out from her as far as the panels.
    CopyStatus(72, 40, 81, 112, 119, 64, 0);
    for (y = 40; y < 152; y++) {
        if (sStatus[y * 256 + 72] == CYAN)
            Fill(108, y + 24, 12, 1, CYAN);
        if (sStatus[y * 256 + 152] == CYAN)
            Fill(199, y + 24, 4, 1, CYAN);
    }

    CopyStatus(8, 16, 80, 8, 20, 19, 0);
    Amount(20, 28, v->s.energy, v->s.maxEnergy);
    if (v->s.items & PORT_ITEM_MISSILES) {
        CopyStatus(96, 16, 64, 8, 126, 19, 0);
        Amount(126 - 4, 28, v->s.missiles, v->s.maxMissiles);
    }
    if (v->s.items & PORT_ITEM_POWER_BOMBS) {
        CopyStatus(168, 16, 64, 8, 230, 19, 0);
        Amount(230 - 4, 28, v->s.powerBombs, v->s.maxPowerBombs);
    }

    y = 44 + EquipmentPanel(v, 10, 44, 100, 11, "BEAM", beams, 5) + 10;
    EquipmentPanel(v, 10, y, 100, 11, "MISSILE", missiles, 3);
    y = 44 + EquipmentPanel(v, 202, 44, 108, 10, "BOMB", bombs, 1) + 4;
    y += EquipmentPanel(v, 202, y, 108, 10, "SUIT", suits, 2) + 4;
    EquipmentPanel(v, 202, y, 108, 10, "MISC", misc, 5);
    DrawFrame(v, "SAMUS");
}

// ---- menu ------------------------------------------------------------------------------

typedef struct Row {
    const char* name;
    char value[24];
    int* setting; // NULL: nothing to change
    int count;
} Row;

#define MAX_ROWS 8

static const char* MenuName(int menu)
{
    const char* const names[MENU_COUNT] = { T("ESTADOS SALVOS", "SAVE STATES"), T("CONTROLES", "CONTROLS"), T("JOGO", "GAME"),
                                            T("TELA", "SCREEN"), T("SOM", "SOUND"), T("ITENS", "ITEMS"), T("GERAL", "GENERAL") };
    return names[menu];
}

static int MenuRows(int menu, PortBottomSettings* set, Row* rows)
{
    const char* const pictures[PORT_PICTURE_COUNT] = { T("Tela inteira", "Full screen"), "Normal", "Original 1:1" };
    int n = 0;

    memset(rows, 0, sizeof(Row) * MAX_ROWS);
#define ROW(NAME, SETTING, COUNT, ...)                                    \
    do {                                                                  \
        rows[n].name = NAME;                                              \
        rows[n].setting = SETTING;                                        \
        rows[n].count = COUNT;                                            \
        snprintf(rows[n].value, sizeof(rows[n].value), __VA_ARGS__);      \
        n++;                                                              \
    } while (0)
    switch (menu) {
    case MENU_CONTROLS:
        ROW(T("Pular / atirar", "Jump / shoot"), &set->swapButtons, 2, set->swapButtons ? "B / A" : "A / B");
        ROW(T("Botão R", "R button"), &set->armToggle, 2, "%s", set->armToggle ? T("Liga e desliga", "On and off") : T("Segurar", "Hold"));
        ROW(T("Mirar na diagonal", "Aim diagonally"), NULL, 0, "%s", T("L ou ZL", "L or ZL"));
        ROW(T("Pausar", "Pause"), NULL, 0, "START");
        break;
    case MENU_GAME:
        ROW(T("SPOILERS (mapa todo)", "SPOILERS (whole map)"), &set->spoilers, 2, "%s", set->spoilers ? T("Sim", "Yes") : T("Não", "No"));
        ROW(T("Idioma", "Language"), &set->language, PORT_LANGUAGE_COUNT, set->language == PORT_LANGUAGE_PT_BR ? "Português" : "English");
        break;
    case MENU_SCREEN:
        ROW(T("Imagem", "Picture"), &set->picture, PORT_PICTURE_COUNT, "%s", pictures[set->picture]);
        ROW("HUD", &set->hudBelow, 2, "%s", set->hudBelow ? T("Só embaixo", "Below only") : T("Em cima", "On top"));
        break;
    case MENU_SOUND:
        ROW("Volume", &set->volume, 11, "%d", set->volume);
        break;
    case MENU_ABOUT:
        ROW(T("Versão", "Version"), NULL, 0, "%s", sVersion);
        ROW(T("Modo", "Mode"), NULL, 0, "%s", sConsole);
        break;
    }
#undef ROW
    return n;
}

#define ROW_X 34
#define ROW_W 252
#define ROW_Y(i) (22 + (i) * 25)
#define ROW_H 22

static void DrawRow(int i, const char* name, const char* value, bool active, bool pressed)
{
    const int y = ROW_Y(i);
    const uint32_t ink = active ? CYAN : RGB(88, 136, 208);

    Fill(ROW_X - 1, y - 1, ROW_W + 2, ROW_H + 2, PANEL_EDGE);
    Fill(ROW_X, y, ROW_W, ROW_H, pressed ? RGB(168, 24, 88) : PANEL);
    Fill(ROW_X, y, 8, ROW_H, active ? CYAN : RGB(16, 64, 112));
    Big(ROW_X + 17, y + 3, name, ink, DARK);
    if (value)
        Big(ROW_X + ROW_W - 8 - BigWidth(value), y + 3, value, RGB(248, 248, 248), DARK);
}

// ---- save states ---------------------------------------------------------------------------

#define CARD_Y(i) (50 + (i) * 41)
#define CARD_H 38
#define SHOT_X 14
#define SHOT_Y 18
#define STATE_BUTTON_Y 142

static const char* StateArea(int area)
{
    static const char* const names[] = { "MAIN DECK", "SECTOR 1", "SECTOR 2", "SECTOR 3", "SECTOR 4", "SECTOR 5", "SECTOR 6" };
    return area >= 0 && area < 7 ? names[area] : T("CENA", "SCENE");
}

// NULL: it can be loaded.
static const char* StateProblem(const PortStateInfo* s)
{
    return s->state == PORT_STATE_WRITING ? T("GRAVANDO", "SAVING") : s->state == PORT_STATE_FAILED ? T("ERRO AO GRAVAR", "NOT SAVED") :
        s->state == PORT_STATE_OTHER_VERSION ? T("OUTRA VERSAO", "OLD VERSION") : NULL;
}

static void DrawStateList(const View* v)
{
    char text[40];

    if (v->title)
        Big(W / 2 - BigWidth(T("Entre no jogo para salvar", "Start a game to save")) / 2, 26, T("Entre no jogo para salvar", "Start a game to save"), RGB(88, 136, 208), DARK);
    else
        PlateText(ROW_X, 21, ROW_W, 26, true, v->pressed == HIT_STATE_NEW, T("+ NOVO", "+ NEW"));
    if (v->stateCount == 0)
        Big(W / 2 - BigWidth(T("Nenhum estado salvo", "No save states")) / 2, 98, T("Nenhum estado salvo", "No save states"), CYAN, DARK);
    for (int i = 0; i < STATE_CARDS && v->stateFirst + i < v->stateCount; i++) {
        const PortStateInfo* s = &v->cards[i];
        const int y = CARD_Y(i);
        const char* problem = StateProblem(s);
        Fill(ROW_X - 1, y - 1, ROW_W + 2, CARD_H + 2, PANEL_EDGE);
        Fill(ROW_X, y, ROW_W, CARD_H, v->pressed == HIT_STATE_CARD + i ? RGB(168, 24, 88) : PANEL);
        Fill(ROW_X, y, 8, CARD_H, problem ? RGB(16, 64, 112) : CYAN);
        snprintf(text, sizeof(text), "%d", v->stateCount - v->stateFirst - i);
        Big(ROW_X + 14, y + 3, text, RGB(248, 248, 248), DARK);
        Big(ROW_X + 44, y + 3, StateArea(s->area), CYAN, DARK);
        snprintf(text, sizeof(text), "E %d", s->energy);
        Big(ROW_X + 142, y + 3, text, RGB(248, 224, 64), DARK);
        snprintf(text, sizeof(text), "M %d", s->missiles);
        Big(ROW_X + 200, y + 3, text, RGB(248, 128, 160), DARK);
        snprintf(text, sizeof(text), "%d:%02d", s->hours, s->minutes);
        Small(ROW_X + 14, y + 25, text, RGB(144, 184, 248));
        if (problem)
            snprintf(text, sizeof(text), "%s", problem);
        else
            snprintf(text, sizeof(text), "%02d/%02d/%04d %02d:%02d", s->day, s->month, s->year, s->clockHours, s->clockMinutes);
        Small(ROW_X + 76, y + 25, text, problem ? RGB(248, 224, 64) : RGB(144, 184, 248));
    }
    if (v->stateCount > STATE_CARDS) {
        const int track = CARD_Y(STATE_CARDS - 1) + CARD_H - CARD_Y(0);
        const int h = MaxI(12, track * STATE_CARDS / v->stateCount);
        Fill(ROW_X + ROW_W + 6, CARD_Y(0), 4, track, DARK);
        Fill(ROW_X + ROW_W + 6, CARD_Y(0) + (track - h) * v->stateFirst / (v->stateCount - STATE_CARDS), 4, h, CYAN);
    }
}

static void DrawStateDetail(const View* v)
{
    const char* const names[] = { T("CARREGAR", "LOAD"), T("SUBSTITUIR", "REPLACE"), T("APAGAR", "DELETE") };
    const PortStateInfo* s = &v->state;
    const char* problem = StateProblem(s);
    const int x = SHOT_X + PORT_STATE_SHOT_W + 9;
    char text[40];

    Fill(SHOT_X - 1, SHOT_Y - 1, PORT_STATE_SHOT_W + 2, PORT_STATE_SHOT_H + 2, PANEL_EDGE);
    if (v->hasShot) {
        for (int y = 0; y < PORT_STATE_SHOT_H; y++) {
            for (int i = 0; i < PORT_STATE_SHOT_W; i++) {
                const unsigned c = sShotShown[y * PORT_STATE_SHOT_W + i];
                Dot(SHOT_X + i, SHOT_Y + y, RGB((c >> 11) * 255 / 31, (c >> 5 & 63) * 255 / 63, (c & 31) * 255 / 31));
            }
        }
    } else {
        Fill(SHOT_X, SHOT_Y, PORT_STATE_SHOT_W, PORT_STATE_SHOT_H, DARK);
        Big(SHOT_X + (PORT_STATE_SHOT_W - BigWidth(T("Sem imagem", "No picture"))) / 2, SHOT_Y + 52, T("Sem imagem", "No picture"), RGB(88, 136, 208), DARK);
    }

    Fill(x - 4, SHOT_Y - 1, W - 13 - (x - 4), PORT_STATE_SHOT_H + 2, PANEL_EDGE);
    Fill(x - 3, SHOT_Y, W - 14 - (x - 3), PORT_STATE_SHOT_H, PANEL);
    snprintf(text, sizeof(text), "%d", v->stateCount + 1 - v->stateOpen);
    Big(x, SHOT_Y + 3, text, RGB(248, 248, 248), DARK);
    Small(x, SHOT_Y + 24, StateArea(s->area), CYAN);
    snprintf(text, sizeof(text), s->maxEnergy < 1000 ? "E %d/%d" : "E %d", s->energy, s->maxEnergy); // as much as fits
    Small(x, SHOT_Y + 38, text, RGB(248, 224, 64));
    snprintf(text, sizeof(text), "M %d/%d", s->missiles, s->maxMissiles);
    Small(x, SHOT_Y + 50, text, RGB(248, 128, 160));
    snprintf(text, sizeof(text), "B %d/%d", s->powerBombs, s->maxPowerBombs);
    Small(x, SHOT_Y + 62, text, RGB(248, 128, 160));
    snprintf(text, sizeof(text), "%d:%02d", s->hours, s->minutes);
    Small(x, SHOT_Y + 76, text, RGB(144, 184, 248));
    snprintf(text, sizeof(text), "%02d/%02d/%02d", s->day, s->month, s->year % 100);
    Small(x, SHOT_Y + 92, text, RGB(144, 184, 248));
    snprintf(text, sizeof(text), "%02d:%02d", s->clockHours, s->clockMinutes);
    Small(x, SHOT_Y + 104, text, RGB(144, 184, 248));

    for (int i = 0; i < 3; i++) {
        const int hit = HIT_STATE_LOAD + i;
        if (i == 0 && problem) {
            Small(16, STATE_BUTTON_Y + 9, problem, RGB(248, 224, 64));
            continue;
        }
        if (i == 1 && v->title)
            continue; // nothing to save yet
        PlateText(12 + i * 100, STATE_BUTTON_Y, 96, 26, v->stateArmed == hit, v->pressed == hit,
                  v->stateArmed == hit ? T("CONFIRMA?", "SURE?") : names[i]);
    }
}

// ---- tanks, area by area --------------------------------------------------------------------

static void TankCount(int x, int y, int got, int all, uint32_t ink)
{
    char text[12];

    snprintf(text, sizeof(text), "%d/%d", got, all);
    Big(x - BigWidth(text) / 2, y, text, got >= all ? RGB(24, 248, 128) : ink, DARK);
}

static void DrawTanks(const View* v)
{
    static const char* const names[PORT_TANK_AREAS + 1] = { "MAIN DECK", "SECTOR 1", "SECTOR 2", "SECTOR 3", "SECTOR 4",
                                                            "SECTOR 5", "SECTOR 6", "TOTAL" };
    const char* const heads[] = { T("ENERGIA", "ENERGY"), T("MISSIL", "MISSILE"), T("BOMBA", "BOMB"), "TOTAL" };
    static const int columns[] = { 124, 184, 236, 282 };
    static const uint32_t inks[] = { RGB(248, 224, 64), RGB(248, 128, 160), RGB(144, 184, 248), RGB(248, 248, 248) };
    int got[PORT_TANK_KINDS + 1] = { 0 }, all[PORT_TANK_KINDS + 1] = { 0 };

    if (v->s.area < 0) {
        Big(W / 2 - BigWidth(T("Entre no jogo para ver os itens", "Start a game to see the items")) / 2, 90, T("Entre no jogo para ver os itens", "Start a game to see the items"), CYAN, DARK);
        return;
    }
    Fill(13, 19, 294, 151, PANEL_EDGE);
    Fill(14, 20, 292, 149, PANEL);
    Fill(14, 20, 292, 14, NAVY);
    for (int k = 0; k <= PORT_TANK_KINDS; k++)
        Small(columns[k] - (int)strlen(heads[k]) * 4, 23, heads[k], inks[k]);
    for (int a = 0; a <= PORT_TANK_AREAS; a++) {
        const int y = 36 + a * 16 + (a == PORT_TANK_AREAS ? 3 : 0);
        int sumGot = 0, sumAll = 0;
        if (a == PORT_TANK_AREAS)
            Fill(18, y - 2, 284, 1, CYAN);
        else if (a == v->s.area)
            Fill(14, y - 1, 292, 16, RGB(168, 24, 88)); // where Samus is
        Big(22, y, names[a], CYAN, DARK);
        for (int k = 0; k < PORT_TANK_KINDS; k++) {
            const int g = a < PORT_TANK_AREAS ? v->s.tanks[a][k] : got[k], n = a < PORT_TANK_AREAS ? v->s.tanksAll[a][k] : all[k];
            TankCount(columns[k], y, g, n, inks[k]);
            sumGot += g, sumAll += n;
            if (a < PORT_TANK_AREAS)
                got[k] += g, all[k] += n;
        }
        TankCount(columns[PORT_TANK_KINDS], y, sumGot, sumAll, inks[PORT_TANK_KINDS]);
    }
}

static void DrawMenu(View* v)
{
    for (int y = 0; y < PANEL_H; y += 8) {
        for (int x = 0; x < W; x += 8)
            MapTile(MAP_TILE_BLANK, x, y, 1);
    }
    if (v->menu == MENU_ROOT) {
        for (int i = 0; i < MENU_COUNT; i++)
            DrawRow(i, MenuName(i), NULL, true, v->pressed == HIT_ROW + i);
        DrawFrame(v, "MENU");
        return;
    }
    if (v->menu == MENU_STATES) {
        if (v->stateOpen)
            DrawStateDetail(v);
        else
            DrawStateList(v);
        PlateText(W / 2 - 50, 174, 100, 25, false, v->pressed == HIT_BACK, T("VOLTAR", "BACK"));
        DrawFrame(v, MenuName(MENU_STATES));
        return;
    }
    if (v->menu == MENU_ITEMS) {
        DrawTanks(v);
        PlateText(W / 2 - 50, 174, 100, 25, false, v->pressed == HIT_BACK, T("VOLTAR", "BACK"));
        DrawFrame(v, MenuName(MENU_ITEMS));
        return;
    }
    Row rows[MAX_ROWS];
    const int n = MenuRows(v->menu, &v->settings, rows);
    for (int i = 0; i < n; i++)
        DrawRow(i, rows[i].name, rows[i].value, rows[i].setting != NULL, v->pressed == HIT_ROW + i);
    PlateText(W / 2 - 50, 174, 100, 25, false, v->pressed == HIT_BACK, T("VOLTAR", "BACK"));
    DrawFrame(v, "MENU");
}

// ---- interface: drawing ------------------------------------------------------------------

static int sKnownArea = -2; // the one in known and all

bool Port_BottomSnapshot(void)
{
    const struct PortGameStatus* s = Port_ExtrasStatus();
    static bool sWasTitle = true;
    static bool sFirst = true;
    View* v = &sNow;

    v->s = *s;
    // Not part of the picture, or shown by another field.
    v->s.map = v->s.mapAll = NULL;
    v->s.seconds = 0;
    v->s.events = v->s.damage = v->s.fallHeight = v->s.shake = v->s.powerBombBlast = v->s.ball = 0;
    v->s.playing = v->s.paused = 0;
    v->title = s->title;
    v->intro = Port_IntroPlaying();
    v->dark = !s->title && s->area < 0 && !s->playing && !s->paused;
    if (v->title && v->page == PAGE_MAP)
        v->page = PAGE_SAMUS;
    if (v->title != sWasTitle && !v->dark) {
        sWasTitle = v->title;
        v->page = v->title ? PAGE_SAMUS : PAGE_MAP;
        v->menu = MENU_ROOT;
        v->objective = false;
        v->stateOpen = v->stateArmed = 0;
        v->armMissiles = v->armBombs = false;
    }
    if (v->title || v->dark) {
        // The game's clock and Samus' numbers are of no use there.
        memset(&v->s, 0, sizeof(v->s));
        v->s.area = -1;
        sKnownArea = -2; // the next map can be another file's
    }
    v->settings = gPortBottomSettings;

    if (s->area >= 0 && s->area != sLastArea) {
        sLastArea = v->area = s->area;
        sManual = false;
    }
    if (s->area >= 0 && (s->mapX != sLastX || s->mapY != sLastY)) {
        sLastX = s->mapX;
        sLastY = s->mapY;
        if (!sTouch.held && v->area == s->area)
            sManual = false;
    }
    v->ownArea = v->area == s->area;
    if (s->playing && s->map && s->mapAll) {
        if (v->ownArea) {
            memcpy(v->known, s->map, sizeof(v->known));
            memcpy(v->all, s->mapAll, sizeof(v->all));
            sKnownArea = v->area;
        } else if (v->area != sKnownArea) {
            Port_AreaMap(v->area, v->known, v->all);
            sKnownArea = v->area;
        }
    } else if (s->paused && v->area != sKnownArea) {
        // The first talk of a new game comes before any room.
        Port_AreaMap(v->area, v->known, v->all);
        sKnownArea = v->area;
    }
    memset(v->tanks, 0, sizeof(v->tanks));
    v->tankCount = v->settings.spoilers && !v->title && !v->dark ? Port_AreaTanks(v->area, v->tanks) : 0;
    if (!v->title && !v->dark && v->page == PAGE_MAP) {
        UpdateCamera(v);
        v->icon = (int)(Port_FrameCount() / 16 % 64);
    } else {
        v->icon = 0;
    }
    if (v->objective && v->text[0] == 0) {
        const unsigned short* p = Port_ObjectiveText();
        unsigned n = 0;
        for (; p && *p != 0xFF00 && n < sizeof(v->text) / sizeof(v->text[0]) - 1; n++)
            v->text[n] = *p++;
        v->text[n] = 0xFF00;
    }

    memset(v->cards, 0, sizeof(v->cards));
    if (v->menu == MENU_STATES) {
        v->stateFirst = ClampI(v->stateFirst, 0, MaxI(0, v->stateCount - STATE_CARDS));
        for (int i = 0; i < STATE_CARDS && v->stateFirst + i < v->stateCount; i++)
            v->cards[i] = sStates[v->stateFirst + i];
        if (v->stateOpen)
            v->state = sStates[v->stateOpen - 1];
    }

    if (!sFirst && memcmp(&sNow, &sShown, sizeof(sNow)) == 0)
        return false;
    if (sNow.shot != sShown.shot)
        memcpy(sShotShown, sShotNext, sizeof(sShotShown));
    sFirst = false;
    sShown = sNow;
    return true;
}

void Port_BottomDraw(uint32_t* pixels, int pitch)
{
    View* v = &sShown;

    sPx = pixels;
    sPitch = pitch;
    if (!Prepare() || v->dark) {
        Fill(0, 0, W, H, RGB(0, 0, 0));
        return;
    }
    switch (v->page) {
    case PAGE_MAP:
        DrawMap(v);
        break;
    case PAGE_SAMUS:
        if (v->title)
            DrawTitle(v);
        else
            DrawSamus(v);
        break;
    default:
        DrawMenu(v);
        break;
    }
    DrawTabs(v);
}

int Port_BottomSkipText(uint32_t* pixels, int pitch)
{
    const char* question = T("Pular a história?", "Skip the story?");
    const char* const answers[] = { T("A: sim", "A: yes"), T("B: não", "B: no") };
    const int w = 240;

    if (!Prepare())
        return 0;
    sPx = pixels;
    sPitch = pitch;
    Fill(0, 0, w, PORT_BOTTOM_SKIP_H, PANEL_EDGE);
    Fill(2, 2, w - 4, PORT_BOTTOM_SKIP_H - 4, PANEL);
    Fill(2, 2, w - 4, 4, CYAN);
    Big((w - BigWidth(question)) / 2, 16, question, RGB(248, 248, 248), DARK);
    for (int i = 0; i < 2; i++)
        Big(w * (1 + i * 2) / 4 - BigWidth(answers[i]) / 2, 44, answers[i], CYAN, DARK);
    return w;
}

int Port_BottomPausedText(uint32_t* pixels, int pitch)
{
    const char* s = T("PAUSADO", "PAUSED");
    const int w = BigWidth(s) * 2 + 40;
    int x = 20;

    if (!Prepare())
        return 0;
    sPx = pixels;
    sPitch = pitch;
    Fill(0, 0, w, PORT_BOTTOM_PAUSED_H, PANEL_EDGE);
    Fill(2, 2, w - 4, PORT_BOTTOM_PAUSED_H - 4, PANEL);
    Fill(2, 2, w - 4, 4, CYAN);
    while (*s) {
        const unsigned code = NextChar(&s);
        GameChar(x, 10, code, RGB(248, 248, 248), DARK, 2);
        x += GameCharWidth(code) * 2;
    }
    return w;
}

// ---- interface: input ----------------------------------------------------------------------

static bool In(int x, int y, int rx, int ry, int rw, int rh)
{
    return x >= rx && y >= ry && x < rx + rw && y < ry + rh;
}

static int HitTest(int x, int y)
{
    const View* v = &sNow;

    if (v->dark)
        return HIT_NONE;
    if (y >= PANEL_H && v->title)
        return HIT_TAB + (v->page == PAGE_MENU ? PAGE_SAMUS : PAGE_MENU);
    if (y >= PANEL_H)
        return HIT_TAB + ClampI((x - 4) / 104, 0, 2);
    if (v->page == PAGE_MAP) {
        if (y < 26 && x >= 60 && x < 260)
            return x < W / 2 ? HIT_PREV_AREA : HIT_NEXT_AREA;
        if ((v->s.items & PORT_ITEM_MISSILES) && In(x, y, HUD_MISSILES_X - 1, HUD_Y - 6, HUD_MISSILES_W + 2, HUD_H + 10))
            return HIT_MISSILES;
        if ((v->s.items & PORT_ITEM_POWER_BOMBS) && In(x, y, HUD_BOMBS_X - 1, HUD_Y - 6, HUD_BOMBS_W + 6, HUD_H + 10))
            return HIT_POWER_BOMBS;
        if (In(x, y, 8, 168, 96, 40))
            return HIT_OBJECTIVE;
        return HIT_MAP;
    }
    if (v->page == PAGE_MENU && v->menu == MENU_STATES) {
        if (y >= 172)
            return HIT_BACK;
        if (v->stateOpen) {
            if (y < STATE_BUTTON_Y - 2)
                return HIT_NONE;
            const int hit = HIT_STATE_LOAD + ClampI((x - 10) / 100, 0, 2);
            if ((hit == HIT_STATE_LOAD && StateProblem(&sStates[v->stateOpen - 1])) || (hit == HIT_STATE_OVERWRITE && v->title))
                return HIT_NONE;
            return hit;
        }
        if (y < CARD_Y(0) - 2)
            return v->title ? HIT_NONE : HIT_STATE_NEW;
        const int card = (y - CARD_Y(0) + 2) / 41;
        return card < STATE_CARDS && v->stateFirst + card < v->stateCount ? HIT_STATE_CARD + card : HIT_NONE;
    }
    if (v->page == PAGE_MENU) {
        Row rows[MAX_ROWS];
        const int n = v->menu == MENU_ROOT ? MENU_COUNT : MenuRows(v->menu, &gPortBottomSettings, rows);
        for (int i = 0; i < n; i++) {
            if (In(x, y, ROW_X, ROW_Y(i) - 1, ROW_W, 25))
                return HIT_ROW + i;
        }
        if (v->menu != MENU_ROOT && y >= 168)
            return HIT_BACK;
    }
    return HIT_NONE;
}

static void ChangeArea(int step)
{
    if (sLastArea < 0)
        return;
    sNow.area = (sNow.area + step + 7) % 7;
    sNow.objective = false;
    sManual = false;
}

static void SetPage(int page)
{
    // The current page's button goes back to its start.
    if (page == sNow.page) {
        sManual = false;
        if (sLastArea >= 0)
            sNow.area = sLastArea;
    }
    sNow.page = page;
    sNow.menu = MENU_ROOT;
    sNow.objective = false;
    sNow.stateOpen = sNow.stateArmed = 0;
}

static void ChangeSetting(int row, int step)
{
    Row rows[MAX_ROWS];

    if (row >= MenuRows(sNow.menu, &gPortBottomSettings, rows) || !rows[row].setting)
        return;
    *rows[row].setting = (*rows[row].setting + step + rows[row].count) % rows[row].count;
    sSettingsChanged = true;
}

static void AskState(PortStateAction action)
{
    sStateAction = action;
    sStateActionId = sNow.stateOpen ? sStates[sNow.stateOpen - 1].id : 0;
}

static void TapState(int hit)
{
    View* v = &sNow;

    if (hit == HIT_STATE_NEW) {
        AskState(PORT_STATE_ACTION_NEW);
        v->stateFirst = 0;
    } else if (hit < HIT_STATE_LOAD) {
        v->stateOpen = v->stateFirst + hit - HIT_STATE_CARD + 1;
        v->state = sStates[v->stateOpen - 1];
        v->hasShot = false;
        AskState(PORT_STATE_ACTION_OPEN);
    } else if (v->stateArmed != hit) {
        v->stateArmed = hit; // each one loses something: it takes two taps
        return;
    } else {
        AskState(hit == HIT_STATE_LOAD ? PORT_STATE_ACTION_LOAD :
                 hit == HIT_STATE_OVERWRITE ? PORT_STATE_ACTION_OVERWRITE : PORT_STATE_ACTION_DELETE);
        if (hit != HIT_STATE_LOAD)
            v->stateOpen = 0;
    }
    v->stateArmed = 0;
}

static void Tap(int hit, int x, int y)
{
    View* v = &sNow;

    if (hit >= HIT_STATE_NEW && hit < HIT_ROW) {
        TapState(hit);
        return;
    }
    v->stateArmed = 0;
    if (hit == HIT_BACK && v->menu == MENU_STATES && v->stateOpen) {
        v->stateOpen = 0;
        return;
    }
    if (hit >= HIT_TAB && hit < HIT_TAB + 3) {
        SetPage(hit - HIT_TAB);
    } else if (hit >= HIT_ROW) {
        const int row = hit - HIT_ROW;
        if (v->menu == MENU_ROOT) {
            v->menu = row;
        } else {
            // The right half goes up, the left half down.
            ChangeSetting(row, x < W / 2 ? -1 : 1);
        }
    } else if (hit == HIT_BACK) {
        v->menu = MENU_ROOT;
    } else if (hit == HIT_MISSILES) {
        v->armMissiles = !v->armMissiles;
    } else if (hit == HIT_POWER_BOMBS) {
        v->armBombs = !v->armBombs;
    } else if (hit == HIT_PREV_AREA || hit == HIT_NEXT_AREA) {
        ChangeArea(hit == HIT_NEXT_AREA ? 1 : -1);
    } else if (hit == HIT_OBJECTIVE || v->objective) {
        v->objective = !v->objective;
        v->text[0] = 0;
    } else if (hit == HIT_MAP) {
        const uint64_t now = Port_FrameCount();
        if (now - sTouch.lastTap < 24 && abs(x - sTouch.tapX) < 24 && abs(y - sTouch.tapY) < 24) {
            // Two taps: bring closer what is under the finger, or go back.
            if (v->zoom == 1) {
                v->camX += x - MAP_CX;
                v->camY += y - MAP_CY;
                sManual = true;
                v->zoom = 2;
            } else {
                sManual = false;
                v->zoom = 1;
            }
            sTouch.lastTap = 0;
        } else {
            sTouch.lastTap = now;
            sTouch.tapX = x;
            sTouch.tapY = y;
        }
    }
}

void Port_BottomTouch(bool held, int x, int y)
{
    static int sRestX, sRestY; // less than a map pixel

    if (held && !sTouch.held) {
        sTouch.startX = sTouch.lastX = x;
        sTouch.startY = sTouch.lastY = y;
        sTouch.dragging = false;
        sRestX = sRestY = 0;
        sNow.pressed = HitTest(x, y);
    } else if (held) {
        if (sNow.pressed == HIT_MAP && !sNow.objective) {
            if (!sTouch.dragging && abs(x - sTouch.startX) + abs(y - sTouch.startY) > 5)
                sTouch.dragging = true;
            if (sTouch.dragging) {
                sRestX += sTouch.lastX - x;
                sRestY += sTouch.lastY - y;
                sNow.camX += sRestX / sNow.zoom;
                sNow.camY += sRestY / sNow.zoom;
                sRestX %= sNow.zoom;
                sRestY %= sNow.zoom;
                sManual = true;
            }
        }
        if (sNow.page == PAGE_MENU && sNow.menu == MENU_STATES && !sNow.stateOpen && sTouch.startY < 172) {
            // The list moves a card at a time.
            if (abs(y - sTouch.startY) > 20) {
                sTouch.dragging = true;
                sNow.pressed = HIT_NONE;
            }
            if (sTouch.dragging) {
                const int step = (sTouch.startY - y) / 41;
                sNow.stateFirst = ClampI(sNow.stateFirst + step, 0, MaxI(0, sNow.stateCount - STATE_CARDS));
                sTouch.startY -= step * 41;
            }
        }
        sTouch.lastX = x;
        sTouch.lastY = y;
    } else if (sTouch.held) {
        // A button counts when the finger leaves it.
        if (!sTouch.dragging && sNow.pressed != HIT_NONE && HitTest(sTouch.lastX, sTouch.lastY) == sNow.pressed)
            Tap(sNow.pressed, sTouch.lastX, sTouch.lastY);
        sNow.pressed = HIT_NONE;
    }
    sTouch.held = held;
}

void Port_BottomKeys(uint16_t down, uint16_t held)
{
    if (down & PORT_KEY_R)
        SetPage((sNow.page + 1) % 3);
    if (down & PORT_KEY_L)
        SetPage((sNow.page + 2) % 3);
    if (sNow.page != PAGE_MAP)
        return;
    if (held & (PORT_KEY_LEFT | PORT_KEY_RIGHT | PORT_KEY_UP | PORT_KEY_DOWN)) {
        sNow.camX += (held & PORT_KEY_RIGHT ? 2 : 0) - (held & PORT_KEY_LEFT ? 2 : 0);
        sNow.camY += (held & PORT_KEY_DOWN ? 2 : 0) - (held & PORT_KEY_UP ? 2 : 0);
        sManual = true;
    }
    if (down & PORT_KEY_A)
        sNow.zoom = 3 - sNow.zoom;
    if (down & PORT_KEY_B)
        sManual = false;
}

PortStateAction Port_BottomStateAction(int* id)
{
    const PortStateAction action = sStateAction;

    sStateAction = PORT_STATE_ACTION_NONE;
    *id = sStateActionId;
    return action;
}

void Port_BottomSetStates(const PortStateInfo* list, int count)
{
    // The one shown in full stays, wherever it is now.
    const int id = sNow.stateOpen ? sNow.state.id : 0;

    sStates = list;
    sNow.stateCount = count;
    if (!sNow.stateOpen)
        return;
    sNow.stateOpen = 0;
    for (int i = 0; i < count; i++) {
        if (list[i].id == id)
            sNow.stateOpen = i + 1;
    }
}

void Port_BottomSetStateShot(const uint16_t* pixels)
{
    sNow.hasShot = pixels != NULL;
    if (pixels)
        memcpy(sShotNext, pixels, sizeof(sShotNext));
    sNow.shot++;
}

void Port_BottomStateLoaded(void)
{
    SetPage(PAGE_MAP);
    sNow.armMissiles = sNow.armBombs = false;
    sKnownArea = -2;
}

void Port_BottomSetPaused(bool paused) { sNow.paused = paused; }

void Port_BottomSetClock(int hours, int minutes)
{
    sNow.clockH = hours;
    sNow.clockM = minutes;
}

void Port_BottomSetInfo(const char* version, const char* console)
{
    sVersion = version;
    sConsole = console;
}

static bool sFireCharges;

int Port_HudBelow(void) { return gPortBottomSettings.hudBelow; }

int Port_MissileChargesWithFire(void)
{
    return sFireCharges;
}

uint16_t Port_BottomGameKeys(uint16_t keys)
{
    const struct PortGameStatus* s = Port_ExtrasStatus();
    bool* arm = s->ball ? &sNow.armBombs : &sNow.armMissiles;
    const bool r = (keys & PORT_KEY_R) != 0;

    sFireCharges = false;
    if (!s->playing || s->demo) {
        sHeldR = r;
        return keys;
    }
    if (gPortBottomSettings.armToggle) {
        if (r && !sHeldR)
            *arm = !*arm;
        keys = *arm ? keys | PORT_KEY_R : keys & ~PORT_KEY_R;
    } else if (*arm) {
        keys ^= PORT_KEY_R; // on: holding R goes back to the beam
    }
    sHeldR = r;
    sFireCharges = sNow.armMissiles;
    return keys;
}

bool Port_BottomSettingsChanged(void)
{
    const bool changed = sSettingsChanged;
    sSettingsChanged = false;
    return changed;
}
