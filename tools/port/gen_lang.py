#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Metroid Fusion 3DS - turns port/lang/pt-br.txt into port/game/lang_pt_br.c.

Run it after changing the text file:  python3 tools/port/gen_lang.py
Lines are broken, centered and split into pages by the width of the game's own
letters. It stops if a text doesn't fit where the game shows it.

Texts are named by table and number, as the game indexes them:
  M  messages and place names (sMessageTextPointers, then sLocationTextPointers)
  N  navigation conversations; 112 is the ending's; 114 and up, the objectives
  I  Samus's monologues (0-7) and the captions of the opening (8-18)
  F  file select
  G  texts the original has as pictures (port/game/language.c)
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "port/lang/pt-br.txt"
OUTPUT = ROOT / "port/game/lang_pt_br.c"

NEXT_ARROW, NEW_PAGE, NEW_LINE, END, REPEAT_FROM = 0xFC00, 0xFD00, 0xFE00, 0xFF00, 0xFB00
SPACE = 0x40
WIDTH = 224
TABLES = {"M": 74, "N": 222, "I": 19, "F": 25, "G": 8}
BUTTONS = {"R": [0x30E, 0x30F], "B": [0x30A, 0x30B], "BAIXO": [0x302, 0x303]}
# Widest line of the original for each file select text, in any language.
FILE_WIDTH = {0: 130, 1: 78, 24: 119}


def widths():
    text = (ROOT / "src/data/menus/pause_debug.c").read_text()
    body = text.split("sCharacterWidths[] = {", 1)[1].split("}", 1)[0]
    return [int(n) for n in re.findall(r"\d+", body)]


WIDTHS = widths()


def letter(ch):
    c = ord(ch)
    if ch == "?":
        return 0x41F
    if ch == "“":
        return 0x311
    if ch == "”":
        return 0x42
    if 0x20 <= c < 0x40:
        return c + 0x20
    if 0x41 <= c <= 0x5A:
        return c + 0x40
    if 0x61 <= c <= 0x7A:
        return c + 0x60
    if 0xC0 <= c <= 0xDF:
        return 0x380 + c - 0xC0
    if 0xE0 <= c <= 0xFF:
        return 0x3C0 + c - 0xE0
    raise ValueError(f"letter {ch!r} is not in the game's font")


def encode(text):
    """The text's codes, with None where a line may break and "|" for a new page."""
    out = []
    color = False
    i = 0
    while i < len(text):
        ch = text[i]
        if ch == "{":
            end = re.match(r"\{(?:([0-7]):|([0-9a-f]{3,4})\}|([A-Z]+)\})", text[i:])
            if not end:
                raise ValueError(f"bad code: {text[i:i + 12]}")
            if end[1]:
                out.append(0x8100 | int(end[1]))
                color = True
            elif end[2]:
                out.append(int(end[2], 16))
            else:
                out += BUTTONS[end[3]]
            i += end.end()
            continue
        if ch == "}" and color:
            out.append(0x8100)
            color = False
        elif ch in " \n":
            out.append(None)
        elif ch == "|":
            out.append("|")
        elif ch == "~":
            out.append(SPACE)
        else:
            out.append(letter(ch))
        i += 1
    if color:
        raise ValueError("color not closed")
    return out


def width(codes):
    return sum(WIDTHS[c] for c in codes if c < 0x8000)


def pages(codes):
    """Splits at "|" and at {fb00}; gives (codes, what ended the page)."""
    page = []
    for c in codes:
        if c in ("|", REPEAT_FROM):
            yield page, c
            page = []
        else:
            page.append(c)
    yield page, None


def wrap(codes, limit):
    words, word = [], []
    for c in codes + [None]:
        if c is None:
            if word:
                words.append(word)
            word = []
        else:
            word.append(c)
    lines = []
    for w in words:
        if width(w) > limit:
            raise ValueError("a word is wider than the line")
        if lines and width(lines[-1]) + WIDTHS[SPACE] + width(w) <= limit:
            lines[-1] += [SPACE] + w
        else:
            lines.append(list(w))
    return lines


def balanced(codes):
    """Lines for two-line pages, narrower if that avoids a page with a lone word."""
    lines = wrap(codes, WIDTH)
    pages_needed = (len(lines) + 1) // 2
    if len(lines) < 3:
        return lines
    for limit in range(WIDTH, 140, -4):
        try:
            tried = wrap(codes, limit)
        except ValueError:
            break
        if (len(tried) + 1) // 2 > pages_needed:
            break
        if len(tried) % 2 == 0 or width(tried[-1]) >= 90:
            return tried
    return lines


