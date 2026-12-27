// SPDX-License-Identifier: GPL-3.0-or-later
// Metroid Fusion 3DS — the touch screen, 320x240.
//
// Everything is made of the pause screen's own graphics, read from the
// player's ROM: the metal frame (stretched from 240x160), the map tiles, the
// status page's Samus and numbers, and the two fonts.
#include "bottom_screen.h"
#include "bottom_art.h"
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
    HIT_ROW, // + menu row
};

typedef struct View {
    bool title; // no game yet: only the menu works
    bool dark;  // a scene: nothing to show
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
    unsigned short text[256]; // the mission
} View;

static View sNow = { .title = true, .menu = MENU_ROOT, .zoom = 1 }, sShown;

static struct {
    int startX, startY, lastX, lastY;
    bool held, dragging;
    uint64_t lastTap;
    int tapX, tapY;
} sTouch;
static bool sManual; // the map was moved: it stays until Samus walks to another cell
static int sLastX, sLastY, sLastArea = -1;
static bool sSettingsChanged;
static bool sHeldR;
static const char* sVersion = "";
static const char* sConsole = "";

// ---- graphics, once ----------------------------------------------------------------

static bool sReady;
static struct PortBottomArt sArt;
static uint32_t sPal[256], sObjPal[256];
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

// In tiles, by shape and size.
static const uint8_t sSpriteSizes[3][4][2] = { { { 1, 1 }, { 2, 2 }, { 4, 4 }, { 8, 8 } },
                                               { { 2, 1 }, { 4, 1 }, { 4, 2 }, { 8, 4 } },
                                               { { 1, 2 }, { 1, 4 }, { 2, 4 }, { 4, 8 } } };

