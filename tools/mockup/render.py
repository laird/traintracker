#!/usr/bin/env python3
"""Mockups of the round (160x160) screens, using TFT_eSPI's real fonts and the
same layout numbers as src/display.cpp. Needs Pillow and qrcode, and a
PlatformIO build first (for the TFT_eSPI sources):

    pio run -e c3round && python3 tools/mockup/render.py docs/round-screens.png
"""
import math
import pathlib
import sys

import qrcode
from PIL import Image, ImageDraw

sys.path.insert(0, str(pathlib.Path(__file__).parent))
from tftfonts import TftFonts  # noqa: E402

ROOT = pathlib.Path(__file__).resolve().parents[2]
FONTS = TftFonts(ROOT / ".pio/libdeps/c3round/TFT_eSPI/Fonts")
W = H = 160

# Same stops as lib/traincore/urgency.cpp.
STOPS = [(-0.70, (200, 0, 0)), (-0.50, (255, 60, 0)), (-0.25, (255, 200, 0)), (0, (0, 210, 70)),
         (0.5, (0, 180, 170)), (1.2, (0, 100, 230)), (2.5, (60, 40, 150))]


def rgb565(c):  # what the panel can actually show
    r, g, b = c
    return (r & 0xF8 | r >> 5, g & 0xFC | g >> 6, b & 0xF8 | b >> 5)


def urgency(m, ideal=10):
    x = (m - ideal) / ideal
    if x <= STOPS[0][0]:
        return STOPS[0][1]
    for (a, ca), (b, cb) in zip(STOPS, STOPS[1:]):
        if x <= b:
            t = (x - a) / (b - a)
            return tuple(int(p + (q - p) * t + 0.5) for p, q in zip(ca, cb))
    return STOPS[-1][1]


def text_on(c):
    return (0, 0, 0) if (299 * c[0] + 587 * c[1] + 114 * c[2]) / 1000 > 140 else (255, 255, 255)


def short_msg(m, i=10):
    return "Run!" if m < i * .5 else "Hurry!" if m < i - 1.5 else "Leave now" if m <= i + 1.5 else \
        "Get ready" if m <= i + 5 else "Relax"


def half_width(y):
    dy = abs(y - H / 2)
    return 0 if dy >= 80 else int(math.sqrt(80 * 80 - dy * dy))


def width_for(y, h):
    return 2 * min(half_width(y - h // 2), half_width(y + h // 2)) - 2


def draw_fit(img, s, x, y, font, max_w, color):
    if font != 2 and FONTS.width(s, font) > max_w:
        font = 2
    while len(s) > 2 and FONTS.width(s, font) > max_w:
        s = s[:-3] + ".."
    FONTS.draw(img, s, x, y, font, color, "MC")


def board(minutes, clock, dep, term, live=True):
    bg = rgb565(urgency(minutes))
    fg = text_on(urgency(minutes))
    img = Image.new("RGB", (W, H), bg)
    d = ImageDraw.Draw(img)
    FONTS.draw(img, clock, 85, 22, 2, fg, "MC")
    mx = 85 - FONTS.width(clock, 2) // 2 - 8
    if live:
        d.ellipse((mx - 3, 20, mx + 3, 26), fill=fg)
    else:
        d.ellipse((mx - 3, 20, mx + 3, 26), outline=fg)
    whole = int(minutes)
    num = str(whole) if whole < 100 else f"{whole // 60}:{whole % 60:02d}"
    FONTS.draw(img, num, 80, 66, 8 if whole < 100 else 7, fg, "MC")
    draw_fit(img, short_msg(minutes), 80, 118, 4, width_for(118, 22), fg)
    draw_fit(img, f"{dep} {term}", 80, 138, 2, width_for(138, 14), fg)
    return img


def qr_screen(text, caption):
    img = Image.new("RGB", (W, H), (255, 255, 255))
    d = ImageDraw.Draw(img)
    q = qrcode.QRCode(error_correction=qrcode.constants.ERROR_CORRECT_L, border=0)
    q.add_data(text)
    q.make(fit=True)
    m = q.get_matrix()
    n = len(m)
    box_x, box_y, max_size = W // 2 - 54, H // 2 - 58, 108
    scale = max(1, max_size // (n + 2))
    size = (n + 2) * scale
    x0 = box_x + (max_size - size) // 2 + scale
    y0 = box_y + (max_size - size) // 2 + scale
    for y in range(n):
        for x in range(n):
            if m[y][x]:
                d.rectangle((x0 + x * scale, y0 + y * scale, x0 + x * scale + scale - 1, y0 + y * scale + scale - 1),
                            fill=(0, 0, 0))
    draw_fit(img, caption, 80, H - 24, 2, width_for(H - 24, 14), (0, 0, 0))
    return img


def round_mask(img, scale, bezel=(28, 28, 30)):
    big = img.resize((W * scale, H * scale), Image.NEAREST)
    out = Image.new("RGB", big.size, bezel)
    mask = Image.new("L", big.size, 0)
    ImageDraw.Draw(mask).ellipse((0, 0, big.size[0] - 1, big.size[1] - 1), fill=255)
    out.paste(big, (0, 0), mask)
    return out


def main(out_path):
    screens = [
        board(4.5, "9:17", "9:22", "GCT"),
        board(10.2, "9:11", "9:22", "GCT"),
        board(13, "9:09", "9:22", "GCT"),
        board(27, "9:26", "9:53", "GCT", live=False),
        qr_screen("WIFI:T:WPA;S:TrainTracker-1A2B;P:train1a2b;;", "Scan to set up"),
        qr_screen("http://192.168.4.1/", "Open page"),
    ]
    scale, pad = 2, 20
    sheet = Image.new("RGB", (pad + len(screens) * (W * scale + pad), H * scale + 2 * pad), (40, 40, 44))
    for i, s in enumerate(screens):
        sheet.paste(round_mask(s, scale, (40, 40, 44)), (pad + i * (W * scale + pad), pad))
    sheet.save(out_path)
    print("wrote", out_path)


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "round-screens.png")
