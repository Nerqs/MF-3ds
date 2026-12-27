/* SPDX-License-Identifier: GPL-3.0-or-later
 * Metroid Fusion 3DS — what the native 320x240 bottom screen reads from the
 * game: the pause screen's graphics, its texts and the maps of the areas.
 * No libc or game headers here: both sides include it. */
#ifndef PORT_BOTTOM_ART_H
#define PORT_BOTTOM_ART_H

/* The pause screen's pieces, in the player's ROM. "LZ" ones are compressed. */
struct PortBottomArt {
    const void* gfxLz;             /* 32 KB, 4bpp tiles of both layers below */
    const void* frameLz;           /* 32x32 map: the metal frame */
    const void* statusLz;          /* 32x32 map: header, Samus, equipment */
    const unsigned char* basePal;  /* 3 rows of 16 colors, BGR555 */
    const unsigned char* statusPal; /* 13 more rows */
    const void* objGfxLz;          /* 32 KB, sprites, 32 tiles per row */
    const unsigned char* objPal;   /* 16 rows */
    const unsigned char* mapTiles; /* 4bpp */
    const unsigned char* font;     /* sCharactersGfx */
    const unsigned char* fontWidths;
    unsigned int fontWidthCount;
};
void Port_BottomArt(struct PortBottomArt* art);

/* Samus in her ship (the intro's scene), for the title. */
#define PORT_SHIP_GFX_PARTS 5
struct PortShipArt {
    const void* gfxLz[PORT_SHIP_GFX_PARTS]; /* 4 KB each, 4bpp tiles */
    const void* mapLz;                      /* 32x32 map */
    const unsigned char* pal;               /* 8 rows */
};
void Port_ShipArt(struct PortShipArt* art);

/* One sprite of the pause screen: count, then {attr0, attr1, attr2} each. */
const unsigned short* Port_PauseSprite(int id, int frame);
/* The sprite id of security level 1-4's line, locked or open. */
int Port_SecuritySprite(int level, int open);

/* The current mission (as on the pause screen), or NULL. Ends with 0xFF00. */
const unsigned short* Port_ObjectiveText(void);

/* The 32x32 map of any area 0-6: what the player knows of it, and all of it.
 * Only during play, from the game's thread. */
void Port_AreaMap(int area, unsigned short* known, unsigned short* all);

#endif /* PORT_BOTTOM_ART_H */
