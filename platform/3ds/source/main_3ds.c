// SPDX-License-Identifier: GPL-3.0-or-later
// Metroid Fusion 3DS — frontend: ROM and save files, buttons, frame pacing,
// sound output and presentation of both screens.
//
// The game's port layer (port/) calls the Port_Host* functions below, as it
// does with the SDL and headless frontends. The GBA picture is drawn by the
// software PPU in platform/3ds/ppu (from the Zero Mission 3DS port) and shown
// by the GPU.
#include <3ds.h>
#include <citro2d.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>

#include "bottom_screen.h"
#include "states.h"
#include "port.h"
#include "port_intro.h"
#include "port_language.h"
#include "../gpu/port_gpu_platform.h"
#include "../../../port/ppu/include/cpu/mode1.h"
#include "../gpu/port_gpu_renderer.h"

// The game's main loop runs on the main thread.
u32 __stacksize__ = 256 * 1024;

#define DATA_DIR "sdmc:/3ds/MetroidFusion3DS"
#define SAVE_PATH DATA_DIR "/mf.sav"
#define LOG_PATH DATA_DIR "/log.txt"
#define SETTINGS_PATH DATA_DIR "/mf3ds.ini"

// platform/3ds/ppu
void virtuappu_mode1_set_output_buffer(uint32_t* pixels, int pitch);
void virtuappu_mode1_set_old3ds_profile(bool enabled);
void virtuappu_mode1_shutdown_workers(void);

// The 3DS PPU has no widescreen: port/src/widescreen.c only sets these when
// the width isn't 240, which this frontend never asks for yet.
int virtuappu_mode1_ws_active;
int virtuappu_mode1_ws_origin;
VirtuaPPUMode1WsObj virtuappu_mode1_ws_obj[128];

// ---- console model -----------------------------------------------------------

static bool sNew3DS;
static bool sCore1;

bool Platform3DS_IsNew3DS(void)
{
    return sNew3DS;
}

bool Platform3DS_CanUseCore1(void)
{
    return sCore1;
}

// ---- log ---------------------------------------------------------------------

static FILE* sLog;

void Port_Log(const char* fmt, ...)
{
    va_list ap;

    if (!sLog)
        return;
    va_start(ap, fmt);
    vfprintf(sLog, fmt, ap);
    va_end(ap);
    fputc('\n', sLog);
    fflush(sLog);
}

// Lines the bottom screen's thread writes: the SD card takes longer than a frame.
static char sLater[4096];
static size_t sLaterLen;
static volatile bool sLaterReady; // the thread's until it clears it

static void LogLater(const char* fmt, ...)
{
    va_list ap;

    if (sLaterReady || sLaterLen + 2 >= sizeof(sLater))
        return;
    va_start(ap, fmt);
    const int n = vsnprintf(sLater + sLaterLen, sizeof(sLater) - sLaterLen - 1, fmt, ap);
    va_end(ap);
    if (n < 0 || sLaterLen + (size_t)n + 2 >= sizeof(sLater))
        return;
    sLaterLen += (size_t)n;
    sLater[sLaterLen++] = '\n';
}

static void WriteLater(void)
{
    if (!sLaterReady)
        return;
    __dmb();
    if (sLog) {
        fwrite(sLater, 1, sLaterLen, sLog);
        fflush(sLog);
    }
    sLaterLen = 0;
    __dmb();
    sLaterReady = false;
}

// Text on the bottom screen until START (the GPU must not be in use).
static void ShowMessage(const char* text)
{
    consoleInit(GFX_BOTTOM, NULL);
    printf("\n Metroid Fusion 3DS\n\n%s\n\n START: sair / exit\n", text);
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START)
            break;
        gfxFlushBuffers();
        gfxSwapBuffers();
        gspWaitForVBlank();
    }
}

static void VideoExit(void);
static void BottomExit(void);
static void AudioExit(void);

_Noreturn void Port_Fatal(const char* fmt, ...)
{
    char text[512];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    Port_Log("FATAL: %s", text);
    AudioExit();
    VideoExit();
    ShowMessage(text);
    gfxExit();
    exit(1);
}

// ---- video -------------------------------------------------------------------

#define TEX_W 256
#define TEX_H 256
#define BOTTOM_TEX_W 512 // the bottom screen's own 320 pixels

static bool sVideo;
static C3D_RenderTarget* sTop;
static C3D_RenderTarget* sBottom;
static C3D_Tex sTopTex, sBottomTex;
static u32* sTopPixels[2]; // one is drawn into while the GPU may read the other
static int sTopIndex;
static u32* sBottomPixels[2]; // one on the screen, one being drawn
// What is said on the top screen while the game is stopped.
typedef struct Sign {
    int height;
    int (*draw)(uint32_t* pixels, int pitch); // returns the width
    C3D_Tex tex;
    u32* pixels;
    int width;
} Sign;
static Sign sPausedSign = { .height = PORT_BOTTOM_PAUSED_H, .draw = Port_BottomPausedText };
static Sign sSkipSign = { .height = PORT_BOTTOM_SKIP_H, .draw = Port_BottomSkipText };
static int sBottomIndex;
static bool sHaveTop;
static bool sBottomDirty;
static bool sGpuReady;
static bool sGpuPicture; // this frame's picture: drawn by the GPU, not the PPU
static bool sFrameBegun;

C3D_RenderTarget* Platform3DS_TopTarget(void)
{
    return sTop;
}

bool Platform3DS_Scaled(void)
{
    return gPortBottomSettings.picture != PORT_PICTURE_PIXELS;
}

static bool VideoInit(void)
{
    const size_t bytes = TEX_W * TEX_H * sizeof(u32);

    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 4) || !C2D_Init(4096))
        return false;
    C2D_Prepare();
    // As C2D_CreateScreenTarget, plus the stencil the GPU renderer uses.
    sTop = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    if (sTop)
        C3D_RenderTargetSetOutput(sTop, GFX_TOP, GFX_LEFT,
                                  GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) |
                                      GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) |
                                      GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) |
                                      GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
    sBottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    if (!sTop || !sBottom || !C3D_TexInit(&sTopTex, TEX_W, TEX_H, GPU_RGBA8) ||
        !C3D_TexInit(&sBottomTex, BOTTOM_TEX_W, TEX_H, GPU_RGBA8))
        return false;
    C3D_TexSetWrap(&sTopTex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    C3D_TexSetWrap(&sBottomTex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    C3D_TexSetFilter(&sBottomTex, GPU_NEAREST, GPU_NEAREST);
    sTopPixels[0] = linearMemAlign(bytes, 0x80);
    sTopPixels[1] = linearMemAlign(bytes, 0x80);
    sBottomPixels[0] = linearMemAlign(bytes * 2, 0x80);
    sBottomPixels[1] = linearMemAlign(bytes * 2, 0x80);
    if (!sTopPixels[0] || !sTopPixels[1] || !sBottomPixels[0] || !sBottomPixels[1])
        return false;
    memset(sTopPixels[0], 0, bytes);
    memset(sTopPixels[1], 0, bytes);
    memset(sBottomPixels[0], 0, bytes * 2);
    memset(sBottomPixels[1], 0, bytes * 2);
    sVideo = true;
#ifndef PORT_NO_GPU_RENDERER
    sGpuReady = Port_GpuRenderer_Init();
#endif
    if (!sGpuReady)
        Port_Log("the CPU draws every picture");
    return true;
}

static void VideoExit(void)
{
    if (!sVideo)
        return;
    sVideo = false;
    BottomExit();
    virtuappu_mode1_shutdown_workers();
    if (sFrameBegun)
        C3D_FrameEnd(0);
    Port_GpuRenderer_Shutdown();
    C2D_Fini();
    C3D_Fini();
}

// The PPU's pixels are R,G,B,A in memory and the GPU's RGBA8 is A,B,G,R: put
// the channels in place with three texture stages (as the Zero Mission port).
static void SwizzleEnv(void)
{
    static const u32 mask[3] = { 0xFF0000FF, 0xFF00FF00, 0xFFFF0000 };
    static const GPU_TEVOP_RGB from[3] = { GPU_TEVOP_RGB_SRC_ALPHA, GPU_TEVOP_RGB_SRC_B, GPU_TEVOP_RGB_SRC_G };

    for (int i = 0; i < 3; i++) {
        C3D_TexEnv* env = C3D_GetTexEnv(i);
        C3D_TexEnvInit(env);
        C3D_TexEnvSrc(env, C3D_RGB, GPU_TEXTURE0, GPU_CONSTANT, GPU_PREVIOUS);
        C3D_TexEnvOpRgb(env, from[i], GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR);
        C3D_TexEnvFunc(env, C3D_RGB, i == 0 ? GPU_MODULATE : GPU_MULTIPLY_ADD);
        C3D_TexEnvSrc(env, C3D_Alpha, GPU_CONSTANT, GPU_CONSTANT, GPU_CONSTANT);
        C3D_TexEnvFunc(env, C3D_Alpha, GPU_REPLACE);
        C3D_TexEnvColor(env, mask[i]);
    }
}

static void Upload(C3D_Tex* tex, u32* pixels, int height)
{
    const int width = tex->width;

    GSPGPU_FlushDataCache(pixels, (u32)(width * height * 4));
    C3D_SyncDisplayTransfer(pixels, GX_BUFFER_DIM(width, height), (u32*)tex->data, GX_BUFFER_DIM(width, TEX_H),
                            GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(1) | GX_TRANSFER_RAW_COPY(0) |
                                GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) |
                                GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGBA8) |
                                GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
}

