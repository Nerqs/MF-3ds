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

#include "port.h"
#include "../../../port/ppu/include/cpu/mode1.h"

// The game's main loop runs on the main thread.
u32 __stacksize__ = 256 * 1024;

#define DATA_DIR "sdmc:/3ds/MetroidFusion3DS"
#define SAVE_PATH DATA_DIR "/mf.sav"
#define LOG_PATH DATA_DIR "/log.txt"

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
#define BOTTOM_W 256
#define BOTTOM_H 192

static bool sVideo;
static C3D_RenderTarget* sTop;
static C3D_RenderTarget* sBottom;
static C3D_Tex sTopTex, sBottomTex;
static u32* sTopPixels[2]; // one is drawn into while the GPU may read the other
static int sTopIndex;
static u32* sBottomPixels;
static bool sHaveTop;
static bool sBottomDirty;
static bool sScaled = true;

static bool VideoInit(void)
{
    const size_t bytes = TEX_W * TEX_H * sizeof(u32);

    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE) || !C2D_Init(256))
        return false;
    C2D_Prepare();
    sTop = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    sBottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    if (!sTop || !sBottom || !C3D_TexInit(&sTopTex, TEX_W, TEX_H, GPU_RGBA8) ||
        !C3D_TexInit(&sBottomTex, TEX_W, TEX_H, GPU_RGBA8))
        return false;
    C3D_TexSetWrap(&sTopTex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    C3D_TexSetWrap(&sBottomTex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    C3D_TexSetFilter(&sBottomTex, GPU_LINEAR, GPU_LINEAR);
    sTopPixels[0] = linearMemAlign(bytes, 0x80);
    sTopPixels[1] = linearMemAlign(bytes, 0x80);
    sBottomPixels = linearMemAlign(bytes, 0x80);
    if (!sTopPixels[0] || !sTopPixels[1] || !sBottomPixels)
        return false;
    memset(sTopPixels[0], 0, bytes);
    memset(sTopPixels[1], 0, bytes);
    memset(sBottomPixels, 0, bytes);
    sVideo = true;
    return true;
}

static void VideoExit(void)
{
    if (!sVideo)
        return;
    sVideo = false;
    virtuappu_mode1_shutdown_workers();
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
    GSPGPU_FlushDataCache(pixels, (u32)(TEX_W * height * 4));
    C3D_SyncDisplayTransfer(pixels, GX_BUFFER_DIM(TEX_W, height), (u32*)tex->data, GX_BUFFER_DIM(TEX_W, TEX_H),
                            GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(1) | GX_TRANSFER_RAW_COPY(0) |
                                GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) |
                                GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGBA8) |
                                GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
}

