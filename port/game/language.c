// SPDX-License-Identifier: GPL-3.0-or-later
// Metroid Fusion 3DS — the game's texts in Brazilian Portuguese.
//
// The game stays in English (gLanguage, also in the save file): only the
// tables of the English texts are changed to point to the translated ones,
// so it can be switched at any time. The ROM's font already has every
// Portuguese letter.
#include "types.h"
#include "gba.h"
#include "globals.h"
#include "macros.h"
#include "syscalls.h"
#include "text.h"

#include "constants/game_state.h"

#include "data/ending_data.h"
#include "data/text_data.h"

#include "language.h"
#include "ending_image.h"
#include "../include/port_language.h"

#define PORT_STATE __attribute__((section("mf_state")))

extern const void* sPointers_79c5c0[518];
extern const void* sPointers_79ce10[1572];
extern u16** sMonologueTextPointers[LANGUAGE_COUNT];
extern const u16* sFileSelectTexts_879ea6c[25];

#define MESSAGES_ENGLISH (&sPointers_79c5c0[148])
#define CONVERSATIONS_ENGLISH (&sPointers_79ce10[447])

// In save states: a conversation goes on by its place in the text, so it needs
// the same language it had.
static PORT_STATE s32 sLanguage;
// What the tables point to now.
static s32 sInTables;

static void SwapTexts(const void** ppTexts, const s32* pOffsets, s32 count, const void** ppEnglish, boolu32 translate)
{
    s32 i;

    for (i = 0; i < count; i++)
    {
        if (pOffsets[i] < 0)
            continue;

        if (translate)
        {
            ppEnglish[i] = ppTexts[i];
            ppTexts[i] = &gLangPtBrText[pOffsets[i]];
        }
        else
        {
            ppTexts[i] = ppEnglish[i];
        }
    }
}

void Port_LanguageFrame(int language)
{
    static const void* sEnglishM[ARRAY_SIZE(gLangPtBrM)];
    static const void* sEnglishN[ARRAY_SIZE(gLangPtBrN)];
    static const void* sEnglishI[ARRAY_SIZE(gLangPtBrI)];
    static const void* sEnglishF[ARRAY_SIZE(gLangPtBrF)];
    boolu32 translate;

    if (gPauseScreenFlag != 3) // navigation conversation
        sLanguage = language;

    if (sInTables == sLanguage)
        return;
    sInTables = sLanguage;

    translate = sLanguage == PORT_LANGUAGE_PT_BR;
    SwapTexts(MESSAGES_ENGLISH, gLangPtBrM, ARRAY_SIZE(gLangPtBrM), sEnglishM, translate);
    SwapTexts(CONVERSATIONS_ENGLISH, gLangPtBrN, ARRAY_SIZE(gLangPtBrN), sEnglishN, translate);
    SwapTexts((const void**)sMonologueTextPointers[LANGUAGE_ENGLISH], gLangPtBrI, ARRAY_SIZE(gLangPtBrI), sEnglishI, translate);
    SwapTexts((const void**)sFileSelectTexts_879ea6c, gLangPtBrF, ARRAY_SIZE(gLangPtBrF), sEnglishF, translate);
}

// ---- pictures: 4 bits per pixel, sheets 32 tiles wide ----

#define SHEET_W 256

static u32 GetPixel(const u8* pSheet, s32 x, s32 y)
{
    const u8 pair = pSheet[((y / 8) * 32 + x / 8) * 32 + (y % 8) * 4 + (x % 8) / 2];

    return x & 1 ? pair >> 4 : pair & 0xF;
}

static void SetPixel(u8* pSheet, s32 x, s32 y, u32 color)
{
    u8* pPair = &pSheet[((y / 8) * 32 + x / 8) * 32 + (y % 8) * 4 + (x % 8) / 2];

    *pPair = x & 1 ? (*pPair & 0x0F) | (color << 4) : (*pPair & 0xF0) | color;
}

static void FillPixels(u8* pSheet, s32 x, s32 y, s32 w, s32 h, u32 color)
{
    s32 i;
    s32 j;

    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++)
            SetPixel(pSheet, x + i, y + j, color);
}

// Copies what is not transparent.
static void CopyPixels(u8* pDst, s32 x, s32 y, const u8* pSrc, s32 srcX, s32 srcY, s32 w, s32 h)
{
    s32 i;
    s32 j;

    for (j = 0; j < h; j++)
    {
        for (i = 0; i < w; i++)
        {
            const u32 color = GetPixel(pSrc, srcX + i, srcY + j);

            if (color != 0)
                SetPixel(pDst, x + i, y + j, color);
        }
    }
}

// Draws a text with the game's font. pInk has the color of the letters' inside
// for each of the font's 16 lines.
static s32 DrawText(u8* pSheet, s32 x, s32 y, s32 text, const u8* pInk, u32 outline)
{
    const u16* pText = &gLangPtBrText[gLangPtBrG[text]];
    s32 i;
    s32 j;

    for (; *pText != 0xFF00; pText++)
    {
        const s32 width = TextGetCharacterWidth(*pText);

        for (j = 0; j < 16; j++)
        {
            for (i = 0; i < width; i++)
            {
                const u32 color = GetPixel(sCharactersGfx, (*pText % 32) * 8 + i, (*pText / 32) * 8 + j);

                if (color != 0)
                    SetPixel(pSheet, x + i, y + j, color == 2 ? pInk[j] : outline);
            }
        }
        x += width;
    }
    return x;
}