static void DrawImage(C3D_Tex* tex, int w, int h, float x, float y, float dw, float dh)
{
    // An eighth of a texel off the texel edges, so scaled columns are even.
    const float shift = 0.125f;
    const float tw = tex->width, th = tex->height;
    const Tex3DS_SubTexture sub = {
        (u16)w, (u16)h, shift / tw, 1.0f - shift / th, (w + shift) / tw, 1.0f - (h + shift) / th,
    };
    const C2D_Image image = { tex, &sub };

    C2D_DrawImageAt(image, x, y, 0.5f, NULL, dw / w, dh / h);
    // citro2d batches the quad and sets its own texture stages when it emits
    // it: C2D_Prepare's state is replaced just before flushing.
    SwizzleEnv();
    C2D_Flush();
}

static void BeginScreen(C3D_RenderTarget* target)
{
    C2D_TargetClear(target, C2D_Color32(0, 0, 0, 255));
    C2D_SceneBegin(target);
}

// ---- sound -------------------------------------------------------------------

// The game runs on the 3DS's refresh (59.83 Hz) instead of the GBA's 59.73:
// the sound is played faster by the same 0.17%, plus a small correction that
// keeps the queue near its target length.
#define AUDIO_BUFFERS 8
#define AUDIO_TARGET 3
#define AUDIO_MAX_FRAMES 1024
#define SYNCED_RATE ((float)PORT_AUDIO_RATE * 59.8261f / 59.7275f)

static bool sAudio;
static ndspWaveBuf sWave[AUDIO_BUFFERS];
static s16* sAudioData;
static int sAudioNext;
static u32 sUnderruns, sDropped;

static void SetVolume(void)
{
    // Steps that sound even, not twice as loud from 1 to 2 and nothing from 9 to 10.
    const float level = (float)gPortBottomSettings.volume / 10.0f;
    float mix[12] = { level * level, level * level };

    if (sAudio)
        ndspChnSetMix(0, mix);
}

static void AudioInit(void)
{
    const Result rc = ndspInit();

    if (R_FAILED(rc)) {
        Port_Log("sound off: ndspInit %08lx (is sdmc:/3ds/dspfirm.cdc there?)", (unsigned long)rc);
        return;
    }
    sAudioData = linearAlloc(AUDIO_BUFFERS * AUDIO_MAX_FRAMES * 4);
    if (!sAudioData) {
        ndspExit();
        return;
    }
    memset(sAudioData, 0, AUDIO_BUFFERS * AUDIO_MAX_FRAMES * 4);
    memset(sWave, 0, sizeof(sWave));
    for (int i = 0; i < AUDIO_BUFFERS; i++) {
        sWave[i].data_vaddr = sAudioData + i * AUDIO_MAX_FRAMES * 2;
        sWave[i].status = NDSP_WBUF_DONE;
    }
    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    ndspChnReset(0);
    ndspChnSetInterp(0, NDSP_INTERP_LINEAR);
    ndspChnSetRate(0, SYNCED_RATE);
    ndspChnSetFormat(0, NDSP_FORMAT_STEREO_PCM16);
    sAudio = true;
    SetVolume();
}

static void AudioExit(void)
{
    if (!sAudio)
        return;
    sAudio = false;
    ndspChnWaveBufClear(0);
    ndspExit();
    linearFree(sAudioData);
}

static int AudioQueued(void)
{
    int n = 0;
    for (int i = 0; i < AUDIO_BUFFERS; i++)
        n += sWave[i].status == NDSP_WBUF_QUEUED || sWave[i].status == NDSP_WBUF_PLAYING;
    return n;
}

void Port_HostQueueAudio(const int16_t* samples, int frames)
{
    ndspWaveBuf* w = &sWave[sAudioNext];
    int queued;

    if (!sAudio || frames <= 0)
        return;
    if (w->status != NDSP_WBUF_DONE && w->status != NDSP_WBUF_FREE) {
        sDropped++;
        return;
    }
    queued = AudioQueued();
    if (queued == 0) {
        // Ran dry (or just started): begin with some silence as a cushion.
        sUnderruns++;
        for (int i = 0; i < AUDIO_TARGET - 1; i++) {
            ndspWaveBuf* s = &sWave[sAudioNext];
            memset((void*)s->data_vaddr, 0, (size_t)frames * 4);
            DSP_FlushDataCache(s->data_vaddr, (u32)frames * 4);
            s->nsamples = (u32)frames;
            ndspChnWaveBufAdd(0, s);
            sAudioNext = (sAudioNext + 1) % AUDIO_BUFFERS;
        }
        w = &sWave[sAudioNext];
    }
    ndspChnSetRate(0, SYNCED_RATE * (queued > AUDIO_TARGET + 1 ? 1.005f : queued < AUDIO_TARGET - 1 ? 0.995f : 1.0f));
    memcpy((void*)w->data_vaddr, samples, (size_t)frames * 4);
    DSP_FlushDataCache(w->data_vaddr, (u32)frames * 4);
    w->nsamples = (u32)frames;
    ndspChnWaveBufAdd(0, w);
    sAudioNext = (sAudioNext + 1) % AUDIO_BUFFERS;
}

// ---- frame -------------------------------------------------------------------

#define REFRESH_TICKS (SYSCLOCK_ARM11 / 59.8261)
#define MAX_SKIPPED 2 // never fewer than 20 pictures per second

static u64 sFrameStart;   // when this frame's work began
static double sDueTick;   // when it should be on screen
static int sSkipped;
static bool sSkipNext;
// Old 3DS: a finished picture waits for the next refresh before the GPU draws it,
// and is on the screen the refresh after. A picture that takes the CPU a little
// longer than a frame still gets there on time; drawn at once, a heavy one missed
// the refresh and the scrolling stuttered. It costs one frame of delay.
static bool sHold;
#define HOLD_SLACK (REFRESH_TICKS * 0.6) // the rest is for the GPU

static Thread sBottomThread;

static struct {
    u32 frames, pictures;
    u64 work, workMax, since;
    u64 gpuWait, submit, late; // GPU still busy, uploads + draw, pictures given up
    u64 slack; // frames that ended late without being seen (sHold)
    u64 part[PORT_PERF_COUNT];
    float gpuDraw; // ms
} sPerf;
static u64 sPartStart;

