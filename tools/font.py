#!/usr/bin/env python3
"""Create firmware/font.h: DejaVu Sans Condensed Bold in four sizes with 4 grey levels, plus a few icons.

nix develop .#font -c python3 tools/font.py
"""
import os
import pathlib

from PIL import Image, ImageDraw, ImageFont

ICONS = "\1\2\6"
TEXT = "".join(map(chr, range(32, 127)))
# name, pixel size, characters
FONTS = [("tiny", 16, "\1\2\4\5\6\7" + TEXT), ("small", 24, TEXT), ("medium", 40, "0123456789.-"), ("large", 48, "0123456789.-")]
SPECIAL = {"\4": "\u2039", "\5": "\u203a", "\7": "\u00b0"}
SCALE = 8


def icon(char, height):
    """Icons are drawn on a 12 x 12 grid."""
    image = Image.new("L", (13 * SCALE, height * SCALE))
    draw = ImageDraw.Draw(image)
    top = (height - 12) / 2

    def at(*points):
        return [(x * SCALE, (y + top) * SCALE) for x, y in points]
    pen = round(1.5 * SCALE)
    if char == "\1":  # lightning bolt
        draw.polygon(at((7, 0), (2, 7), (5.4, 7), (4.6, 12), (10, 4.8), (6.4, 4.8)), 255)
    elif char == "\2":  # USB
        for line in (((6, 11), (6, 1)), ((6, 9), (3, 7), (3, 5)), ((6, 7), (9, 5.5), (9, 3.5))):
            draw.line(at(*line), 255, pen, "curve")
        draw.polygon(at((6, 0), (4, 3), (8, 3)), 255)
        draw.ellipse(at((4.7, 9.5), (7.3, 12)), 255)
    else:  # press: a ring
        draw.ellipse(at((2.5, 3), (8.5, 9)), outline=255, width=pen)
    return image.resize((13, height), Image.Resampling.BOX)


def glyph(font, char, top, height):
    if char in ICONS:
        return icon(char, height)
    char = SPECIAL.get(char, char)
    image = Image.new("L", (max(1, round(font.getlength(char))), height))
    ImageDraw.Draw(image).text((0, -top), char, 255, font)
    return image


def main():
    out = ["/* Created by tools/font.py from DejaVu Sans Condensed Bold. 2 bits per pixel, rows without padding. */",
           "#pragma once", '#include "lcd.h"', ""]
    for name, size, chars in FONTS:
        font = ImageFont.truetype(os.environ["FONT"], size)
        _, top, _, bottom = font.getbbox("0" if len(chars) < 20 else "|gÅ"[:2] + "0")
        widths, offsets, data = [], [], []
        for char in chars:
            image = glyph(font, char, top, bottom - top)
            levels = [round(p * 3 / 255) for p in image.tobytes()]
            levels += [0] * (-len(levels) % 4)
            widths.append(image.width)
            offsets.append(len(data))
            data += [a << 6 | b << 4 | c << 2 | d for a, b, c, d in zip(*[iter(levels)] * 4, strict=True)]
        text = "".join(f"\\{ord(c):o}\"\"" if c < " " else "\\" + c if c in '"\\' else c for c in chars)
        out.append(f"static const uint8_t {name}_width[] = {{ {', '.join(map(str, widths))} }};")
        out.append(f"static const uint16_t {name}_offset[] = {{ {', '.join(map(str, offsets))} }};")
        out.append(f"static const uint8_t {name}_data[] = {{")
        out += ["\t" + ",".join(map(str, data[i:i + 32])) + "," for i in range(0, len(data), 32)]
        out += ["};", f"static const struct font {name} = {{ {bottom - top}, \"{text}\", {name}_width, {name}_offset, {name}_data }};", ""]
        print(f"{name}: {bottom - top} px high, {len(data)} bytes, digit {widths[chars.index('0')]} px wide")
    path = pathlib.Path(__file__).resolve().parent.parent / "firmware/font.h"
    path.write_text("\n".join(out))


if __name__ == "__main__":
    main()