void Port_LanguageGameOver(const u8* pSpanishGfx)
{
    // "TENTAR DE NOVO ?", from the letters of "¿INTENTAR DE NUEVO ?"
    static const u8 sPieces[][3] = { // x in the Spanish sheet, width, x here
        { 62, 51, 50 }, { 119, 16, 109 }, { 144, 9, 133 }, { 179, 8, 143 }, { 170, 9, 151 }, { 179, 8, 160 }, { 192, 9, 175 },
    };
    static const u8 sInk[16] = { 1, 1, 1, 1, 0xB, 1, 1, 1, 1, 1, 1, 0xB, 0xB, 0xB, 1, 1 };
    static u8 sSpanish[0x1800];
    u8* pSheet = VRAM_BASE;
    s32 i;

    if (sInTables != PORT_LANGUAGE_PT_BR)
        return;

    LZ77UncompWram(pSpanishGfx, sSpanish);
    FillPixels(pSheet, 0, 0, SHEET_W, 48, 0);
    for (i = 0; i < ARRAY_SIZE(sPieces); i++)
        CopyPixels(pSheet, sPieces[i][2], 0, sSpanish, sPieces[i][0], 0, sPieces[i][1], 16);
    DrawText(pSheet, 55, 16, 0, sInk, 9);
    DrawText(pSheet, 55, 32, 1, sInk, 9);
}

void Port_LanguageEraseSram(void)
{
    static const u8 sInk[16] = { 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2 };
    u8* const pSheets[3] = { VRAM_BASE, VRAM_BASE + 0x10000, VRAM_BASE + 0x11000 };
    s32 i;

    if (sInTables != PORT_LANGUAGE_PT_BR)
        return;

    for (i = 0; i < ARRAY_SIZE(pSheets); i++)
    {
        const s32 question = i == 2 ? 4 : 2;

        FillPixels(pSheets[i], 0, 0, SHEET_W, 32, GetPixel(pSheets[i], 0, 0));
        DrawText(pSheets[i], i == 2 ? 0 : 16, 0, question, sInk, 3);
        DrawText(pSheets[i], i == 2 ? 0 : 16, 16, question + 1, sInk, 3);
        DrawText(pSheets[i], 200, 0, 6, sInk, 3);
        DrawText(pSheets[i], 200, 16, 7, sInk, 3);
    }
}

// ---- results, after the ending ----

#define RESULTS_LETTERS 14

struct Letter {
    char letter;
    u8 left;  // first column with something
    u8 width;
    u16 tile;
};

static const struct Letter* GetLetter(char letter)
{
    static const struct Letter sLetters[] = {
        { 'A', 0, 11, 0x100 }, { 'C', 0, 10, 0x104 }, { 'D', 0, 10, 0x106 }, { 'E', 0, 10, 0x108 }, { 'G', 0, 10, 0x10C },
        { 'I', 3, 4, 0x110 }, { 'J', 1, 9, 0x112 }, { 'L', 1, 9, 0x114 }, { 'M', 0, 11, 0x116 }, { 'N', 0, 11, 0x118 },
        { 'O', 0, 10, 0x11A }, { 'P', 0, 10, 0x11C }, { 'S', 0, 10, 0x140 }, { 'T', 0, 10, 0x142 }, { 'X', 0, 11, 0x148 },
    };
    s32 i;

    for (i = 0; i < ARRAY_SIZE(sLetters); i++)
    {
        if (sLetters[i].letter == letter)
            return &sLetters[i];
    }
    return NULL;
}

// The three lines typed letter by letter; the game then shows each one again
// as a single object, which here is the same letters together.
static const char* const sResultsLines[3] = { "TEMPO DE JOGO", "TAXA DE COLETA", "DE ITENS" };
static const s16 sResultsY[3] = { 40, 92, 108 };
static struct EndingImageTextOamData sResultsLetters[3][RESULTS_LETTERS];
static u16 sResultsLetterOam[3][RESULTS_LETTERS][4];
static s32 sResultsCount[3];
static struct EndingImageTextOamData sResultsWhole[4];
static u16 sResultsWholeOam[4][1 + RESULTS_LETTERS * 3];

static void SetPart(u16* pPart, s32 x, s32 y, u32 shape, u32 size, u32 tile)
{
    pPart[0] = (y & 0xFF) | (shape << 14);
    pPart[1] = (x & 0x1FF) | (size << 14);
    pPart[2] = tile;
}

static void SetObject(struct EndingImageTextOamData* pData, u32 active, u32 delay, u32 y, const u16* pOam)
{
    pData->unk_0 = active;
    pData->spawnDelay = delay;
    pData->unk_2 = 0;
    pData->xPosition = 120;
    pData->yPosition = y;
    pData->pOam = pOam;
}

