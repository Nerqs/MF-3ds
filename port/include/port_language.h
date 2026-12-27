// SPDX-License-Identifier: GPL-3.0-or-later
// Metroid Fusion 3DS — language of the game's texts (port/game/language.c).
#ifndef PORT_LANGUAGE_H
#define PORT_LANGUAGE_H

enum { PORT_LANGUAGE_ENGLISH, PORT_LANGUAGE_PT_BR, PORT_LANGUAGE_COUNT };

// Once per frame, with the language chosen. Texts already on the screen stay,
// and a navigation conversation ends in the language it began in.
void Port_LanguageFrame(int language);

#endif // PORT_LANGUAGE_H
