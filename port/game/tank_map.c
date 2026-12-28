// SPDX-License-Identifier: GPL-3.0-or-later
// Metroid Fusion 3DS — where the tanks of each area are. The game has no such
// list: a tank is a block of its room, so the rooms' clipdata is read from the
// player's ROM, as RoomLoadBackgrounds does. Only reads the game's globals.
#include "types.h"
#include "globals.h"
#include "macros.h"

#include "data/clipdata_types_tilemap.h"

#include "constants/block.h"
#include "constants/clipdata.h"
#include "constants/connection.h"

#include "structs/bg_clip.h"
#include "structs/connection.h"
#include "structs/room.h"

#include "port/platform.h"
#include "../include/tank_map.h"

extern const struct Door* sAreaDoorPointers[AREA_END];

#define MAX_ROOM_BLOCKS 0x3000

struct Tank {
    u8 room, x, y, type;
};

static struct Tank sTanks[PORT_TANK_AREAS][PORT_TANK_MAP_MAX];
static u8 sCount[PORT_TANK_AREAS];
static s32 sFound;

// One plane of RoomRleDecompress: the low bytes of the blocks, or the high ones.
static const u8* ReadPlane(const u8* src, u16* dst, s32 count, s32 shift)
{
    s32 wide = *src++ != 1;
    s32 flag = wide ? 0x8000 : 0x80;
    s32 i = 0;

    while (TRUE)
    {
        s32 length = *src++;
        s32 run;

        if (wide)
            length = length << 8 | *src++;
        if (length == 0)
            return src;
        run = length & flag;
        for (length &= flag - 1; length > 0; length--, i++)
        {
            if (i < count)
                dst[i] |= *src << shift;
            if (!run)
                src++;
        }
        if (run)
            src++;
    }
}

static s32 TankKind(u16 block)
{
    if (block & CLIPDATA_TILEMAP_FLAG)
    {
        switch (block & CLIPDATA_TILEMAP_MASK)
        {
            case CLIPDATA_TILEMAP_ENERGY_TANK: return PORT_TANK_ENERGY;
            case CLIPDATA_TILEMAP_MISSILE_TANK: return PORT_TANK_MISSILE;
            case CLIPDATA_TILEMAP_POWER_BOMB_TANK: return PORT_TANK_POWER_BOMB;
        }
        return -1;
    }
    if (block >= CLIPDATA_COUNT)
        return -1;
    switch (sClipdataBehaviorTypes[block])
    {
        case CLIP_BEHAVIOR_ENERGY_TANK:
        case CLIP_BEHAVIOR_HIDDEN_ENERGY_TANK:
        case CLIP_BEHAVIOR_UNDERWATER_ENERGY_TANK:
            return PORT_TANK_ENERGY;
        case CLIP_BEHAVIOR_MISSILE_TANK:
        case CLIP_BEHAVIOR_HIDDEN_MISSILE_TANK:
        case CLIP_BEHAVIOR_UNDERWATER_MISSILE_TANK:
            return PORT_TANK_MISSILE;
        case CLIP_BEHAVIOR_POWER_BOMB_TANK:
        case CLIP_BEHAVIOR_HIDDEN_POWER_BOMB_TANK:
        case CLIP_BEHAVIOR_UNDERWATER_POWER_BOMB_TANK:
            return PORT_TANK_POWER_BOMB;
    }
    return -1;
}

static s32 RoomCount(s32 area)
{
    const struct Door* pDoor = sAreaDoorPointers[area];
    s32 count = 0;

    for (; pDoor->type != DOOR_TYPE_NONE; pDoor++)
    {
        if (pDoor->srcRoom + 1 > count)
            count = pDoor->srcRoom + 1;
    }
    return count;
}

void Port_FindTanks(void)
{
    static u16 sBlocks[MAX_ROOM_BLOCKS];
    s32 area, room, rooms, i;

    if (__atomic_load_n(&sFound, __ATOMIC_ACQUIRE))
        return;
    for (area = 0; area < PORT_TANK_AREAS; area++)
    {
        s32 n = 0;

        rooms = RoomCount(area);
        for (room = 0; room < rooms; room++)
        {
            const u8* src = sAreaRoomEntryPointers[area][room].pClipData;
            s32 width = src[0];
            s32 count = width * src[1];

            if (count > MAX_ROOM_BLOCKS)
                continue;
            for (i = 0; i < count; i++)
                sBlocks[i] = 0;
            ReadPlane(ReadPlane(src + 2, sBlocks, count, 0), sBlocks, count, 8);
            for (i = 0; i < count; i++)
            {
                s32 type = sBlocks[i] == CLIPDATA_AIR ? -1 : TankKind(sBlocks[i]);
                if (type >= 0 && n < PORT_TANK_MAP_MAX)
                {
                    struct Tank tank = { room, i % width, i / width, type };
                    sTanks[area][n++] = tank;
                }
            }
        }
        sCount[area] = n;
    }
    __atomic_store_n(&sFound, 1, __ATOMIC_RELEASE);
}

static s32 IsTaken(s32 area, const struct Tank* pTank)
{
    // The Main Deck has two slots, as in CountTanks.
    s32 count = MAX_AMOUNT_OF_COLLECTED_TANKS_PER_AREA * (area == AREA_MAIN_DECK ? 2 : 1);
    const u8* p = gCollectedTanks[0] + (area == AREA_MAIN_DECK ? 0 : area + 1) * COLLECTED_TANKS_SIZE;

    for (; count > 0 && p[0] != UCHAR_MAX; count--, p += COLLECTED_TANKS_INFO_SIZE)
    {
        if (p[0] == pTank->room && p[2] == pTank->x && p[3] == pTank->y)
            return TRUE;
    }
    return FALSE;
}

int Port_AreaTanks(int area, struct PortTankSpot spots[PORT_TANK_MAP_MAX])
{
    s32 i;

    if (area < 0 || area >= PORT_TANK_AREAS || !__atomic_load_n(&sFound, __ATOMIC_ACQUIRE))
        return 0;
    for (i = 0; i < sCount[area]; i++)
    {
        const struct Tank* pTank = &sTanks[area][i];
        const struct RoomEntryRom* pRoom = &sAreaRoomEntryPointers[area][pTank->room];

        spots[i].cellX = pRoom->mapX + (pTank->x - SCREEN_X_PADDING) / SCREEN_SIZE_X_BLOCKS;
        spots[i].cellY = pRoom->mapY + (pTank->y - SCREEN_Y_PADDING) / SCREEN_SIZE_Y_BLOCKS;
        spots[i].type = pTank->type;
        spots[i].taken = IsTaken(area, pTank);
    }
    return sCount[area];
}