static void ResultsMakeLine(s32 line)
{
    const char* pText;
    s32 count = 0;
    s32 x = 0;

    for (pText = sResultsLines[line]; *pText != '\0'; pText++)
        x += *pText == ' ' ? 5 : GetLetter(*pText)->width - 1;
    x = -(x / 2);

    for (pText = sResultsLines[line]; *pText != '\0'; pText++)
    {
        const struct Letter* pLetter;

        if (*pText == ' ')
        {
            x += 5;
            continue;
        }
        pLetter = GetLetter(*pText);
        sResultsLetterOam[line][count][0] = 1;
        SetPart(&sResultsLetterOam[line][count][1], x - pLetter->left, -16, 0, 1, pLetter->tile);
        SetPart(&sResultsWholeOam[line][1 + count * 3], x - pLetter->left, -16, 0, 1, pLetter->tile);
        SetObject(&sResultsLetters[line][count], 1, 1 + count * 4, sResultsY[line], sResultsLetterOam[line][count]);
        x += pLetter->width - 1;
        count++;
    }
    sResultsCount[line] = count;
    sResultsWholeOam[line][0] = count;
    SetObject(&sResultsWhole[line], 2, 0, sResultsY[line], sResultsWholeOam[line]);
}

// "Até a próxima missão." in place of the English farewell, from the letters
// of the Italian and Spanish ones.
static void ResultsDrawFarewell(void)
{
    static const struct {
        u8 italian;
        u8 srcX;
        u8 width;
        u8 height;
        u8 x;
    } sPieces[] = {
        { TRUE, 0, 11, 15, 0 },     // A
        { FALSE, 25, 7, 16, 10 },   // t
        { TRUE, 141, 8, 15, 17 },   // e
        { FALSE, 74, 7, 4, 18 },    // its accent, from the o
        { FALSE, 32, 9, 16, 31 },   // a
        { FALSE, 57, 54, 16, 45 },  // próxima
        { TRUE, 92, 30, 15, 104 },  // miss
        { FALSE, 32, 9, 16, 133 },  // a
        { TRUE, 125, 8, 15, 141 },  // o
        { FALSE, 152, 5, 16, 149 }, // .
    };
    static const u8 sTilde[4][9] = {
        { 0, 0, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0 },
        { 0, 0xF, 0xE, 0xD, 0xE, 0xF, 0xD, 0xE, 0xF },
        { 0, 0xF, 0xD, 0xF, 0xE, 0xD, 0xE, 0xF, 0 },
        { 0, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0, 0 },
    };
    static u8 sItalian[0x3800];
    static u8 sSpanish[0x3800];
    u8* pSheet = VRAM_OBJ;
    s32 i;
    s32 j;

    LZ77UncompWram(sResultsScreenItalianTextGfx, sItalian);
    LZ77UncompWram(sResultsScreenSpanishTextGfx, sSpanish);
    FillPixels(pSheet, 0, 96, 160, 16, 0);
    for (i = 0; i < ARRAY_SIZE(sPieces); i++)
    {
        // The Italian line is one pixel higher.
        if (sPieces[i].italian)
            CopyPixels(pSheet, sPieces[i].x, 97, sItalian, sPieces[i].srcX, 96, sPieces[i].width, sPieces[i].height);
        else
            CopyPixels(pSheet, sPieces[i].x, 96, sSpanish, sPieces[i].srcX, 96, sPieces[i].width, sPieces[i].height);
    }
    for (j = 0; j < 4; j++)
        for (i = 0; i < 9; i++)
            if (sTilde[j][i] != 0)
                SetPixel(pSheet, 133 + i, 97 + j, sTilde[j][i]);
}

void Port_LanguageResults(void)
{
    s32 i;

    if (sInTables != PORT_LANGUAGE_PT_BR)
        return;

    for (i = 0; i < 3; i++)
        ResultsMakeLine(i);

    ResultsDrawFarewell();
    sResultsWholeOam[3][0] = 5;
    for (i = 0; i < 5; i++)
        SetPart(&sResultsWholeOam[3][1 + i * 3], -78 + i * 32, -15, 1, 2, 0x180 + i * 4);
    SetObject(&sResultsWhole[3], 2, 0, 158, sResultsWholeOam[3]);
}

const struct EndingImageTextOamData* Port_LanguageEndingText(u32 text, const struct EndingImageTextOamData* pData, s32* pCount)
{
    if (sInTables != PORT_LANGUAGE_PT_BR || text >= 3)
        return pData;
    *pCount = sResultsCount[text];
    return sResultsLetters[text];
}

const struct EndingImageTextOamData* Port_LanguageEndingLine(u32 line, const struct EndingImageTextOamData* pData)
{
    // Lines 1 and 4 are the numbers.
    static const s8 sWhole[6] = { 0, -1, 1, 2, -1, 3 };

    if (sInTables != PORT_LANGUAGE_PT_BR || line >= ARRAY_SIZE(sWhole) || sWhole[line] < 0)
        return pData;
    return &sResultsWhole[sWhole[line]];
}