// The slowest frames since the last log lines, to tell what made them slow.
extern u64 gMfPhaseTicks[PERF_PHASE_COUNT];
extern unsigned gMfPhaseCount[PERF_COUNT_COUNT];
enum { SLOW_FRAMES = 4 };
static struct {
    u64 work, part[PORT_PERF_COUNT];
    unsigned long long frame;
    u8 area, room;
    char picture; // G GPU, C CPU, - none
    u64 submit, phase[PERF_PHASE_COUNT];
    unsigned count[PERF_COUNT_COUNT];
} sSlow[SLOW_FRAMES];
static u64 sFramePart[PORT_PERF_COUNT];

void Port_HostPerfMark(int part)
{
    const u64 now = svcGetSystemTick();
    sPerf.part[part] += now - sPartStart;
    sFramePart[part] += now - sPartStart;
    sPartStart = now;
}

bool Port_HostSkipPicture(void)
{
#ifdef PORT_DEV_COMPARE
    return false;
#endif
    return sSkipNext;
}

extern u8 gCurrentArea, gCurrentRoom; // the game's (development log)

// ---- picture on the GPU --------------------------------------------------------

const int16_t* gMfLineH[4];
const int16_t* gMfLineV[4];
const uint16_t* gMfLineBackdrop;
const uint16_t* gMfLineWin1;
int gMfLineWinIn;
bool gMfObjWindow;
bool gMfInPlay;
extern s16 gMainGameMode; // the game's

static u32 sGpuPictures, sCpuPictures;
static u64 sGpuCollect; // CPU time preparing the GPU's pictures

static void BeginFrame(void)
{
    const u64 t0 = svcGetSystemTick();

    if (sFrameBegun)
        return;
    C3D_FrameBegin(0);
    sFrameBegun = true;
    sPerf.gpuWait += svcGetSystemTick() - t0;
}

// Hands the picture to the GPU.
static void EndFrame(void)
{
    if (!sFrameBegun)
        return;
    sFrameBegun = false;
    C3D_FrameEnd(0);
}

// The scroll register at `offset` on every line, or NULL if it never changes.
// *ok is cleared when the lines are too far apart for the layer's cached map.
static const int16_t* LineScroll(const PortFrameLines* lines, int offset, int reach, int16_t* out, bool* ok)
{
    bool changes = false;

    for (int y = 0; y < GBA_SCREEN_HEIGHT; y++) {
        memcpy(&out[y], &lines->io[y][offset], sizeof(out[y]));
        out[y] &= 0x1FF;
        const int d = ((out[y] - out[0] + 256) & 0x1FF) - 256;
        changes |= d != 0;
        if (d > reach || d < -reach)
            *ok = false;
    }
    return changes ? out : NULL;
}

// Whether a tile of BG `bg` has a transparent pixel on the screen. Only for plain
// scrolling layers of 16 colours; others count as if they had.
static bool HasHoles(const uint8_t* io, int bg)
{
    uint16_t cnt, scrollX, scrollY;
    int last = -1;

    memcpy(&cnt, io + 0x08 + bg * 2, sizeof(cnt));
    memcpy(&scrollX, io + 0x10 + bg * 4, sizeof(scrollX));
    memcpy(&scrollY, io + 0x12 + bg * 4, sizeof(scrollY));
    if ((io[0] & 7) || (cnt & 0x80) || gMfLineH[bg] || gMfLineV[bg])
        return true;
    const int columns = cnt & 0x4000 ? 64 : 32, rows = cnt & 0x8000 ? 64 : 32;
    const uint8_t* tiles = gPortVram + ((cnt >> 2) & 3) * 0x4000;
    const uint16_t* map = (const uint16_t*)(gPortVram + ((cnt >> 8) & 31) * 0x800);
    const int left = (scrollX & 0x1FF) / 8, top = (scrollY & 0x1FF) / 8;

    for (int y = top; y <= top + GBA_SCREEN_HEIGHT / 8; y++) {
        if (y == top + GBA_SCREEN_HEIGHT / 8 && !(scrollY & 7))
            break;
        for (int x = left; x <= left + GBA_SCREEN_WIDTH / 8; x++) {
            if (x == left + GBA_SCREEN_WIDTH / 8 && !(scrollX & 7))
                break;
            const int tx = x % columns, ty = y % rows;
            const uint16_t* block = map + ((ty / 32) * (columns / 32) + tx / 32) * 0x400;
            if (block + 0x400 > (const uint16_t*)(gPortVram + 0x10000))
                return true;
            const int tile = block[(ty % 32) * 32 + tx % 32] & 0x3FF;
            if (tile == last)
                continue;
            last = tile;
            const uint32_t* w = (const uint32_t*)(tiles + tile * 32);
            if ((const uint8_t*)(w + 8) > gPortVram + 0x10000)
                return true;
            for (int i = 0; i < 8; i++) {
                if (((w[i] | w[i] >> 1 | w[i] >> 2 | w[i] >> 3) & 0x11111111) != 0x11111111)
                    return true;
            }
        }
    }
    return false;
}

// Whether everything that may be behind a sprite of `priority` is a second target:
// the layers, and the backdrop unless one of them hides it.
static bool AllBehindIsTarget(const uint8_t* io, int priority)
{
    const int enabled = io[1], second = io[0x51];
    int back = -1;

    for (int bg = 0; bg < 4; bg++) {
        const int other = io[0x08 + bg * 2] & 3;
        if (!(enabled & (1 << bg)) || other < priority)
            continue;
        if (!(second & (1 << bg)))
            return false;
        if (back < 0 || other >= (io[0x08 + back * 2] & 3))
            back = bg;
    }
    return back >= 0 && !HasHoles(io, back);
}

// Whether each sprite of the OBJ window is also there as a plain sprite: inside the
// window there is then always a sprite behind the layers. No sprite may blend.
static bool ObjWindowHasSprites(void)
{
    const uint16_t* oam = (const uint16_t*)gPortOam;
    int plain = 0;

    for (int i = 0; i < 128; i++) {
        const uint16_t* a = &oam[i * 4];
        const int mode = a[0] & 0xC00;
        if ((a[0] & 0x300) == 0x200 || (a[0] & 0xFF) == 0xA0)
            continue;
        if (mode == 0x400)
            return false;
        if (mode != 0x800)
            continue;
        // The pairs come in the same order: go on from the last one found.
        int tries = 0;
        for (; tries < 128; tries++, plain = (plain + 1) & 127) {
            const uint16_t* b = &oam[plain * 4];
            if (b[0] == (a[0] & ~0xC00) && b[1] == a[1] && ((b[2] ^ a[2]) & 0x3FF) == 0)
                break;
        }
        if (tries == 128)
            return false;
    }
    return true;
}

// The GPU blends a layer with whatever is behind it. The GBA only does so where
// that is a second target of BLDCNT: false if some layer behind isn't. Sets
// gMfObjWindow where the picture needs that window.
static bool BlendingFits(const uint8_t* io)
{
    const int enabled = io[1], effect = io[0x50] >> 6;
    const int first = io[0x50] & enabled & 0x0F, second = io[0x51];
    int seen = enabled;

    // Semi-transparent sprites over a backdrop that isn't a target (story, ending).
    if ((enabled & 0x10) && !(second & 0x20) && (second & 0x1F)) {
        const uint16_t* oam = (const uint16_t*)gPortOam;
        int priority = 4;
        for (int i = 0; i < 128; i++, oam += 4) {
            if ((oam[0] & 0xC00) == 0x400 && (oam[0] & 0x300) != 0x200 && (oam[0] & 0xFF) != 0xA0 &&
                ((oam[2] >> 10) & 3) < priority)
                priority = (oam[2] >> 10) & 3;
        }
        if (priority < 4 && !AllBehindIsTarget(io, priority))
            return false;
    }
    if (effect != 1 || !first)
        return true;
    if (enabled & 0x80) {
        // The monologues: one layer blended with the sprites, only inside the window.
        const int inside = io[0x4B], outside = io[0x4A];
        if ((enabled & 0x60) || (first & (first - 1)) || (io[0x50] & 0x10) || !(second & 0x10) || !(inside & 0x20) ||
            !(inside & first) || !(inside & 0x10) || (outside & 0x20) || !ObjWindowHasSprites())
            return false;
        gMfObjWindow = true;
        seen &= inside;
    }
    for (int bg = 0; bg < 4; bg++) {
        if (!(first & (1 << bg)))
            continue;
        const int priority = io[0x08 + bg * 2] & 3;
        for (int behind = 0; behind < 4; behind++) {
            const int other = io[0x08 + behind * 2] & 3;
            if (behind != bg && (seen & (1 << behind)) && (other > priority || (other == priority && behind > bg)) &&
                !(second & (1 << behind)))
                return false;
        }
    }
    return true;
}