def flowing(text, per_page, arrow):
    out = []
    for page, end in pages(encode(text)):
        lines = balanced(page) if per_page == 2 else wrap(page, WIDTH)
        if per_page > 2 and len(lines) > per_page:
            raise ValueError(f"{len(lines) - per_page} lines too many in a page")
        extra = []
        # {fc00} at the end of a page: the opening changes its picture there.
        if lines and lines[-1][-1] == NEXT_ARROW:
            extra = [lines[-1].pop()]
        for i, line in enumerate(lines):
            if i:
                if i % per_page == 0:
                    out += [NEXT_ARROW] * arrow + [NEW_PAGE]
                else:
                    out.append(NEW_LINE)
            out += line
        out += [NEXT_ARROW] * arrow + extra
        if end == "|":
            out.append(NEW_PAGE)
        elif end is not None:
            out.append(end)
    return out + [END]


def fixed(text, limit, center):
    out = []
    for i, line in enumerate(text.split("\n")):
        codes = [SPACE if c is None else c for c in encode(line)]
        w = width(codes)
        if w > limit:
            raise ValueError(f"line {w} wide, {limit} at most: {line}")
        if i:
            out.append(NEW_LINE)
        # A line with its own positions ({83xx}: Yes and No) keeps them.
        if center and codes and not any(c >> 8 == 0x83 for c in codes) and w < limit - 1:
            out.append(0x8000 | (limit - w) // 2)
        out += codes
    return out + [END]


def build(name, number, text):
    if name == "M":
        lines = 1 if number >= 48 else 2
        if text.count("\n") + 1 != lines and not (lines == 2 and text.count("\n") == 0):
            raise ValueError("wrong number of lines")
        if lines == 2 and "\n" not in text:
            text += "\n"
        return fixed(text, WIDTH, True)
    if name == "G":
        return fixed(text, 192, False)
    if name == "F":
        return fixed(text, FILE_WIDTH.get(number, 138), False)
    if name == "I":
        return flowing(text, 9 if number < 8 else 2, 1)
    if number == 112:
        return flowing(text, 2, 1)
    if number >= 114:
        codes = flowing(text, 2, 0)
        if NEW_PAGE in codes:
            raise ValueError("an objective has two lines")
        if NEW_LINE not in codes:
            codes.insert(-1, NEW_LINE)
        return codes
    return flowing(text, 2, 0)


def read():
    texts, key = {}, None
    for line in SOURCE.read_text(encoding="utf-8").split("\n"):
        head = re.fullmatch(r"## ([MNIFG])(\d+)", line)
        if head:
            key = (head[1], int(head[2]))
            if key in texts or key[1] >= TABLES[key[0]]:
                raise ValueError(f"{line}: repeated or out of the table")
            texts[key] = []
        elif line.startswith("#"):
            key = None
        elif key:
            texts[key].append(line)
    out = {}
    for key, lines in texts.items():
        # The blank line before a comment is not part of the text.
        text = "\n".join(lines)
        out[key] = text.rstrip("\n")
    return out


def main():
    texts = read()
    pool, offsets, seen, bad = [], {}, {}, 0
    for key, text in texts.items():
        same = re.fullmatch(r"= ([MNIFG])(\d+)", text)
        if same:
            offsets[key] = offsets[(same[1], int(same[2]))]
            continue
        try:
            codes = tuple(build(*key, text))
        except (ValueError, IndexError) as e:
            print(f"{key[0]}{key[1]}: {e}", file=sys.stderr)
            bad += 1
            continue
        if codes not in seen:
            seen[codes] = len(pool)
            pool += codes
        offsets[key] = seen[codes]
    if bad:
        return 1
    for name, count in TABLES.items():
        missing = [i for i in range(count) if (name, i) not in offsets]
        if missing:
            print(f"not translated, stays in English: {name} {missing}")
    out = ["// SPDX-License-Identifier: GPL-3.0-or-later",
           "// Made by tools/port/gen_lang.py from port/lang/pt-br.txt: change that file, not this one.",
           '#include "types.h"', '#include "language.h"', "", "const u16 gLangPtBrText[] = {"]
    out += ["    " + " ".join(f"0x{c:X}," for c in pool[i:i + 20]) for i in range(0, len(pool), 20)]
    out.append("};")
    for name, count in TABLES.items():
        out += ["", f"const s32 gLangPtBr{name}[{count}] = {{"]
        numbers = [offsets.get((name, i), -1) for i in range(count)]
        out += ["    " + " ".join(f"{n}," for n in numbers[i:i + 12]) for i in range(0, count, 12)]
        out.append("};")
    OUTPUT.write_text("\n".join(out) + "\n")
    print(f"{len(texts)} texts, {len(pool) * 2} bytes")
    return 0


if __name__ == "__main__":
    sys.exit(main())
