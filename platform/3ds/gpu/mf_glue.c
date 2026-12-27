// SPDX-License-Identifier: GPL-3.0-or-later
// What the Zero Mission GPU renderer asks the rest of that port for: wide
// view, generated scene pictures, layer corrections, stereo overrides. This
// port has none of them (yet), so everything but the wide view answers "no".
#include "port_cutscene_depth.h"
#include "port_gba_bezel.h"
#include "port_haze.h"
#include "port_layer_fixes.h"
#include "port_scene_pictures.h"
#include "port_scene_sprites.h"
#include "port_sprite_depth_oam.h"
#include "port_wide_view.h"
#include "platform_gpu_3ds.h"

#include <3ds.h>
#include <citro3d.h>

uint8_t gMzmNoMemory[4] __attribute__((aligned(4)));
uint8_t gSamusOnTopOfBackgrounds;
signed char gCurrentCutscene;
uint8_t gCurrentPowerBomb[16];
uint8_t gCurrentRoomEntry[8];
struct { uint16_t* pTilemap; } gTilemapAndClipPointers;
struct {
    struct { uint16_t* pDecomp; uint16_t width; uint16_t height; } backgrounds[3];
    uint16_t* pClipDecomp;
    uint16_t clipdataWidth;
    uint16_t clipdataHeight;
} gBgPointersAndDimensions;
uint16_t gBg0XPosition, gBg0YPosition, gBg1XPosition, gBg1YPosition, gBg2XPosition, gBg2YPosition;

// ---- room information (port_ppu_mzm.c there) -----------------------------------

int PortPpuMzm_CloseUpRoomTilesSaved(void) { return 0; }
int PortPpuMzm_CutsceneStage(void) { return 0; }
int PortPpuMzm_DoorDepthCount(void) { return 0; }
bool PortPpuMzm_DoorDepthInView(int bx0, int by0, int bx1, int by1) { return false; }
void PortPpuMzm_DoorDepthSpan(int i, int* y, int* x0, int* x1) { *y = *x0 = *x1 = 0; }
int PortPpuMzm_DoorTunnel(int* x, int* y, int* tx, int* ty, int* pause)
{
    // Asked with NULLs where only the answer matters.
    int* const out[] = { x, y, tx, ty, pause };
    for (int i = 0; i < 5; i++) {
        if (out[i])
            *out[i] = 0;
    }
    return PORT_DOOR_TUNNEL_NONE;
}
bool PortPpuMzm_IsDoorDepthBlock(int blockX, int blockY) { return false; }
bool PortPpuMzm_IsVisibleTankBlock(int blockX, int blockY) { return false; }
void PortPpuMzm_RoomTankBlock(int i, int* blockX, int* blockY) { *blockX = *blockY = 0; }
int PortPpuMzm_RoomTankCount(void) { return 0; }
void PortPpuMzm_ScanRoomTanks(void) {}
void PortPpuMzm_ScreenOrigin(int* outX, int* outY) { *outX = *outY = 0; }
void PortPpuMzm_SetDoorDepthRoom(int area, int room) {}
int PortPpuMzm_WideCloseUpActive(void) { return 0; }
int PortPpuMzm_WideLayerDivisor(int bg, int vertical) { return 1; }

// ---- wide view -------------------------------------------------------------------

// The game keeps its 240 columns; port/src/widescreen.c says where they go in
// the wide frame (MfWide, asked by port_gpu_collect.c once per picture).
extern bool Port_WidePlacement(int* origin, int* left, int* right);
extern int Port_WideExtra(void);

bool PortWide_Selected(void) { return Port_WideExtra() > 0; }
bool PortWide_GameActive(void)
{
    int origin, left, right;
    return Port_WidePlacement(&origin, &left, &right);
}
bool PortWide_SceneActive(void) { return false; }
int PortWide_MarginX(void) { return Port_WideExtra(); }
int PortWide_MarginY(void) { return 0; }
void PortWide_SetFrameDrawn(bool drawn) {}
bool PortWide_SlotOrigin(int oamIndex, int* outY, int* outX) { return false; }

// ---- scene pictures and sprites ----------------------------------------------------

const PortScenePictureDef* PortScenePic_Find(int gameMode, int bg) { return NULL; }
const PortScenePictureDef* PortScenePic_FindFuzz(int gameMode) { return NULL; }
int PortScenePic_FindAll(int gameMode, const PortScenePictureDef** out, int max) { return 0; }
bool PortScenePic_StageHasPictures(int gameMode) { return false; }
int PortScenePic_BgMask(const PortScenePictureDef* def) { return 0; }
int PortScenePic_RepeatBgs(int gameMode) { return 0; }
bool PortScenePic_UsesObjPalette(const PortScenePictureDef* def) { return false; }
const PortGpuTex* PortScenePic_Texture(const PortScenePictureDef* def, const uint16_t* bgPalette) { return NULL; }
void PortScenePic_ReleaseUnused(void) {}
bool PortScenePic_HasGameArt(const PortScenePictureDef* def) { return false; }
bool PortScenePic_HasGameArtSource(const PortScenePictureDef* def) { return false; }
const PortSceneSpriteDef* PortSceneSprite_Find(int gameMode) { return NULL; }
bool PortSceneSprite_Match(const PortSceneSpriteDef* def, const uint16_t* oam, bool hide[128], int* frame, int* x,
                           int* y, int* slot)
{
    return false;
}
const PortGpuTex* PortSceneSprite_Texture(const PortSceneSpriteDef* def, int frame, const uint16_t* objPalette, bool obj1D)
{
    return NULL;
}
void PortSceneSprite_Release(void) {}

