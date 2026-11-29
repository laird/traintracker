#!/usr/bin/env python3
"""Build each city's font pack: the fonts the round screen draws with.

    python3 tools/gen_fonts.py            # writes build/timetables/fnt-*.ttd + updates index.json

The transit systems' own typefaces (Helvetica for the MTA and MBTA, Johnston
for TfL) can't be redistributed, so each city gets a free look-alike from
fonts/ (see fonts/README.md):

    fnt-us  New York, Boston  TeX Gyre Heros (a Helvetica clone, GUST Font License)
    fnt-uk  London            Railway, Greg Fleming's Johnston revival (SIL OFL 1.1)

A pack holds three anti-aliased bitmap fonts in TFT_eSPI's "smooth font"
(.vlw) format, rendered with FreeType at the sizes the screen uses:

    0  rim     the text around the edge (~11 px capitals)
    1  text    "Go now", "5 min delay" (~19 px capitals)
    2  digits  the countdown, 0-9 and ':' (~68 px tall)

File layout (all integers little-endian):
    "TTFP"  u32 format (1)  u32 version  u32 count (3)
    count x (u32 offset, u32 length)   offsets from the start of the file
    then the .vlw fonts (their own integers are big-endian, as TFT_eSPI reads them).
Trackers download the pack with their city's timetables and keep it in flash
(lib/traincore/timetable_sync.cpp, fontpack.cpp).
"""
import json
import pathlib
import struct
import sys

from PIL import Image, ImageDraw, ImageFont

ROOT = pathlib.Path(__file__).resolve().parents[1]
FONTS = ROOT / "fonts"
OUT = ROOT / "build" / "timetables"

# Bump when the packs' look changes (sizes, fonts, characters): trackers
# download a pack again only when its version goes up.
VERSION = 1

TEXT_CHARS = [c for c in range(0x20, 0x7F)] + [c for c in range(0xA0, 0x100)] + [0x2013, 0x2019]
DIGIT_CHARS = [ord(c) for c in " 0123456789:+-"]

PACKS = {
    "fnt-us": dict(name="US transit (TeX Gyre Heros)",
                   rim=("texgyreheros-regular.otf", 15),
                   text=("texgyreheros-bold.otf", 26),
                   digits=("texgyreheros-bold.otf", 88)),
    "fnt-uk": dict(name="London (Railway)",
                   rim=("railway.ttf", 14),
                   text=("railway.ttf", 26),
                   digits=("railway.ttf", 84)),
}


def vlw(path, size, chars):
    """One TFT_eSPI smooth font: header, glyph metrics, 8-bit alpha bitmaps."""
    font = ImageFont.truetype(str(path), size)
    # Metrics normalized so capitals and digits sit centered in the line box:
    # the screen centers text by its box (TFT_eSPI's MC_DATUM), and every
    # city's font then lands at the same place whatever its own metrics.
    cap = -font.getbbox("H0", anchor="ls")[1]
    pad = max(2, size // 6)
    ascent, descent = cap + pad, pad
    glyphs = []
    for cp in chars:
        ch = chr(cp)
        if cp != 0x20 and not font.getmask(ch).getbbox():
            continue  # not in this font
        adv = round(font.getlength(ch))
        x0, y0, x1, y1 = font.getbbox(ch, anchor="ls")
        w, h = max(0, x1 - x0), max(0, y1 - y0)
        img = Image.new("L", (max(w, 1), max(h, 1)), 0)
        if w and h:
            ImageDraw.Draw(img).text((-x0, -y0), ch, font=font, fill=255, anchor="ls")
        glyphs.append((cp, h, w, adv, -y0, x0, img.tobytes() if w and h else b""))
    out = bytearray(struct.pack(">6i", len(glyphs), 11, size, 0, ascent, descent))
    for cp, h, w, adv, dy, dx, _ in glyphs:
        if w > 255 or h > 255 or adv > 255:
            sys.exit(f"{path.name} {size}: glyph {cp:#x} too big for the format")
        out += struct.pack(">7i", cp, h, w, adv, dy, dx, 0)
    for g in glyphs:
        out += g[6]
    name = path.stem.encode()
    out += bytes([len(name)]) + name + b"\0" + bytes([len(name)]) + name + b"\0" + b"\1"
    return bytes(out)


def pack(cfg):
    fonts = [vlw(FONTS / cfg["rim"][0], cfg["rim"][1], TEXT_CHARS),
             vlw(FONTS / cfg["text"][0], cfg["text"][1], TEXT_CHARS),
             vlw(FONTS / cfg["digits"][0], cfg["digits"][1], DIGIT_CHARS)]
    head = struct.pack("<4s3I", b"TTFP", 1, VERSION, len(fonts))
    at = len(head) + 8 * len(fonts)
    table = b""
    for f in fonts:
        table += struct.pack("<2I", at, len(f))
        at += len(f)
    return head + table + b"".join(fonts)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    index_path = OUT / "index.json"
    index = json.loads(index_path.read_text()) if index_path.exists() else {}
    for key, cfg in PACKS.items():
        data = pack(cfg)
        (OUT / f"{key}.ttd").write_bytes(data)
        index[key] = {"version": VERSION, "size": len(data), "name": cfg["name"], "kind": "font"}
        print(f"{key}: {len(data) // 1024} KB ({cfg['name']})")
    index_path.write_text(json.dumps(index, indent=1, sort_keys=True))


if __name__ == "__main__":
    main()