static void Sprite(int id, int frame, int x, int y)
{
    const unsigned short* p = Port_PauseSprite(id, frame);

    // The first ones are in front.
    for (int part = *p - 1; part >= 0; part--) {
        const unsigned a0 = p[1 + part * 3], a1 = p[2 + part * 3], a2 = p[3 + part * 3];
        const unsigned shape = a0 >> 14;
        if (shape > 2)
            continue;
        const int w = sSpriteSizes[shape][a1 >> 14][0] * 8, h = sSpriteSizes[shape][a1 >> 14][1] * 8;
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
    static const char* const names[] = { "MAPA", "SAMUS", "MENU" };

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
#define MAP_TILE_BLANK 0xA0

static const char* AreaTitle(int area)
{
    static const char* const names[] = { "MAIN DECK",    "SECTOR 1 SRX", "SECTOR 2 TRO", "SECTOR 3 PYR",
                                         "SECTOR 4 AQA", "SECTOR 5 ARC", "SECTOR 6 NOC" };
    return area >= 0 && area < 7 ? names[area] : "MAPA";
}

static bool IsBlank(unsigned entry)
{
    return (entry & 0x3FF) == MAP_TILE_BLANK || (entry & 0x3FF) == 0;
}

static unsigned Cell(const View* v, int x, int y)
{
    if (x < 0 || y < 0 || x >= PORT_MAP_SIZE || y >= PORT_MAP_SIZE)
        return MAP_TILE_BLANK;
    const unsigned known = v->known[y * PORT_MAP_SIZE + x];
    const unsigned all = v->all[y * PORT_MAP_SIZE + x];
    if (v->settings.spoilers && IsBlank(known) && !IsBlank(all))
        return all & 0xFFF; // as a downloaded room Samus hasn't been to
    return known;
}

static void MapTile(unsigned entry, int x, int y, int zoom)
{
    const uint32_t* pal = sPal + (entry >> 12 < 3 ? entry >> 12 : 0) * 16;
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

// The camera: the whole map if it fits, else around Samus without going far
// past the edges.
static int Follow(int first, int last, int target, int room)
{
    const int lo = first * 8, hi = (last + 1) * 8;
    return hi - lo <= room ? (lo + hi) / 2 : ClampI(target * 8 + 4, lo + room / 2, hi - room / 2);
}

static void UpdateCamera(View* v)
{
    int x0, y0, x1, y1;

    Bounds(v, &x0, &y0, &x1, &y1);
    if (sManual) {
        v->camX = ClampI(v->camX, x0 * 8, (x1 + 1) * 8);
        v->camY = ClampI(v->camY, y0 * 8, (y1 + 1) * 8);
        return;
    }
    const int x = v->ownArea ? v->s.mapX : (x0 + x1) / 2, y = v->ownArea ? v->s.mapY : (y0 + y1) / 2;
    v->camX = Follow(x0, x1, x, 296 / v->zoom);
    v->camY = Follow(y0, y1, y, 176 / v->zoom);
}

static void ArmButton(const View* v, int y, bool on, bool pressed, int icon, int count)
{
    char text[8];
    const uint32_t* src = sStatus + 17 * 256 + icon;

    // The status page's icon, twice as big, and what is left.
    Plate(12, y, 44, 34, on, pressed);
    for (int r = 0; r < 7; r++) {
        for (int c = 0; c < 9; c++) {
            const uint32_t p = src[r * 256 + c];
            // Leave out the green strip it is drawn on.
            const int red = p & 0xFF, green = p >> 8 & 0xFF, blue = p >> 16 & 0xFF;
            if (p && !(green > red + 24 && green > blue + 24))
                Fill(25 + c * 2, y + 6 + r * 2, 2, 2, p);
        }
    }
    snprintf(text, sizeof(text), "%d", count);
    Small(34 - (int)strlen(text) * 4, y + 21, text, PlateInk(on));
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
    Small(27, 61, "OBJETIVO", NAVY);
    if (!p[0] || p[0] == 0xFF00) {
        Big(left, y, "Nenhum objetivo agora.", TEXT_ON, DARK);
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

static void DrawMap(const View* v)
{
    const int cell = 8 * v->zoom;
    const int ox = MAP_CX - v->camX * v->zoom, oy = MAP_CY - v->camY * v->zoom;
    const int cx0 = (ox > 0 ? -((ox + cell - 1) / cell) : -ox / cell), cy0 = (oy > 0 ? -((oy + cell - 1) / cell) : -oy / cell);

    for (int cy = cy0; oy + cy * cell < PANEL_H; cy++) {
        for (int cx = cx0; ox + cx * cell < W; cx++)
            MapTile(Cell(v, cx, cy), ox + cx * cell, oy + cy * cell, v->zoom);
    }
    if (v->ownArea) {
        const int x = ox + v->s.mapX * cell + cell / 2, y = oy + v->s.mapY * cell + cell / 2;
        Sprite(1, v->icon, x, y);
    }
    for (int level = 1; level <= 4; level++)
        Sprite(Port_SecuritySprite(level, v->s.securityLevel >= level), 0, 289, 41);

    DrawFrame(v, AreaTitle(v->area));
    {
        const int half = (int)strlen(AreaTitle(v->area)) * 4 + 3;
        Arrow(W / 2 - half - 23, 7, -1, v->pressed == HIT_PREV_AREA);
        Arrow(W / 2 + half + 16, 7, 1, v->pressed == HIT_NEXT_AREA);
    }
    if (v->s.items & PORT_ITEM_MISSILES)
        ArmButton(v, 36, v->armMissiles, v->pressed == HIT_MISSILES, 97, v->s.missiles);
    if (v->s.items & PORT_ITEM_POWER_BOMBS)
        ArmButton(v, 74, v->armBombs, v->pressed == HIT_POWER_BOMBS, 169, v->s.powerBombs);
    PlateText(14, 176, 84, 25, v->objective, v->pressed == HIT_OBJECTIVE, "OBJETIVO");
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

// Before a game is loaded.
// Samus in the elevator, as in the scenes between sectors: the shaft and its
// rails go down behind her and a light passes over her. 240x160 pixels
// enlarged 1.5 times, like the top screen's.
enum { ELEVATOR_ROWS = 160, SAMUS_X = 120, SAMUS_Y = 120, RAIL_X = 120, RAIL_Y = 104 };

static struct {
    bool ready, failed;
    uint32_t* shaft; // 256x256
    uint32_t* light; // 256x256
    uint32_t* rail;  // 256x256, 0 = transparent
    uint32_t* samus; // 256x256
} sElevator;

static void ComposeSprite(const unsigned short* p, const uint8_t* tiles, const uint32_t* pal, int x, int y, uint32_t* out)
{
    // The first ones are in front.
    for (int part = *p - 1; part >= 0; part--) {
        const unsigned a0 = p[1 + part * 3], a1 = p[2 + part * 3], a2 = p[3 + part * 3];
        const unsigned shape = a0 >> 14;
        if (shape > 2)
            continue;
        const int w = sSpriteSizes[shape][a1 >> 14][0] * 8, h = sSpriteSizes[shape][a1 >> 14][1] * 8;
        for (int r = 0; r < h; r++) {
            for (int c = 0; c < w; c++) {
                const int sx = a1 & 0x1000 ? w - 1 - c : c, sy = a1 & 0x2000 ? h - 1 - r : r;
                const unsigned tile = ((a2 & 0x3FF) + sy / 8 * 32 + sx / 8) & 0x3FF;
                const int v = tiles[tile * 32 + sy % 8 * 4 + sx % 8 / 2] >> (sx & 1) * 4 & 15;
                const unsigned px = (x + a1 + c) & 0x1FF, py = (y + a0 + r) & 0xFF;
                if (v && px < 256)
                    out[py * 256 + px] = pal[(a2 >> 12) * 16 + v];
            }
        }
    }
}

static void PrepareElevator(void)
{
    struct PortElevatorArt art;
    uint32_t pal[256];
    uint16_t map[32 * 32];
    uint8_t* gfx = calloc(1, 0x10000);
    uint8_t* obj = calloc(1, 0x8000 + 0x4000);

    sElevator.shaft = calloc(4 * 256 * 256, sizeof(uint32_t));
    if (!gfx || !obj || !sElevator.shaft) {
        Port_Log("no memory for the title's picture");
        free(gfx);
        free(obj);
        free(sElevator.shaft);
        sElevator.shaft = NULL;
        sElevator.failed = true;
        return;
    }
    sElevator.light = sElevator.shaft + 256 * 256;
    sElevator.rail = sElevator.light + 256 * 256;
    sElevator.samus = sElevator.rail + 256 * 256;

    Port_ElevatorArt(&art);
    LZ77UncompWram(art.bgGfxLz, gfx);
    LZ77UncompWram(art.objGfxLz, obj + 0x2000);
    for (int i = 0; i < 256; i++)
        pal[i] = Color(i < 0xB0 ? art.bgPal + i * 2 : art.textPal + i * 2);
    for (int layer = 0; layer < 2; layer++) {
        uint32_t* out = layer ? sElevator.light : sElevator.shaft;
        memset(map, 0, sizeof(map));
        LZ77UncompWram(layer ? art.lightLz : art.shaftLz, map);
        for (int y = 0; y < 256; y++) {
            for (int x = 0; x < 256; x++) {
                const unsigned e = map[y / 8 * 32 + x / 8];
                const int tx = e & 0x400 ? 7 - x % 8 : x % 8, ty = e & 0x800 ? 7 - y % 8 : y % 8;
                const int v = gfx[(e & 0x3FF) * 32 + ty * 4 + tx / 2] >> (tx & 1) * 4 & 15;
                out[y * 256 + x] = v ? pal[(e >> 12) * 16 + v] : layer ? 0 : 0xFF000000u;
            }
        }
    }
    for (int i = 0; i < 6 * 16; i++)
        pal[i] = Color(art.objPal + i * 2);
    ComposeSprite(art.samus, obj, pal, SAMUS_X, SAMUS_Y, sElevator.samus);
    ComposeSprite(art.rail, obj, pal, RAIL_X, RAIL_Y, sElevator.rail);
    free(gfx);
    free(obj);
    sElevator.ready = true;
}

// A light of 16ths over a color, each part up to its limit.
static uint32_t Lit(uint32_t c, uint32_t light, int sixteenths)
{
    uint32_t out = 0xFF000000u;

    for (int shift = 0; shift < 24; shift += 8)
        out |= (uint32_t)MinI((int)(c >> shift & 255) + (int)(light >> shift & 255) * sixteenths / 16, 248) << shift;
    return out;
}

static void DrawTitle(const View* v)
{
    if (!sElevator.ready && !sElevator.failed)
        PrepareElevator();
    if (sElevator.ready) {
        const int t = v->icon;
        // The light grows and fades between 4 and 10 parts of 16.
        const int step = t / 4 % 12, strength = 4 + (step < 6 ? step : 12 - step);
        for (int y = 0; y < PANEL_H; y++) {
            const int gy = MaxI(y - 6, 0) * 2 / 3;
            const uint32_t* shaft = sElevator.shaft + ((gy - t) & 255) * 256;
            const uint32_t* light = sElevator.light + ((gy - t * 3) & 255) * 256;
            const uint32_t* rail = sElevator.rail + ((gy - t * 2) & 255) * 256;
            const uint32_t* samus = sElevator.samus + gy * 256;
            const uint32_t* frame = sFrame + y * W;
            uint32_t* dst = sPx + y * sPitch;
            for (int x = 0; x < W; x++) {
                const int gx = (x + 20) * 2 / 3;
                if (frame[x])
                    dst[x] = frame[x];
                else if (samus[gx])
                    dst[x] = light[gx] ? Lit(samus[gx], light[gx], strength) : samus[gx];
                else
                    dst[x] = rail[gx] ? rail[gx] : shaft[gx];
            }
        }
    } else {
        Fill(0, 0, W, PANEL_H, NAVY);
        CopyStatus(80, 40, 64, 112, 128, 48, CYAN); // without the lines to the equipment
    }
    DrawFrame(v, "METROID FUSION");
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

static const char* const sMenuNames[MENU_COUNT] = { "ESTADOS SALVOS", "CONTROLES", "JOGO", "TELA", "SOM", "ITENS", "GERAL" };

static bool MenuReady(int menu)
{
    return menu != MENU_STATES && menu != MENU_ITEMS;
}

static const char* const sPictureNames[PORT_PICTURE_COUNT] = { "Tela inteira", "Normal", "Original 1:1" };

static int MenuRows(int menu, PortBottomSettings* set, Row* rows)
{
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
        ROW("Pular / atirar", &set->swapButtons, 2, set->swapButtons ? "B / A" : "A / B");
        ROW("Botão R", &set->armToggle, 2, set->armToggle ? "Liga e desliga" : "Segurar");
        ROW("Mirar na diagonal", NULL, 0, "L ou ZL");
        ROW("Pausar", NULL, 0, "START");
        break;
    case MENU_GAME:
        ROW("SPOILERS (mapa todo)", &set->spoilers, 2, set->spoilers ? "Sim" : "Não");
        break;
    case MENU_SCREEN:
        ROW("Imagem", &set->picture, PORT_PICTURE_COUNT, "%s", sPictureNames[set->picture]);
        break;
    case MENU_SOUND:
        ROW("Volume", &set->volume, 11, "%d", set->volume);
        break;
    case MENU_ABOUT:
        ROW("Versão", NULL, 0, "%s", sVersion);
        ROW("Modo", NULL, 0, "%s", sConsole);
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

static void DrawMenu(View* v)
{
    for (int y = 0; y < PANEL_H; y += 8) {
        for (int x = 0; x < W; x += 8)
            MapTile(MAP_TILE_BLANK, x, y, 1);
    }
    if (v->menu == MENU_ROOT) {
        for (int i = 0; i < MENU_COUNT; i++)
            DrawRow(i, sMenuNames[i], MenuReady(i) ? NULL : "em breve", MenuReady(i), v->pressed == HIT_ROW + i);
        DrawFrame(v, "MENU");
        return;
    }
    Row rows[MAX_ROWS];
    const int n = MenuRows(v->menu, &v->settings, rows);
    for (int i = 0; i < n; i++)
        DrawRow(i, rows[i].name, rows[i].value, rows[i].setting != NULL, v->pressed == HIT_ROW + i);
    PlateText(W / 2 - 50, 174, 100, 25, false, v->pressed == HIT_BACK, "VOLTAR");
    DrawFrame(v, "MENU");
}

// ---- interface: drawing ------------------------------------------------------------------

bool Port_BottomSnapshot(void)
{
    const struct PortGameStatus* s = Port_ExtrasStatus();
    static int sKnownArea = -2;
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
    v->dark = !s->title && s->area < 0 && !s->playing && !s->paused;
    if (v->title && v->page == PAGE_MAP)
        v->page = PAGE_SAMUS;
    if (v->title != sWasTitle && !v->dark) {
        sWasTitle = v->title;
        v->page = v->title ? PAGE_SAMUS : PAGE_MAP;
        v->menu = MENU_ROOT;
        v->objective = false;
        v->armMissiles = v->armBombs = false;
    }
    if (v->title || v->dark) {
        // The game's clock and Samus' numbers are of no use there.
        memset(&v->s, 0, sizeof(v->s));
        v->s.area = -1;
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
    }
    if (!v->title && !v->dark && v->page == PAGE_MAP) {
        UpdateCamera(v);
        v->icon = (int)(Port_FrameCount() / 16 % 64);
    } else if (v->title && v->page == PAGE_SAMUS) {
        // Only the picture's own steps: a new one every 4 frames, for as long
        // as all of its cycles take (256 lines, 48 of the light's strength).
        v->icon = (int)(Port_FrameCount() / 4 * 4 % (256 * 3));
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

    if (!sFirst && memcmp(&sNow, &sShown, sizeof(sNow)) == 0)
        return false;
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

int Port_BottomPausedText(uint32_t* pixels, int pitch)
{
    const char* s = "PAUSADO";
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
        if ((v->s.items & PORT_ITEM_MISSILES) && In(x, y, 4, 32, 58, 40))
            return HIT_MISSILES;
        if ((v->s.items & PORT_ITEM_POWER_BOMBS) && In(x, y, 4, 72, 58, 42))
            return HIT_POWER_BOMBS;
        if (In(x, y, 8, 168, 96, 40))
            return HIT_OBJECTIVE;
        return HIT_MAP;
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
}

static void ChangeSetting(int row, int step)
{
    Row rows[MAX_ROWS];

    if (row >= MenuRows(sNow.menu, &gPortBottomSettings, rows) || !rows[row].setting)
        return;
    *rows[row].setting = (*rows[row].setting + step + rows[row].count) % rows[row].count;
    sSettingsChanged = true;
}

static void Tap(int hit, int x, int y)
{
    View* v = &sNow;

    if (hit >= HIT_TAB && hit < HIT_TAB + 3) {
        SetPage(hit - HIT_TAB);
    } else if (hit >= HIT_ROW) {
        const int row = hit - HIT_ROW;
        if (v->menu == MENU_ROOT) {
            if (MenuReady(row))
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