// ---- layer corrections, haze, sprite tags -------------------------------------------

bool PortLayerFix_Present(void) { return false; }
int PortLayerFix_SetRoom(int area, int room, const uint16_t* const* bgData, const uint16_t* bgW, const uint16_t* bgH)
{
    return 0;
}
int PortLayerFix_ActiveCount(void) { return 0; }
int PortLayerFix_DestFor(int bg, int colBlock, int rowBlock) { return -1; }
bool PortHaze_Bg3RowScroll(int16_t rowDelta[160], int16_t* bakeHofs) { return false; }
bool PortHaze_Bg3WaveRows(int16_t* rowDelta, int rows, int firstLayerLine, int cameraOffset, int16_t* bakeHofs)
{
    return false;
}
int Port_SpriteDepth_SlotCode(int oamIndex) { return PORT_SPRITE_DEPTH_NONE; }
int Port_Hud_GetOamCount(void) { return 0; }
int Port_OverlayText_IsSlot(int oamIndex) { return 0; }
int Port_OverlayText_IsEscapeSlot(int oamIndex) { return 0; }

// ---- stereo overrides ------------------------------------------------------------------

uint16_t PortCutsceneDepth_LayerSignature(unsigned dispcnt, const uint8_t priority[4]) { return 0; }
int PortCutsceneDepth_SceneFromGame(int gameMode, int cutsceneId) { return 0; }
int PortCutsceneDepth_BgTier(int scene, uint16_t layout, int stage, int bg, int priority, int defaultTier)
{
    return defaultTier;
}
int PortCutsceneDepth_TierForPriority(int scene, uint16_t layout, int stage, int priority, int defaultTier)
{
    return defaultTier;
}
int PortCutsceneDepth_ObjTier(int scene, uint16_t layout, int stage, int priority, int defaultTier)
{
    return defaultTier;
}

// ---- screens and settings (main_3ds.c has the targets) ----------------------------------

extern C3D_RenderTarget* Platform3DS_TopTarget(void);
extern bool Platform3DS_Scaled(void);
extern void Port_Log(const char* fmt, ...);

C3D_RenderTarget* PlatformGpu3DS_GetTopLeftTarget(void) { return Platform3DS_TopTarget(); }
C3D_RenderTarget* PlatformGpu3DS_GetTopRightTarget(void) { return NULL; }
float PlatformGpu3DS_Get3DSlider(void) { return 0.0f; }
// Of the frame being made; main_3ds.c logs the slowest ones.
u64 gMfPhaseTicks[PERF_PHASE_COUNT];
unsigned gMfPhaseCount[PERF_COUNT_COUNT];
void PlatformGpu3DS_PerfPhaseAdd(PerfPhase phase, unsigned long long ticks) { gMfPhaseTicks[phase] += ticks; }
void PlatformGpu3DS_PerfCountAdd(PerfCounter counter, unsigned count) { gMfPhaseCount[counter] += count; }
void PlatformGpu3DS_ResetSolidTexEnv(void)
{
    C3D_TexEnv* env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_Both, GPU_PRIMARY_COLOR, 0, 0);
    C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
    for (int i = 1; i < 6; i++)
        C3D_TexEnvInit(C3D_GetTexEnv(i));
}

int Port_Config_Get3DSDisplayStyle(void) { return Platform3DS_Scaled() ? 1 : 0; } // 0: 1:1, 1: 360x240
int Port_Config_Get3DSAspectRatio(void) { return 0; }
bool Port_Config_GetShowFps(void) { return false; }
bool Port_Config_GetHudOutside(void) { return false; }
bool Port_Config_GetGbaBezel(void) { return false; }
int Port_Config_GetWideAi(void) { return 0; }
double Port_PPU_3DS_CurrentFps(void) { return 0.0; }
bool PortGbaBezel_Ready(void) { return false; }
bool PortGbaBezel_Active(void) { return false; }
void PortGbaBezel_Draw(C3D_RenderTarget* target) {}
void Port_RA_RenderToastOverlayTop(float eyeXOffset) {}
void Port_DebugLog(const char* text) { Port_Log("%s", text); }
void Port_DebugLog_Note(const char* text) { Port_Log("%s", text); }