static void DrawImage(C3D_RenderTarget* target, C3D_Tex* tex, int w, int h, float x, float y, float dw, float dh)
{
    // An eighth of a texel off the texel edges, so scaled columns are even.
    const float shift = 0.125f;
    const Tex3DS_SubTexture sub = {
        (u16)w, (u16)h, shift / TEX_W, 1.0f - shift / TEX_H, (w + shift) / TEX_W, 1.0f - (h + shift) / TEX_H,
    };
    const C2D_Image image = { tex, &sub };

    C2D_TargetClear(target, C2D_Color32(0, 0, 0, 255));
    C2D_SceneBegin(target);
    C2D_DrawImageAt(image, x, y, 0.5f, NULL, dw / w, dh / h);
    // citro2d batches the quad and sets its own texture stages when it emits
    // it: C2D_Prepare's state is replaced just before flushing.
    SwizzleEnv();
    C2D_Flush();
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

static void AudioInit(void)
{
    float mix[12] = { 1.0f, 1.0f };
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
    ndspChnSetMix(0, mix);
    sAudio = true;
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
static int sMode = PORT_SCREEN2_MAP;

static struct {
    u32 frames, pictures;
    u64 work, workMax, since;
    u64 gpuWait, submit, late; // GPU still busy, uploads + draw, frames started late
    u64 part[PORT_PERF_COUNT];
} sPerf;
static u64 sPartStart;

void Port_HostPerfMark(int part)
{
    const u64 now = svcGetSystemTick();
    sPerf.part[part] += now - sPartStart;
    sPartStart = now;
}

bool Port_HostSkipPicture(void)
{
    return sSkipNext;
}

static void PerfFrame(u64 work, bool picture)
{
    sPerf.frames++;
    sPerf.pictures += picture;
    sPerf.work += work;
    if (work > sPerf.workMax)
        sPerf.workMax = work;
    if (sPerf.frames < 600)
        return;
    const u64 now = svcGetSystemTick();
    const double ms = 1000.0 / SYSCLOCK_ARM11;
    Port_Log("perf: %.1f game fps, %.1f pictures/s, cpu %.2f ms avg %.2f max, gpu wait %.2f, submit %.2f, late %lu, underruns %lu dropped %lu, linear free %lu KiB",
             sPerf.frames * 1000.0 / ((double)(now - sPerf.since) * ms),
             sPerf.pictures * 1000.0 / ((double)(now - sPerf.since) * ms), (double)sPerf.work * ms / sPerf.frames,
             (double)sPerf.workMax * ms,
             (double)sPerf.gpuWait * ms / (sPerf.pictures ? sPerf.pictures : 1),
             (double)sPerf.submit * ms / (sPerf.pictures ? sPerf.pictures : 1), (unsigned long)sPerf.late, (unsigned long)sUnderruns, (unsigned long)sDropped,
             (unsigned long)(linearSpaceFree() / 1024));
    Port_Log("      game %.2f ms/frame, picture %.2f ms/picture, sound %.2f ms/frame",
             (double)sPerf.part[PORT_PERF_GAME] * ms / sPerf.frames,
             (double)sPerf.part[PORT_PERF_PICTURE] * ms / (sPerf.pictures ? sPerf.pictures : 1),
             (double)sPerf.part[PORT_PERF_SOUND] * ms / sPerf.frames);
    memset(&sPerf, 0, sizeof(sPerf));
    sPerf.since = now;
}

bool Port_HostPresent(const uint32_t* abgr, int width, int height)
{
    const bool picture = abgr != NULL;
    (void)width;
    (void)height;

    if (!aptMainLoop())
        return false;

    // The bottom screen is drawn by the CPU: a few times per second is enough,
    // and never in a frame that is already late.
    if (picture && Port_FrameCount() % 16 == 0) {
        static u32 canvas[BOTTOM_W * BOTTOM_H];
        Port_SecondScreenRender((uint32_t*)canvas, BOTTOM_W, BOTTOM_H, sMode);
        memcpy(sBottomPixels, canvas, sizeof(canvas));
        sBottomDirty = true;
    }

    const u64 worked = svcGetSystemTick() - sFrameStart;
    if (picture) {
        const u64 t0 = svcGetSystemTick();
        C3D_FrameBegin(0);
        const u64 t1 = svcGetSystemTick();
        sPerf.gpuWait += t1 - t0;
        Upload(&sTopTex, sTopPixels[sTopIndex], GBA_SCREEN_HEIGHT);
        if (sBottomDirty)
            Upload(&sBottomTex, sBottomPixels, BOTTOM_H);
        C2D_Prepare();
        C3D_TexSetFilter(&sTopTex, GPU_NEAREST, GPU_NEAREST);
        if (sScaled)
            DrawImage(sTop, &sTopTex, 240, 160, 20, 0, 360, 240);
        else
            DrawImage(sTop, &sTopTex, 240, 160, 80, 40, 240, 160);
        if (sBottomDirty)
            DrawImage(sBottom, &sBottomTex, BOTTOM_W, BOTTOM_H, 0, 0, 320, 240);
        sBottomDirty = false;
        C3D_FrameEnd(0);
        sPerf.submit += svcGetSystemTick() - t1;
        sHaveTop = true;
        sTopIndex ^= 1;
        virtuappu_mode1_set_output_buffer((uint32_t*)sTopPixels[sTopIndex], TEX_W);
    }
    PerfFrame(worked, picture);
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
}

void Port_HostFrameBoundary(void)
{
}

// ---- input -------------------------------------------------------------------

uint16_t Port_HostPollKeys(void)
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
    u32 held, down;

    hidScanInput();
    held = hidKeysHeld();
    down = hidKeysDown();
    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
        if (held & map[i].from)
            keys |= map[i].to;
    }
    // Touch: left half = map / status, right half = picture size.
    if (down & KEY_TOUCH) {
        touchPosition t;
        hidTouchRead(&t);
        if (t.px < 160)
            sMode = sMode == PORT_SCREEN2_MAP ? PORT_SCREEN2_STATUS : PORT_SCREEN2_MAP;
        else
            sScaled = !sScaled;
    }
    return keys;
}

void Port_HostRumble(float low, float high, float pulse, int pulseMs)
{
    (void)low;
    (void)high;
    (void)pulse;
    (void)pulseMs;
}

// ---- files -------------------------------------------------------------------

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
    if (len > 0 && len <= 32 * 1024 * 1024)
        data = malloc((size_t)len);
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
                Port_Log("ROM: %s", paths[i]);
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
    sDueTick = (double)svcGetSystemTick();
    sFrameStart = svcGetSystemTick();
    sPerf.since = sFrameStart;
}

void Port_HostLoadSave(uint8_t* data, size_t size)
{
    FILE* f = fopen(SAVE_PATH, "rb");
    if (!f)
        return;
    if (fread(data, 1, size, f) != size)
        Port_Log("%s is short", SAVE_PATH);
    fclose(f);
}

void Port_HostWriteSave(const uint8_t* data, size_t size)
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
}

// ---- start and end -------------------------------------------------------------

bool Port_HostInit(const PortHostConfig* cfg)
{
    (void)cfg;
    mkdir("sdmc:/3ds", 0777);
    mkdir(DATA_DIR, 0777);
    sLog = fopen(LOG_PATH, "w");

#ifdef PORT_DEV_SKIP_ROM_CHECK
    setenv("MF_DEV_SKIP_ROM_CHECK", "1", 1); // emulator tests without game data
#endif
#ifdef PORT_DEV_WARP
    setenv("MF_WARP", PORT_DEV_WARP, 1); // docs/PORT.md
#endif
    gfxInitDefault();
    APT_CheckNew3DS(&sNew3DS);
#ifdef PORT_FORCE_OLD3DS
    sNew3DS = false; // behave like an Old 3DS: 268 MHz, no extra core
#endif
    osSetSpeedupEnable(sNew3DS);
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
    return true;
}

void Port_HostShutdown(void)
{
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
