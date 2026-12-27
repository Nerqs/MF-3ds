// SPDX-License-Identifier: GPL-3.0-or-later
// Metroid Fusion 3DS — the save states on the SD card.
//
// Each one is a file, estados/estado<id>.mfs: a header with what the list
// shows, a picture of the top screen and the machine (port/src/savestate.c).
// Ids only grow, so the list keeps the order they were made in; writing over
// one keeps its id. The card can take seconds, so a thread writes the files.
#include "states.h"

#include "bottom_screen.h"
#include "port.h"
#include "../gpu/port_gpu_renderer.h"

#include <3ds.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define STATES_DIR "sdmc:/3ds/MetroidFusion3DS/estados"
#define MAX_STATES 200
#define FILE_MAGIC "MF3DSST"
#define SHOT_BYTES (PORT_STATE_SHOT_W * PORT_STATE_SHOT_H * sizeof(u16))

typedef struct FileHeader {
    char magic[8];
    u32 headerSize, stateSize;
    PortStateInfo info;
} FileHeader;

static PortStateInfo sList[MAX_STATES]; // newest first
static int sCount;
static u16 sPicture[PORT_STATE_SHOT_W * PORT_STATE_SHOT_H];

// One file at a time, handed to the thread.
static struct {
    u8* data; // the whole file, malloc'ed
    size_t size;
    int id;
} sJob;
static volatile bool sWriting, sWritten, sWriteOk, sQuit;
static LightEvent sWake, sDone;
static Thread sThread;

static void Path(char* out, size_t size, int id, const char* suffix)
{
    snprintf(out, size, STATES_DIR "/estado%04d.mfs%s", id, suffix);
}

// ---- writing ---------------------------------------------------------------

static bool WriteFile(void)
{
    char path[96], fresh[96];
    FILE* f;
    bool ok;

    Path(path, sizeof(path), sJob.id, "");
    Path(fresh, sizeof(fresh), sJob.id, ".new");
    f = fopen(fresh, "wb");
    if (!f)
        return false;
    ok = fwrite(sJob.data, 1, sJob.size, f) == sJob.size;
    ok = fclose(f) == 0 && ok;
    if (!ok) {
        remove(fresh);
        return false;
    }
    remove(path);
    return rename(fresh, path) == 0;
}

static void DoJob(void)
{
    sWriteOk = WriteFile();
    free(sJob.data);
    sJob.data = NULL;
    __dmb();
    sWritten = true;
}

static void WriterThread(void* arg)
{
    (void)arg;
    for (;;) {
        LightEvent_Wait(&sWake);
        if (sWriting && !sWritten) {
            DoJob();
            LightEvent_Signal(&sDone);
        }
        if (sQuit)
            return;
    }
}

static int Find(int id)
{
    for (int i = 0; i < sCount; i++) {
        if (sList[i].id == id)
            return i;
    }
    return -1;
}

static void Publish(void)
{
    Port_BottomSetStates(sList, sCount);
}

// Takes note of a write that ended; with `wait`, once it does.
static void Finish(bool wait)
{
    if (!sWriting)
        return;
    if (wait && !sWritten)
        LightEvent_Wait(&sDone);
    if (!sWritten)
        return;
    __dmb();
    LightEvent_Clear(&sDone);
    sWriting = sWritten = false;
    const int i = Find(sJob.id);
    if (i >= 0)
        sList[i].state = sWriteOk ? PORT_STATE_READY : PORT_STATE_FAILED;
    Port_Log("state %d %s, frame %llu", sJob.id, sWriteOk ? "written" : "could not be written",
             (unsigned long long)Port_FrameCount());
    Publish();
}

// ---- pictures ----------------------------------------------------------------

// The top screen's 400x240, column by column from the bottom, to half its
// size and RGB565.
static void TakePicture(u16* out)
{
    u16 w, h;
    const u8* fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &w, &h);

    GSPGPU_InvalidateDataCache(fb, 400 * 240 * 3);
    for (int y = 0; y < PORT_STATE_SHOT_H; y++) {
        for (int x = 0; x < PORT_STATE_SHOT_W; x++) {
            const u8* a = fb + (x * 2 * 240 + 239 - y * 2) * 3; // B, G, R
            const u8* b = a + 240 * 3;
            const unsigned blue = a[0] + a[-3] + b[0] + b[-3], green = a[1] + a[-2] + b[1] + b[-2],
                           red = a[2] + a[-1] + b[2] + b[-1];
            out[y * PORT_STATE_SHOT_W + x] = (u16)(red >> 5 << 11 | green >> 4 << 5 | blue >> 5);
        }
    }
}