// WIN1H on every line, or WIN0H if that is the one that changes; NULL if it covers
// the whole screen. *ok is cleared when more
// than that window has a say in the picture, or sprites get brighter or darker
// (that is part of their tiles, the same on both sides of the window).
static const uint16_t* LineWindow(const PortFrameLines* lines, bool* ok)
{
    static uint16_t window[GBA_SCREEN_HEIGHT];
    const uint8_t* io = lines->io[0];
    bool changes = false, win0 = false;

    for (int y = 1; y < GBA_SCREEN_HEIGHT && (io[1] & 0x20); y++)
        win0 |= memcmp(&lines->io[y][0x40], &io[0x40], 2) != 0;
    if (!win0 && !(io[1] & 0x40))
        return NULL;
    const uint8_t* v = &io[win0 ? 0x44 : 0x46];
    const int top = v[1], bottom = v[0] > GBA_SCREEN_HEIGHT ? GBA_SCREEN_HEIGHT : v[0];
    gMfLineWinIn = win0 ? 0x48 : 0x49;
    for (int y = 0; y < GBA_SCREEN_HEIGHT; y++) {
        memcpy(&window[y], &lines->io[y][win0 ? 0x40 : 0x42], sizeof(window[y]));
        changes |= window[y] != window[0];
    }
    if (!changes && (window[0] == 0x00F0 && top == 0 && bottom == GBA_SCREEN_HEIGHT))
        return NULL;
    // One window that is the same all along, with WIN0 on: left as it was.
    if (!changes && (io[1] & 0x20))
        return NULL;
    for (int y = 0; y < GBA_SCREEN_HEIGHT; y++) {
        if (y < top || y >= bottom)
            window[y] = 0;
    }
    if ((io[1] & (win0 ? 0xC0 : 0xA0)) || ((io[0x50] & 0x10) && (io[0x50] & 0x80)))
        *ok = false;
    return window;
}

bool Port_HostDrawPicture(const PortFrameLines* lines)
{
    static int16_t scroll[8][GBA_SCREEN_HEIGHT];
    bool ok = sGpuReady && !lines->otherChanges;
    bool strips = false;

    sGpuPicture = false;
    gMfInPlay = gMainGameMode == 1; // GAME_MODE_IN_GAME
    gMfLineBackdrop = NULL;
    gMfObjWindow = false;
    for (int bg = 0; bg < 4; bg++) {
        gMfLineH[bg] = gMfLineV[bg] = NULL;
        if (!ok || !(lines->io[0][1] & (1 << bg)))
            continue;
        gMfLineH[bg] = LineScroll(lines, 0x10 + bg * 4, 128, scroll[bg * 2], &ok);
        gMfLineV[bg] = LineScroll(lines, 0x12 + bg * 4, 64, scroll[bg * 2 + 1], &ok);
        strips |= gMfLineH[bg] || gMfLineV[bg];
    }
    gMfLineWin1 = ok ? LineWindow(lines, &ok) : NULL;
    // The OBJ window is worked out tile by tile, which strips can't be.
    if (strips && (lines->io[0][1] & 0x80))
        ok = false;
    if (ok && !BlendingFits(lines->io[0]))
        ok = false;
    for (int y = 1; y < GBA_SCREEN_HEIGHT; y++) {
        if (lines->backdrop[y] != lines->backdrop[0])
            gMfLineBackdrop = lines->backdrop;
    }
    if (!ok || !Port_GpuRenderer_CanRenderFrame()) {
#ifdef PORT_DEV_COMPARE
        if (Port_FrameCount() % PORT_DEV_COMPARE == 0)
            Port_Log("CPU room %d:%d frame %llu: %s dispcnt %02x%02x mosaic %02x%02x win %02x%02x %02x%02x", gCurrentArea,
                     gCurrentRoom, (unsigned long long)Port_FrameCount(),
                     lines->otherChanges ? "registers change" : ok ? "unsupported" : "scroll", lines->io[0][1],
                     lines->io[0][0], lines->io[0][0x4D], lines->io[0][0x4C], lines->io[0][0x41], lines->io[0][0x40],
                     lines->io[0][0x43], lines->io[0][0x42]);
#endif
        sCpuPictures++;
        return false;
    }
    if (Port_GpuRenderer_CollectNeedsIdleGpu())
        BeginFrame();
    const u64 t0 = svcGetSystemTick();
    Port_GpuRenderer_CollectFrame();
    sGpuCollect += svcGetSystemTick() - t0;
    sGpuPictures++;
    sGpuPicture = true;
    return true;
}

