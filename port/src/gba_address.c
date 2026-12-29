// SPDX-License-Identifier: GPL-3.0-or-later
// DMAs to GBA addresses written as plain numbers in the game's code.
//
// Samus' death copies her hair to 0x06010900 (SamusUpdateGraphics, SPOSE_DYING).
// Natively nothing is there: the game crashed each time she died.
//
// It is mended here, between the game and port/src/dma.c, because save states
// have pointers into the game's code: changing that code would leave every state
// saved before the fix unusable (platform/3ds/tools/state_id.py). The linker sends
// the calls to Port_DmaSet through here (--wrap).
#include "port.h"

void __real_Port_DmaSet(unsigned int channel, const void* src, void* dst, unsigned int control);
void __wrap_Port_DmaSet(unsigned int channel, const void* src, void* dst, unsigned int control);

// The emulated memory at a GBA address, or the pointer itself if it isn't one. No
// native pointer is this low: on the 3DS the program ends well before 0x02000000
// and its heap begins at 0x08000000.
static void* Native(const void* ptr)
{
    static const struct {
        uintptr_t base;
        size_t size;
        unsigned char* memory;
    } regions[] = {
        { 0x02000000, sizeof(gPortEwram), gPortEwram },   { 0x03000000, sizeof(gPortIwram), gPortIwram },
        { 0x05000000, sizeof(gPortPalram), gPortPalram }, { 0x06000000, sizeof(gPortVram), gPortVram },
        { 0x07000000, sizeof(gPortOam), gPortOam },
    };
    const uintptr_t address = (uintptr_t)ptr;

    if (address >= 0x02000000 && address < 0x08000000) {
        for (size_t i = 0; i < sizeof(regions) / sizeof(regions[0]); i++) {
            if (address - regions[i].base < regions[i].size)
                return regions[i].memory + (address - regions[i].base);
        }
    }
    return (void*)ptr;
}

void __wrap_Port_DmaSet(unsigned int channel, const void* src, void* dst, unsigned int control)
{
    __real_Port_DmaSet(channel, Native(src), Native(dst), control);
}
