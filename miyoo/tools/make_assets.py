#!/usr/bin/env python3
"""Makes VDream/interface.bin: the letters of the Inter typeface (SIL Open Font License) in three sizes, and the images.

Needs Pillow. usage: make_assets.py <folder with Inter-Medium.otf, Inter-SemiBold.otf and Inter-Bold.otf>
"""
import pathlib
import struct
import sys

from PIL import Image, ImageDraw, ImageFont

ROOT = pathlib.Path(__file__).resolve().parents[2]
CODES = [*range(0x20, 0x7F), *range(0xA0, 0x180), 0x2013, 0x2014, 0x2019, 0x2022, 0x2026, 0x2122]


def font_block(path, size):
    font = ImageFont.truetype(str(path), size)
    ascent, descent = font.getmetrics()
    glyphs, cover = [], []
    for code in CODES:
        char = chr(code)
        left, top, right, bottom = font.getbbox(char)
        w, h = max(right - left, 0), max(bottom - top, 0)
        glyphs.append(struct.pack("<HBBbbBBI", code, w, h, left, top, round(font.getlength(char)), 0, len(cover)))
        if w and h:
            picture = Image.new("L", (w, h))
            ImageDraw.Draw(picture).text((-left, -top), char, 255, font)
            cover += [round(value / 17) for value in picture.tobytes()]
    cover += [0] * (len(cover) % 2)
    bits = bytes(low | high << 4 for low, high in zip(cover[::2], cover[1::2]))
    return block(ascent + descent, len(glyphs), b"".join(glyphs) + bits)


def image_block(name, size):
    picture = Image.open(ROOT / "assets/img" / name).convert("RGBA")
    picture.thumbnail(size, Image.LANCZOS)
    return block(picture.width, picture.height, picture.tobytes())


def block(a, b, data):
    data += bytes(-len(data) % 4)
    return struct.pack("<III", 12 + len(data), a, b) + data


def main():
    fonts = pathlib.Path(sys.argv[1])
    data = font_block(fonts / "Inter-Medium.otf", 17)
    data += font_block(fonts / "Inter-SemiBold.otf", 21)
    data += font_block(fonts / "Inter-Bold.otf", 28)
    data += image_block("logo.png", (190, 45))
    data += image_block("vsmile.png", (112, 112))
    data += image_block("vsmilebaby.png", (112, 112))
    data += image_block("vdcore.png", (30, 30))
    data += image_block("vsmile.png", (30, 30))
    data += image_block("vsmilebaby.png", (30, 30))
    data += image_block("logo.png", (320, 76))
    data += image_block("fodsoft.png", (96, 60))
    data += image_block("controllers/vsmile.png", (400, 254))
    data += image_block("controllers/vsmilebaby.png", (400, 254))
    (ROOT / "miyoo/VDream/interface.bin").write_bytes(data)


main()