static void PerfFrame(u64 work, u64 submit, bool picture)
{
    int least = 0;
    const u64 total = work + submit;

    for (int i = 1; i < SLOW_FRAMES; i++) {
        if (sSlow[i].work + sSlow[i].submit < sSlow[least].work + sSlow[least].submit)
            least = i;
    }
    if (total > sSlow[least].work + sSlow[least].submit) {
        sSlow[least].work = work;
        sSlow[least].submit = submit;
        memcpy(sSlow[least].phase, gMfPhaseTicks, sizeof(gMfPhaseTicks));
        memcpy(sSlow[least].count, gMfPhaseCount, sizeof(gMfPhaseCount));
        memcpy(sSlow[least].part, sFramePart, sizeof(sFramePart));
        sSlow[least].frame = (unsigned long long)Port_FrameCount();
        sSlow[least].area = gCurrentArea;
        sSlow[least].room = gCurrentRoom;
        sSlow[least].picture = !picture ? '-' : sGpuPicture ? 'G' : 'C';
    }
#ifdef PORT_DEV_FRAMES
    if (picture) {
        const double m = 1000.0 / SYSCLOCK_ARM11;
        Port_Log("F %llu %d:%d work %.1f submit %.1f picture %.1f | diff %.2f obj %.2f bg %.2f rest %.2f | maps %.2f items %.2f | lookups %u decodes %u cells %u",
                 (unsigned long long)Port_FrameCount(), gCurrentArea, gCurrentRoom, work * m, submit * m, sFramePart[PORT_PERF_PICTURE] * m,
                 gMfPhaseTicks[PERF_PHASE_VRAM_DIFF] * m, gMfPhaseTicks[PERF_PHASE_SPRITES] * m, gMfPhaseTicks[PERF_PHASE_BG] * m,
                 gMfPhaseTicks[PERF_PHASE_COLLECT_REST] * m, gMfPhaseTicks[PERF_PHASE_DRAW_MAPS] * m, gMfPhaseTicks[PERF_PHASE_DRAW_ITEMS] * m,
                 gMfPhaseCount[PERF_COUNT_TILE_LOOKUPS], gMfPhaseCount[PERF_COUNT_TILE_DECODES], gMfPhaseCount[PERF_COUNT_TILE_POSITIONS]);
    }
#endif
    memset(gMfPhaseTicks, 0, sizeof(gMfPhaseTicks));
    memset(gMfPhaseCount, 0, sizeof(gMfPhaseCount));
    memset(sFramePart, 0, sizeof(sFramePart));
    sPerf.frames++;
    sPerf.pictures += picture;
    sPerf.work += work;
    if (work > sPerf.workMax)
        sPerf.workMax = work;
    if (sPerf.frames < 600)
        return;
    const u64 now = svcGetSystemTick();
    const double ms = 1000.0 / SYSCLOCK_ARM11;
    LogLater("perf: %.1f game fps, %.1f pictures/s, cpu %.2f ms avg %.2f max, gpu wait %.2f, submit %.2f, late %lu (%lu within the slack), gpu drawing %.2f, underruns %lu dropped %lu, linear free %lu KiB",
             sPerf.frames * 1000.0 / ((double)(now - sPerf.since) * ms),
             sPerf.pictures * 1000.0 / ((double)(now - sPerf.since) * ms), (double)sPerf.work * ms / sPerf.frames,
             (double)sPerf.workMax * ms,
             (double)sPerf.gpuWait * ms / (sPerf.pictures ? sPerf.pictures : 1),
             (double)sPerf.submit * ms / (sPerf.pictures ? sPerf.pictures : 1), (unsigned long)sPerf.late, (unsigned long)sPerf.slack,
             (double)sPerf.gpuDraw / (sPerf.pictures ? sPerf.pictures : 1), (unsigned long)sUnderruns, (unsigned long)sDropped,
             (unsigned long)(linearSpaceFree() / 1024));
    LogLater("      game %.2f ms/frame, picture %.2f ms/picture (%lu GPU at %.2f, %lu CPU), sound %.2f ms/frame",
             (double)sPerf.part[PORT_PERF_GAME] * ms / sPerf.frames,
             (double)sPerf.part[PORT_PERF_PICTURE] * ms / (sPerf.pictures ? sPerf.pictures : 1),
             (unsigned long)sGpuPictures, (double)sGpuCollect * ms / (sGpuPictures ? sGpuPictures : 1),
             (unsigned long)sCpuPictures,
             (double)sPerf.part[PORT_PERF_SOUND] * ms / sPerf.frames);
    for (int i = 0; i < SLOW_FRAMES; i++) {
        LogLater("      slow frame %llu, room %d:%d: %.1f ms (game %.1f, picture %.1f %c, sound %.1f, submit %.1f; bg %.1f, obj %.1f, maps %.1f, %u tiles, %u cells)", sSlow[i].frame,
                 sSlow[i].area, sSlow[i].room, (double)(sSlow[i].work + sSlow[i].submit) * ms, (double)sSlow[i].part[PORT_PERF_GAME] * ms,
                 (double)sSlow[i].part[PORT_PERF_PICTURE] * ms, sSlow[i].picture,
                 (double)sSlow[i].part[PORT_PERF_SOUND] * ms, (double)sSlow[i].submit * ms,
                 (double)sSlow[i].phase[PERF_PHASE_BG] * ms, (double)sSlow[i].phase[PERF_PHASE_SPRITES] * ms,
                 (double)sSlow[i].phase[PERF_PHASE_DRAW_MAPS] * ms, sSlow[i].count[PERF_COUNT_TILE_DECODES],
                 sSlow[i].count[PERF_COUNT_TILE_POSITIONS]);
    }
    __dmb();
    sLaterReady = true;
    if (!sBottomThread)
        WriteLater();
    memset(sSlow, 0, sizeof(sSlow));
    memset(&sPerf, 0, sizeof(sPerf));
    sGpuPictures = sCpuPictures = 0;
    sGpuCollect = 0;
    sPerf.since = now;
}

#ifdef PORT_DEV_COMPARE
// ---- development: the GPU's picture against the software PPU's ------------------
// Every PORT_DEV_COMPARE frames, counts the pixels that differ and logs them
// with the room; the first pictures that differ are written to the SD card
// (PPU on the left, GPU on the right). Needs the 1:1 picture size.

static void ComparePictures(void)
{
    static u8* shot;
    static u8 row[GBA_SCREEN_WIDTH * 6];
    static int written;
    const u32* ppu = sTopPixels[sTopIndex];
    int wrong = 0, y0 = 999, y1 = -1;
    char path[96];

    if (!shot)
        shot = linearAlloc(240 * 400 * 4);
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    C3D_FrameEnd(0);
    gspWaitForVBlank();
    C3D_SyncDisplayTransfer((u32*)sTop->frameBuf.colorBuf, GX_BUFFER_DIM(240, 400), (u32*)shot, GX_BUFFER_DIM(240, 400),
                            GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGBA8));
    GSPGPU_InvalidateDataCache(shot, 240 * 400 * 4);
#define GPU_PIXEL(X, Y) (&shot[((80 + (X)) * 240 + 239 - (40 + (Y))) * 4]) // A, B, G, R
    for (int y = 0; y < GBA_SCREEN_HEIGHT; y++) {
        for (int x = 0; x < GBA_SCREEN_WIDTH; x++) {
            const u32 a = ppu[y * TEX_W + x];
            const u8* b = GPU_PIXEL(x, y);
            const int dr = (int)(a & 0xFF) / 8 - b[3] / 8, dg = (int)((a >> 8) & 0xFF) / 8 - b[2] / 8,
                      db = (int)((a >> 16) & 0xFF) / 8 - b[1] / 8;
            if (abs(dr) > 1 || abs(dg) > 1 || abs(db) > 1) {
                wrong++;
                y0 = y < y0 ? y : y0;
                y1 = y > y1 ? y : y1;
            }
        }
    }
    if (wrong < 8)
        return;
    snprintf(path, sizeof(path), DATA_DIR "/cmp-%d-%d-%llu.ppm", gCurrentArea, gCurrentRoom,
             (unsigned long long)Port_FrameCount());
    Port_Log("DIFF room %d:%d frame %llu: %d pixels, lines %d-%d dispcnt %02x%02x bld %02x%02x %02x%02x %02x win1 %02x%02x %02x%02x in %02x out %02x mosaic %02x%02x prio %d%d%d%d%s%s", gCurrentArea,
             gCurrentRoom, (unsigned long long)Port_FrameCount(), wrong, y0, y1, gPortIo[1], gPortIo[0], gPortIo[0x51],
             gPortIo[0x50], gPortIo[0x53], gPortIo[0x52], gPortIo[0x54], gPortIo[0x43], gPortIo[0x42], gPortIo[0x47],
             gPortIo[0x46], gPortIo[0x49], gPortIo[0x4A], gPortIo[0x4D], gPortIo[0x4C], gPortIo[0x08] & 3, gPortIo[0x0A] & 3,
             gPortIo[0x0C] & 3, gPortIo[0x0E] & 3, gMfLineWin1 ? " window" : "", gMfLineBackdrop ? " gradient" : "");
    if (written++ >= 150)
        return;
    FILE* f = fopen(path, "wb");
    if (!f)
        return;
    fprintf(f, "P6 %d %d 255\n", GBA_SCREEN_WIDTH * 2, GBA_SCREEN_HEIGHT);
    for (int y = 0; y < GBA_SCREEN_HEIGHT; y++) {
        for (int x = 0; x < GBA_SCREEN_WIDTH; x++) {
            const u32 a = ppu[y * TEX_W + x];
            const u8* b = GPU_PIXEL(x, y);
            u8* out = &row[x * 3];
            out[0] = (u8)a, out[1] = (u8)(a >> 8), out[2] = (u8)(a >> 16);
            out += GBA_SCREEN_WIDTH * 3;
            out[0] = b[3], out[1] = b[2], out[2] = b[1];
        }
        fwrite(row, 1, sizeof(row), f);
    }
    fclose(f);
}

#endif

#if defined(PORT_DEV_COMPARE) || defined(PORT_DEV_FRAMES)
// Environment variables from the SD card, one NAME=value per line.
static void ReadDevEnvironment(void)
{
    char line[256];
    FILE* f = fopen(DATA_DIR "/dev.txt", "r");

    while (f && fgets(line, sizeof(line), f)) {
        char* value = strchr(line, '=');
        if (!value)
            continue;
        *value++ = 0;
        value[strcspn(value, "\r\n")] = 0;
        setenv(line, value, 1);
    }
    if (f)
        fclose(f);
}
#endif

// The bottom screen is drawn by the CPU, a few times per second. It takes an Old
// 3DS longer than a frame has left, so a thread that only runs while the game
// waits for the screen or the GPU does it, over as many frames as it needs.
static LightEvent sBottomEvent;
static volatile bool sBottomBusy, sBottomDone, sBottomQuit;
static bool sBottomDraw, sSettingsSave; // what the thread has to do
static bool sTouching;

