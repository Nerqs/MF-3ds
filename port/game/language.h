// SPDX-License-Identifier: GPL-3.0-or-later
// Metroid Fusion 3DS — the game's texts in Brazilian Portuguese (port/game/language.c).
#ifndef PORT_GAME_LANGUAGE_H
#define PORT_GAME_LANGUAGE_H

#include "types.h"

// Texts, made by tools/port/gen_lang.py: where each one starts in
// gLangPtBrText, or -1 if it isn't translated.
extern const u16 gLangPtBrText[];
extern const s32 gLangPtBrM[74];
extern const s32 gLangPtBrN[222];
extern const s32 gLangPtBrI[19];
extern const s32 gLangPtBrF[25];
extern const s32 gLangPtBrG[8];

struct EndingImageTextOamData;

// The few texts that are pictures. Called after the game loads the English
// ones; they do nothing when the game is in English.
void Port_LanguageGameOver(const u8* pSpanishGfx);
void Port_LanguageEraseSram(void);
void Port_LanguageResults(void);
const struct EndingImageTextOamData* Port_LanguageEndingText(u32 text,
    const struct EndingImageTextOamData* pData, s32* pCount);
const struct EndingImageTextOamData* Port_LanguageEndingLine(u32 line,
    const struct EndingImageTextOamData* pData);

#endif // PORT_GAME_LANGUAGE_H