void States_KeepPicture(void)
{
    TakePicture(sPicture);
}

// ---- the list ------------------------------------------------------------------

static bool ReadHeader(int id, FileHeader* h, u8* machine)
{
    char path[96];
    FILE* f;
    bool ok;

    Path(path, sizeof(path), id, "");
    f = fopen(path, "rb");
    if (!f)
        return false;
    ok = fread(h, sizeof(*h), 1, f) == 1 && memcmp(h->magic, FILE_MAGIC, sizeof(h->magic)) == 0 &&
         h->headerSize == sizeof(*h) && fseek(f, SHOT_BYTES, SEEK_CUR) == 0 &&
         fread(machine, Port_StateHeaderSize(), 1, f) == 1;
    fclose(f);
    return ok;
}

static int NewestFirst(const void* a, const void* b)
{
    return ((const PortStateInfo*)b)->id - ((const PortStateInfo*)a)->id;
}

static void Scan(void)
{
    u8* machine = malloc(Port_StateHeaderSize());
    DIR* dir = opendir(STATES_DIR);
    struct dirent* e;

    sCount = 0;
    if (machine) {
        // The first check reads the whole program: not while someone plays.
        memset(machine, 0, Port_StateHeaderSize());
        Port_StateCheck(machine, Port_StateHeaderSize());
    }
    while (machine && dir && sCount < MAX_STATES && (e = readdir(dir)) != NULL) {
        FileHeader h;
        int id, end = 0;
        if (sscanf(e->d_name, "estado%d.mfs%n", &id, &end) != 1 || end == 0 || e->d_name[end] != 0 || id <= 0)
            continue;
        if (!ReadHeader(id, &h, machine)) {
            Port_Log("state %d: not readable", id);
            continue;
        }
        h.info.id = id;
        h.info.state = Port_StateCheck(machine, Port_StateHeaderSize()) == PORT_STATE_OK ? PORT_STATE_READY
                                                                                         : PORT_STATE_OTHER_VERSION;
        h.info.version[sizeof(h.info.version) - 1] = 0;
        sList[sCount++] = h.info;
    }
    if (dir)
        closedir(dir);
    free(machine);
    qsort(sList, sCount, sizeof(sList[0]), NewestFirst);
    Publish();
}

// ---- what was asked for -----------------------------------------------------------

static void Save(int id, bool paused)
{
    const struct PortGameStatus* s = Port_ExtrasStatus();
    const size_t size = sizeof(FileHeader) + SHOT_BYTES + Port_StateSize();
    const time_t now = time(NULL);
    const struct tm* t = localtime(&now);
    const u64 start = svcGetSystemTick();
    FileHeader h;
    u8* data;
    int i = Find(id);

    if (i < 0 && sCount == MAX_STATES) {
        Port_Log("too many states");
        return;
    }
    Finish(true);
    data = malloc(size);
    if (!data) {
        Port_Log("no memory for a state");
        return;
    }
    memset(&h, 0, sizeof(h));
    memcpy(h.magic, FILE_MAGIC, sizeof(h.magic));
    h.headerSize = sizeof(h);
    h.stateSize = Port_StateSize();
    h.info = (PortStateInfo){
        .id = id, .state = PORT_STATE_WRITING, .area = s->area,
        .energy = s->energy, .maxEnergy = s->maxEnergy, .missiles = s->missiles, .maxMissiles = s->maxMissiles,
        .powerBombs = s->powerBombs, .maxPowerBombs = s->maxPowerBombs, .hours = s->hours, .minutes = s->minutes,
        .year = t->tm_year + 1900, .month = t->tm_mon + 1, .day = t->tm_mday,
        .clockHours = t->tm_hour, .clockMinutes = t->tm_min,
    };
    snprintf(h.info.version, sizeof(h.info.version), "%s", MF_VERSION);
    if (!paused)
        TakePicture(sPicture);
    memcpy(data, &h, sizeof(h));
    memcpy(data + sizeof(h), sPicture, SHOT_BYTES);
    Port_StateSave(data + sizeof(h) + SHOT_BYTES);

    if (i < 0) {
        memmove(sList + 1, sList, sCount * sizeof(sList[0]));
        sCount++;
        i = 0;
    }
    sList[i] = h.info;
    Publish();

    sJob.data = data;
    sJob.size = size;
    sJob.id = id;
    sWriting = true;
    __dmb();
    if (sThread) {
        LightEvent_Signal(&sWake);
    } else {
        DoJob();
        Finish(false);
    }
    Port_Log("state %d taken in %.1f ms, frame %llu", id, (double)(svcGetSystemTick() - start) / CPU_TICKS_PER_MSEC,
             (unsigned long long)Port_FrameCount());
}