static const struct {
    const char* name;
    int* value;
    int max;
} sSettings[] = {
    { "spoilers", &gPortBottomSettings.spoilers, 1 },
    { "picture", &gPortBottomSettings.picture, PORT_PICTURE_COUNT - 1 },
    { "volume", &gPortBottomSettings.volume, 10 },
    { "swap_buttons", &gPortBottomSettings.swapButtons, 1 },
    { "arm_toggle", &gPortBottomSettings.armToggle, 1 },
    { "hud_below", &gPortBottomSettings.hudBelow, 1 },
    { "language", &gPortBottomSettings.language, PORT_LANGUAGE_COUNT - 1 },
};
#define SETTINGS_COUNT (sizeof(sSettings) / sizeof(sSettings[0]))

// Until the player chooses one, the game's language is the console's.
static int SystemLanguage(void)
{
    u8 language = CFG_LANGUAGE_EN;

    if (R_SUCCEEDED(cfguInit())) {
        CFGU_GetSystemLanguage(&language);
        cfguExit();
    }
    return language == CFG_LANGUAGE_PT ? PORT_LANGUAGE_PT_BR : PORT_LANGUAGE_ENGLISH;
}

static void ReadSettings(void)
{
    char line[64], name[32];
    int value;
    FILE* f = fopen(SETTINGS_PATH, "r");

    gPortBottomSettings.language = SystemLanguage();
    while (f && fgets(line, sizeof(line), f)) {
        if (sscanf(line, "%31[a-z_] = %d", name, &value) != 2)
            continue;
        for (size_t i = 0; i < SETTINGS_COUNT; i++) {
            if (strcmp(name, sSettings[i].name) == 0 && value >= 0 && value <= sSettings[i].max)
                *sSettings[i].value = value;
        }
    }
    if (f)
        fclose(f);
}

static void WriteSettings(void)
{
    FILE* f = fopen(SETTINGS_PATH, "w");

    if (!f)
        return;
    for (size_t i = 0; i < SETTINGS_COUNT; i++)
        fprintf(f, "%s = %d\n", sSettings[i].name, *sSettings[i].value);
    fclose(f);
}

static void BottomThread(void* arg)
{
    (void)arg;
    for (;;) {
        LightEvent_Wait(&sBottomEvent);
        if (sBottomQuit)
            return;
        WriteLater();
        if (sSettingsSave) {
            sSettingsSave = false;
            WriteSettings();
        }
        if (sBottomDraw)
            Port_BottomDraw((uint32_t*)sBottomPixels[sBottomIndex ^ 1], BOTTOM_TEX_W);
        __dmb();
        sBottomDone = sBottomDraw;
        sBottomBusy = false;
    }
}

static void BottomInit(void)
{
    s32 priority = 0x30;

    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    LightEvent_Init(&sBottomEvent, RESET_ONESHOT);
    sBottomThread = threadCreate(BottomThread, NULL, 32 * 1024, priority + 1, -2, false);
    if (!sBottomThread)
        Port_Log("no thread for the bottom screen");
}

static void BottomExit(void)
{
    if (!sBottomThread)
        return;
    sBottomQuit = true;
    LightEvent_Signal(&sBottomEvent);
    threadJoin(sBottomThread, U64_MAX);
    threadFree(sBottomThread);
    sBottomThread = NULL;
    WriteLater();
    if (sSettingsSave)
        WriteSettings();
}

// Every frame: takes the picture the thread finished and gives it the next one.
static void BottomUpdate(void)
{
    static unsigned ticks;

    if (sBottomDone) {
        sBottomDone = false;
        sBottomIndex ^= 1;
        sBottomDirty = true;
    }
    if (Port_BottomSettingsChanged()) {
        SetVolume();
        sSettingsSave = true;
    }
    if (ticks++ % 64 == 0) {
        const time_t now = time(NULL);
        const struct tm* t = localtime(&now);
        Port_BottomSetClock(t->tm_hour, t->tm_min);
    }
    if (!sBottomThread || sBottomBusy || (ticks % 16 != 0 && !(sTouching && ticks % 2 == 0)))
        return;
    sBottomDraw = Port_BottomSnapshot();
    if (sBottomDraw || sSettingsSave || sLaterReady) {
        sBottomBusy = true;
        LightEvent_Signal(&sBottomEvent);
    }
}

bool Port_HostPresent(const uint32_t* abgr, int width, int height)
{
    const bool picture = abgr != NULL;
    (void)width;
    (void)height;

    if (!aptMainLoop())
        return false;

    BottomUpdate();

    const u64 worked = svcGetSystemTick() - sFrameStart;
    u64 submit = 0;
    if (picture) {
        BeginFrame();
        const u64 t1 = svcGetSystemTick();
        // Uploads first: they have to end before the GPU draws with them.
        if (!sGpuPicture)
            Upload(&sTopTex, sTopPixels[sTopIndex], GBA_SCREEN_HEIGHT);
        if (sBottomDirty)
            Upload(&sBottomTex, sBottomPixels[sBottomIndex], PORT_BOTTOM_H);
        C2D_Prepare();
        if (sGpuPicture) {
            Port_GpuRenderer_DrawFrame();
            // Back to citro2d's own state for the bottom screen.
            C2D_Flush();
            C2D_Prepare();
        } else {
            C3D_TexSetFilter(&sTopTex, GPU_NEAREST, GPU_NEAREST);
            BeginScreen(sTop);
            if (Platform3DS_Scaled()) {
                int origin, left, right;
                const bool wide = Port_WidePlacement(&origin, &left, &right);
                if (Port_WideStretched())
                    DrawImage(&sTopTex, 240, 160, 0, 0, 400, 240);
                else
                    DrawImage(&sTopTex, 240, 160, wide ? origin * 1.5f - 1 : 20, 0, 360, 240);
            } else {
                DrawImage(&sTopTex, 240, 160, 80, 40, 240, 160);
            }
        }
        if (sBottomDirty) {
            BeginScreen(sBottom);
            DrawImage(&sBottomTex, PORT_BOTTOM_W, PORT_BOTTOM_H, 0, 0, PORT_BOTTOM_W, PORT_BOTTOM_H);
        }
        sBottomDirty = false;
        if (!sHold)
            EndFrame();
        sPerf.gpuDraw += C3D_GetDrawingTime(); // of the previous picture
        submit = svcGetSystemTick() - t1;
        sPerf.submit += submit;
        sHaveTop = true;
#ifdef PORT_DEV_COMPARE
        if (sGpuPicture && Port_FrameCount() % PORT_DEV_COMPARE == 0)
            ComparePictures();
#endif
        if (!sGpuPicture) {
            sTopIndex ^= 1;
            virtuappu_mode1_set_output_buffer((uint32_t*)sTopPixels[sTopIndex], TEX_W);
        }
    }
    PerfFrame(worked, submit, picture);
    Port_WideSetWidth(gPortBottomSettings.picture == PORT_PICTURE_WIDE ? PORT_PICTURE_WIDE_W : GBA_SCREEN_WIDTH);
    return true;
}

void Port_HostWaitFrame(void)
{
    u64 now = svcGetSystemTick();

    sDueTick += REFRESH_TICKS;
    if ((double)now < sDueTick) {
        // On time: wait for the refresh, which is also the clock.
        do {
            gspWaitForVBlank();
            now = svcGetSystemTick();
        } while ((double)now < sDueTick - REFRESH_TICKS / 2);
        sDueTick = (double)now;
        sSkipNext = false;
        sSkipped = 0;
    } else if (sHold && (double)now < sDueTick + HOLD_SLACK) {
        // The GPU still has time before the refresh the picture is meant for.
        sPerf.slack++;
        sSkipNext = false;
        sSkipped = 0;
    } else if (sSkipped < MAX_SKIPPED) {
        sPerf.late++;
        // Late: catch up by not drawing the next picture.
        sSkipNext = true;
        sSkipped++;
    } else {
        // Too slow to catch up: draw one and give up the lost time.
        sSkipNext = false;
        sSkipped = 0;
        sDueTick = (double)now;
    }
    sFrameStart = sPartStart = svcGetSystemTick();
    EndFrame();
}

