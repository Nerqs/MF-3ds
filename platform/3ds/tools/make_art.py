#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Draws the HOME Menu icon (48x48) and banner (256x128): plain letters only.

Nothing in them comes from the game. Needs Pillow and the Inter font (--font).
Usage: make_art.py [--short MF] [--name "Metroid Fusion"] [--color RRGGBB] [--font FILE] [--out DIR]
"""
import argparse
import os

from PIL import Image, ImageDraw, ImageFont

SCALE = 8


def letters(size, text, points, limit, font, fill, edge, stroke, back):
    """The text in the middle of a picture of this size, at most limit pixels wide."""
    image = Image.new("RGBA", (size[0] * SCALE, size[1] * SCALE), back)
    draw = ImageDraw.Draw(image)
    while True:
        face = ImageFont.truetype(font, int(points * SCALE))
        box = draw.multiline_textbbox((0, 0), text, face, align="center", stroke_width=stroke * SCALE)
        if box[2] - box[0] <= limit * SCALE:
            break
        points -= 0.5
    at = ((image.width - box[0] - box[2]) / 2, (image.height - box[1] - box[3]) / 2)
    draw.multiline_text(at, text, fill, face, align="center", stroke_width=stroke * SCALE, stroke_fill=edge)
    return image.convert("RGBa").resize(size, Image.BOX).convert("RGBA")


if __name__ == "__main__":
    here = os.path.dirname(os.path.abspath(__file__))
    parser = argparse.ArgumentParser()
    parser.add_argument("--short", default="MF")
    parser.add_argument("--name", default="Metroid Fusion")
    parser.add_argument("--color", default="1c3a9c")
    parser.add_argument("--font", default="/usr/share/fonts/opentype/inter/Inter-ExtraBold.otf")
    parser.add_argument("--out", default=os.path.join(here, "..", "res"))
    args = parser.parse_args()
    white, color = "#ffffff", "#" + args.color
    letters((48, 48), args.short, 30, 40, args.font, white, color, 0, color).convert("RGB").save(
        os.path.join(args.out, "icon.png"))
    letters((256, 128), args.name.replace(" ", "\n"), 46, 236, args.font, white, color, 4, (0, 0, 0, 0)).save(
        os.path.join(args.out, "banner.png"))