static void Open(int id)
{
    static u16 pixels[PORT_STATE_SHOT_W * PORT_STATE_SHOT_H];
    char path[96];
    FILE* f;
    bool ok;

    if (sWriting && sJob.id == id)
        Finish(true);
    Path(path, sizeof(path), id, "");
    f = fopen(path, "rb");
    ok = f && fseek(f, sizeof(FileHeader), SEEK_SET) == 0 && fread(pixels, SHOT_BYTES, 1, f) == 1;
    if (f)
        fclose(f);
    Port_BottomSetStateShot(ok ? pixels : NULL);
}

static bool Load(int id)
{
    const size_t size = Port_StateSize();
    const int i = Find(id);
    PortStateResult result = PORT_STATE_BAD_FILE;
    char path[96];
    u8* data;
    FILE* f;

    if (i < 0)
        return false;
    Finish(true);
    Path(path, sizeof(path), id, "");
    data = malloc(size);
    f = fopen(path, "rb");
    if (data && f && fseek(f, sizeof(FileHeader) + SHOT_BYTES, SEEK_SET) == 0)
        result = Port_StateLoad(data, fread(data, 1, size, f));
    if (f)
        fclose(f);
    free(data);
    Port_Log("state %d: %s, frame %llu", id, Port_StateResultText(result), (unsigned long long)Port_FrameCount());
    if (result != PORT_STATE_OK)
        return false;
    Port_GpuRenderer_InvalidateAll();
    Port_BottomStateLoaded();
    return true;
}

static void Delete(int id)
{
    const int i = Find(id);
    char path[96];

    if (i < 0)
        return;
    Finish(true);
    Path(path, sizeof(path), id, "");
    if (remove(path) != 0 && sList[i].state != PORT_STATE_FAILED) {
        Port_Log("state %d can't be deleted", id);
        return;
    }
    sCount--;
    memmove(sList + i, sList + i + 1, (sCount - i) * sizeof(sList[0]));
    Publish();
}

bool States_Update(bool paused)
{
    int id;

    Finish(false);
    switch (Port_BottomStateAction(&id)) {
    case PORT_STATE_ACTION_NEW:
        Save(sCount ? sList[0].id + 1 : 1, paused);
        break;
    case PORT_STATE_ACTION_OVERWRITE:
        Save(id, paused);
        break;
    case PORT_STATE_ACTION_OPEN:
        Open(id);
        break;
    case PORT_STATE_ACTION_LOAD:
        return Load(id);
    case PORT_STATE_ACTION_DELETE:
        Delete(id);
        break;
    case PORT_STATE_ACTION_NONE:
        break;
    }
    return false;
}

void States_Init(void)
{
    s32 priority = 0x30;

    mkdir(STATES_DIR, 0777);
    LightEvent_Init(&sWake, RESET_ONESHOT);
    LightEvent_Init(&sDone, RESET_ONESHOT);
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    sThread = threadCreate(WriterThread, NULL, 16 * 1024, priority + 1, -2, false);
    if (!sThread)
        Port_Log("no thread for the states");
    Scan();
}

void States_Exit(void)
{
    Finish(true);
    if (!sThread)
        return;
    sQuit = true;
    LightEvent_Signal(&sWake);
    threadJoin(sThread, U64_MAX);
    threadFree(sThread);
    sThread = NULL;
}