// ---- pause -------------------------------------------------------------------

static bool sPauseWanted, sSkipWanted;

static void ReadTouch(void)
{
    touchPosition t = { 0, 0 };

    sTouching = (hidKeysHeld() & KEY_TOUCH) != 0;
    if (sTouching)
        hidTouchRead(&t);
    Port_BottomTouch(sTouching, t.px, t.py);
}

// The last picture, darker, with the word on it. The picture stays in the
// target since it was drawn: nothing else has to be drawn again.
static void DrawPaused(Sign* sign, bool first)
{
    if (first) {
        // Drawn again each time: the language may have changed. The pixels
        // stay, as the GPU copies them later.
        if (!sign->pixels && C3D_TexInit(&sign->tex, TEX_W, 128, GPU_RGBA8)) {
            C3D_TexSetFilter(&sign->tex, GPU_NEAREST, GPU_NEAREST);
            sign->pixels = linearMemAlign(TEX_W * 128 * sizeof(u32), 0x80);
        }
        if (sign->pixels) {
            memset(sign->pixels, 0, TEX_W * 128 * sizeof(u32));
            sign->width = sign->draw((uint32_t*)sign->pixels, TEX_W);
        }
        BeginFrame();
        if (sign->width)
            Upload(&sign->tex, sign->pixels, 128);
        C3D_FrameEnd(0);
        sFrameBegun = false;
    }
    if (!first && !sBottomDirty)
        return;
    BeginFrame();
    if (sBottomDirty)
        Upload(&sBottomTex, sBottomPixels[sBottomIndex], PORT_BOTTOM_H);
    C2D_Prepare();
    if (first) {
        // The renderer leaves its own blending and depth behind.
        C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
        C3D_AlphaTest(false, GPU_ALWAYS, 0);
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_ONE, GPU_ZERO);
        C2D_SceneBegin(sTop);
        C2D_DrawRectSolid(0, 0, 0.5f, 400, 240, C2D_Color32(0, 0, 0, 120));
        C2D_Flush();
        if (sign->width)
            DrawImage(&sign->tex, sign->width, sign->height, (float)(400 - sign->width) / 2, (240 - sign->height) / 2,
                      sign->width, sign->height);
        C2D_Prepare();
    }
    if (sBottomDirty) {
        BeginScreen(sBottom);
        DrawImage(&sBottomTex, PORT_BOTTOM_W, PORT_BOTTOM_H, 0, 0, PORT_BOTTOM_W, PORT_BOTTOM_H);
    }
    sBottomDirty = false;
    EndFrame();
}

static uint16_t MapKeys(u32 held);

// The time since `start` doesn't count.
static void Resume(u64 start)
{
    sPerf.since += svcGetSystemTick() - start;
    sDueTick = (double)svcGetSystemTick();
    sFrameStart = sPartStart = svcGetSystemTick();
}

// START in the story of a new game: the scene stops until it is answered.
static void AskSkip(void)
{
    const u64 start = svcGetSystemTick();

    for (bool first = true;; first = false) {
        if (!aptMainLoop()) {
            Port_RequestQuit();
            break;
        }
        gspWaitForVBlank();
        hidScanInput();
        const u32 down = hidKeysDown();
        if (!first && (down & KEY_A)) {
            Port_IntroSkip();
            break;
        }
        if (!first && (down & (KEY_B | KEY_START)))
            break;
        BottomUpdate();
        DrawPaused(&sSkipSign, first);
    }
    Resume(start);
}

// START stops the game right where it is, between two frames, and gives the
// buttons to the bottom screen until START again.
void Port_HostFrameBoundary(void)
{
    const u64 start = svcGetSystemTick();
    bool first = true;

    if (States_Update(false))
        sPauseWanted = false;
#if defined(PORT_DEV_COMPARE) || defined(PORT_DEV_FRAMES)
    static bool sStageSet;
    if (!sStageSet && getenv("MF_INTRO_STAGE") && Port_IntroPlaying()) { // that scene of the story
        sStageSet = true;
        const int stage = atoi(getenv("MF_INTRO_STAGE")); // 83: scene 8, stage 3
        Port_IntroSetStage(stage / 10, stage % 10);
    }
#endif
    if (sSkipWanted) {
        sSkipWanted = false;
        if (Port_IntroPlaying())
            AskSkip();
    }
    if (!sPauseWanted)
        return;
    sPauseWanted = false;
    States_KeepPicture();
    Port_BottomSetPaused(true);
    for (;;) {
        if (!aptMainLoop()) {
            Port_RequestQuit();
            break;
        }
        gspWaitForVBlank();
        hidScanInput();
        if (hidKeysDown() & KEY_START)
            break;
        ReadTouch();
        Port_BottomKeys(MapKeys(hidKeysDown()), MapKeys(hidKeysHeld()));
        sTouching |= (hidKeysHeld() & ~KEY_TOUCH) != 0; // redraw as often as for a finger
        if (States_Update(true))
            break; // on with the game that was loaded
        BottomUpdate();
        DrawPaused(&sPausedSign, first);
        first = false;
    }
    Port_BottomSetPaused(false);
    Resume(start);
}

// ---- input -------------------------------------------------------------------

static uint16_t MapKeys(u32 held)
{
    static const struct {
        u32 from;
        u16 to;
    } map[] = {
        { KEY_A, PORT_KEY_A },         { KEY_B, PORT_KEY_B },           { KEY_Y, PORT_KEY_B },
        { KEY_X, PORT_KEY_A },         { KEY_L, PORT_KEY_L },           { KEY_R, PORT_KEY_R },
        { KEY_ZL, PORT_KEY_L },        { KEY_ZR, PORT_KEY_R },          { KEY_START, PORT_KEY_START },
        { KEY_SELECT, PORT_KEY_SELECT }, { KEY_UP, PORT_KEY_UP },       { KEY_DOWN, PORT_KEY_DOWN },
        { KEY_LEFT, PORT_KEY_LEFT },   { KEY_RIGHT, PORT_KEY_RIGHT },
    };
    u16 keys = 0;

    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
        if (held & map[i].from)
            keys |= map[i].to;
    }
    return keys;
}

uint16_t Port_HostPollKeys(void)
{
    const struct PortGameStatus* s = Port_ExtrasStatus();
    u16 keys;

    hidScanInput();
    keys = MapKeys(hidKeysHeld());
    ReadTouch();
    if (s->playing && !s->demo) {
        if (hidKeysDown() & KEY_START)
            sPauseWanted = true;
        keys &= ~PORT_KEY_START;
        if (gPortBottomSettings.swapButtons) {
            const u16 ab = keys & (PORT_KEY_A | PORT_KEY_B);
            if (ab == PORT_KEY_A || ab == PORT_KEY_B)
                keys ^= PORT_KEY_A | PORT_KEY_B;
        }
    } else if (Port_IntroPlaying() && (hidKeysDown() & KEY_START)) {
        sSkipWanted = true;
    }
    return Port_BottomGameKeys(keys);
}

void Port_HostRumble(float low, float high, float pulse, int pulseMs)
{
    (void)low;
    (void)high;
    (void)pulse;
    (void)pulseMs;
}

// ---- files -------------------------------------------------------------------

// Taken before anything else, so that the ROM is at the same address every
// time: the save states have pointers into it (port/src/savestate.c).
#define ROM_ROOM (8 * 1024 * 1024)
static uint8_t* sRomRoom;

static uint8_t* ReadRom(const char* path, size_t* size)
{
    uint8_t* data = NULL;
    long len;
    FILE* f = fopen(path, "rb");

    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len == ROM_ROOM && sRomRoom) {
        data = sRomRoom;
        sRomRoom = NULL; // whoever has it frees it
    } else if (len > 0 && len <= 32 * 1024 * 1024) {
        data = malloc((size_t)len);
    }
    if (data && fread(data, 1, (size_t)len, f) != (size_t)len) {
        free(data);
        data = NULL;
    }
    fclose(f);
    *size = (size_t)len;
    return data;
}

uint8_t* Port_HostLoadRom(size_t* size, const char* error)
{
    static const char* const paths[] = {
        DATA_DIR "/mf_us.gba", DATA_DIR "/mf.gba", DATA_DIR "/rom.gba", "sdmc:/roms/gba/mf_us.gba",
    };
    char text[512];

    if (!error) {
        for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
            uint8_t* rom = ReadRom(paths[i], size);
            if (rom) {
                Port_Log("ROM: %s, at %p", paths[i], (void*)rom);
                return rom;
            }
        }
        error = "ROM not found";
    }
    snprintf(text, sizeof(text), " %s\n\n Copie a ROM (USA) para:\n Copy your ROM (USA) to:\n\n %s", error, paths[0] + 5);
    Port_Log("%s", error);
    AudioExit();
    VideoExit();
    ShowMessage(text);
    return NULL;
}

void Port_HostRomAccepted(const uint8_t* rom, size_t size)
{
    (void)rom;
    (void)size;
    free(sRomRoom);
    sRomRoom = NULL;
    States_Init(); // it compares the states with this ROM
    sDueTick = (double)svcGetSystemTick();
    sFrameStart = svcGetSystemTick();
    sPerf.since = sFrameStart;
}

void Port_HostLoadSave(uint8_t* data, size_t size)
{
    // The backup is there alone if the power went off during the swap below.
    static const char* const paths[] = { SAVE_PATH, SAVE_PATH ".bak" };

    for (int i = 0; i < 2; i++) {
        FILE* f = fopen(paths[i], "rb");
        size_t got;
        if (!f)
            continue;
        got = fread(data, 1, size, f);
        fclose(f);
        if (got == size) {
            Port_Log("save read from %s", paths[i]);
            return;
        }
        Port_Log("%s is short", paths[i]);
        memset(data, 0xFF, size);
    }
    Port_Log("no save yet");
}

static void WriteSaveFile(const uint8_t* data, size_t size)
{
    // Write a new file, then swap: a power cut never leaves half a save.
    FILE* f = fopen(SAVE_PATH ".new", "wb");
    bool ok;

    if (!f) {
        Port_Log("can't write the save");
        return;
    }
    ok = fwrite(data, 1, size, f) == size;
    ok = fclose(f) == 0 && ok;
    if (!ok) {
        Port_Log("can't write the save");
        return;
    }
    remove(SAVE_PATH ".bak");
    rename(SAVE_PATH, SAVE_PATH ".bak");
    if (rename(SAVE_PATH ".new", SAVE_PATH) != 0)
        Port_Log("can't replace the save");
    else
        Port_Log("saved, frame %llu", (unsigned long long)Port_FrameCount());
}

// The SD card can take seconds (3.5 were seen on a console), so another thread
// writes the file and the game goes on. The newest save wins.
static u8 sSaveNext[0x10000], sSaveWriting[0x10000];
static bool sSaveWaiting, sSaveQuit; // under sSaveLock
static LightLock sSaveLock;
static LightEvent sSaveEvent;
static Thread sSaveThread;

static void SaveThread(void* arg)
{
    bool waiting, quit;
    (void)arg;

    do {
        LightEvent_Wait(&sSaveEvent);
        LightLock_Lock(&sSaveLock);
        waiting = sSaveWaiting;
        quit = sSaveQuit;
        sSaveWaiting = false;
        if (waiting)
            memcpy(sSaveWriting, sSaveNext, sizeof(sSaveWriting));
        LightLock_Unlock(&sSaveLock);
        if (waiting)
            WriteSaveFile(sSaveWriting, sizeof(sSaveWriting));
    } while (!quit);
}

static void SaveInit(void)
{
    s32 priority = 0x30;

    LightLock_Init(&sSaveLock);
    LightEvent_Init(&sSaveEvent, RESET_ONESHOT);
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    sSaveThread = threadCreate(SaveThread, NULL, 16 * 1024, priority + 1, -2, false);
    if (!sSaveThread)
        Port_Log("no thread for the save");
}

// Ends once the last save is on the card.
static void SaveExit(void)
{
    if (!sSaveThread)
        return;
    LightLock_Lock(&sSaveLock);
    sSaveQuit = true;
    LightLock_Unlock(&sSaveLock);
    LightEvent_Signal(&sSaveEvent);
    threadJoin(sSaveThread, U64_MAX);
    threadFree(sSaveThread);
    sSaveThread = NULL;
}

void Port_HostWriteSave(const uint8_t* data, size_t size)
{
    if (!sSaveThread || size != sizeof(sSaveNext)) {
        WriteSaveFile(data, size);
        return;
    }
    LightLock_Lock(&sSaveLock);
    memcpy(sSaveNext, data, size);
    sSaveWaiting = true;
    LightLock_Unlock(&sSaveLock);
    LightEvent_Signal(&sSaveEvent);
}

// ---- start and end -------------------------------------------------------------

bool Port_HostInit(const PortHostConfig* cfg)
{
    (void)cfg;
    sRomRoom = malloc(ROM_ROOM);
    mkdir("sdmc:/3ds", 0777);
    mkdir(DATA_DIR, 0777);
    sLog = fopen(LOG_PATH, "w");

#ifdef PORT_DEV_SKIP_ROM_CHECK
    setenv("MF_DEV_SKIP_ROM_CHECK", "1", 1); // emulator tests without game data
#endif
#if defined(PORT_DEV_COMPARE) || defined(PORT_DEV_FRAMES)
    ReadDevEnvironment();
#endif
#ifdef PORT_DEV_COMPARE
    gPortBottomSettings.picture = PORT_PICTURE_PIXELS;
#endif
#ifdef PORT_DEV_WARP
    setenv("MF_WARP", PORT_DEV_WARP, 1); // docs/PORT.md
    setenv("MF_WARP_FRAMES", "700", 1);
    setenv("MF_WARP_POWER_BOMBS", "1", 1);
#endif
#ifndef PORT_DEV_COMPARE
    ReadSettings();
#endif
    gfxInitDefault();
    APT_CheckNew3DS(&sNew3DS);
#ifdef PORT_FORCE_OLD3DS
    sNew3DS = false; // behave like an Old 3DS: 268 MHz, no extra core
#endif
    osSetSpeedupEnable(sNew3DS);
#ifndef PORT_DEV_COMPARE // reads back what the GPU just drew
    sHold = !sNew3DS;
#endif
    // Part of core 1, normally the system's (30%: more starves its services).
    if (R_SUCCEEDED(APT_SetAppCpuTimeLimit(30))) {
        u32 limit = 0;
        sCore1 = R_SUCCEEDED(APT_GetAppCpuTimeLimit(&limit)) && limit > 0;
    }
    Port_Log("Metroid Fusion 3DS %s, %s 3DS profile, core 1 %s", MF_VERSION, sNew3DS ? "New" : "Old",
             sCore1 ? "yes" : "no");
    if (!VideoInit()) {
        Port_Log("video init failed");
        return false;
    }
    virtuappu_mode1_set_old3ds_profile(!sNew3DS);
    virtuappu_mode1_set_output_buffer((uint32_t*)sTopPixels[0], TEX_W);
    AudioInit();
    Port_BottomSetInfo(MF_VERSION, sNew3DS ? "New 3DS" : "Old 3DS");
    BottomInit();
    SaveInit();
    return true;
}

void Port_HostShutdown(void)
{
    States_Exit();
    SaveExit();
    AudioExit();
    VideoExit();
    gfxExit();
    if (sLog) {
        Port_Log("closed after %llu frames", (unsigned long long)Port_FrameCount());
        fclose(sLog);
        sLog = NULL;
    }
}

int main(int argc, char** argv)
{
    return Port_Main(argc, argv);
}
