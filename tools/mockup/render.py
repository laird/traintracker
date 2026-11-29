#!/usr/bin/env python3
"""Mockups of the round (160x160) screens, using TFT_eSPI's real fonts and the
same layout numbers as src/display.cpp. Needs Pillow and qrcode, and a
PlatformIO build first (for the TFT_eSPI sources):

    pio run -e c3round && python3 tools/mockup/render.py docs [logo-160px.png]
"""
import math
import pathlib
import sys

import qrcode
from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, str(pathlib.Path(__file__).parent))
from tftfonts import TftFonts  # noqa: E402

ROOT = pathlib.Path(__file__).resolve().parents[2]
FONTS = TftFonts(ROOT / ".pio/libdeps/c3round/TFT_eSPI/Fonts")
W = H = 160
RED, GREEN = 10, 15  # default bands


# ---- same color rules as lib/traincore/urgency.cpp
def urgency(m):
    if m <= RED:
        return (210, 20, 20)
    if m <= GREEN:
        return (0, 190, 70)
    t = min(1, (m - GREEN - 1) / 30)
    a, b = (20, 110, 235), (40, 40, 150)
    return tuple(int(p + (q - p) * t + .5) for p, q in zip(a, b))


def rgb565(c):  # what the panel can actually show
    r, g, b = c
    return (r & 0xF8 | r >> 5, g & 0xFC | g >> 6, b & 0xF8 | b >> 5)


def text_on(c):
    return (0, 0, 0) if (299 * c[0] + 587 * c[1] + 114 * c[2]) / 1000 > 150 else (255, 255, 255)


def short_msg(m):
    return "Run!" if m <= RED else "Leave now" if m <= GREEN else "Get ready" if m <= GREEN + 5 else "Relax"


# ---- same geometry helpers as src/display.cpp
def half_width(y):
    dy = abs(y - H / 2)
    return 0 if dy >= 80 else int(math.sqrt(80 * 80 - dy * dy))


def width_for(y, h):
    return 2 * min(half_width(y - h // 2), half_width(y + h // 2)) - 2


def draw_fit(img, s, x, y, font, max_w, color, datum="MC"):
    if font != 2 and FONTS.width(s, font) > max_w:
        font = 2
    while len(s) > 2 and FONTS.width(s, font) > max_w:
        s = s[:-3] + ".."
    FONTS.draw(img, s, x, y, font, color, datum)


YELLOW = (255, 214, 0)


def alert_ring(img):
    """Solid yellow ring, 6 px, at the edge: the train is late or replaced by a bus.
    Drawn like the firmware: fill the disc yellow, then the inner disc in the background."""
    d = ImageDraw.Draw(img)
    bg = img.getpixel((80, 80))
    d.ellipse((0, 0, 159, 159), fill=rgb565(YELLOW))
    d.ellipse((7, 7, 152, 152), fill=bg)


def board(minutes, clock, dep, term, live=True, late=0, track="", bus=False, wifi=True, zone="EST", nxt=None,
          trackword="Trk", route="", scroll=None):
    bg = rgb565(urgency(minutes))
    fg = text_on(urgency(minutes))
    img = Image.new("RGB", (W, H), bg)
    if bus or late >= 2:
        alert_ring(img)
    d = ImageDraw.Draw(img)
    top = f"{clock} {zone}"
    FONTS.draw(img, top, 85, 22, 2, fg, "MC")
    mx, my = 85 - FONTS.width(top, 2) // 2 - 8, 23
    if not wifi:
        d.line((mx - 3, my - 3, mx + 3, my + 3), fill=fg)
        d.line((mx - 3, my + 3, mx + 3, my - 3), fill=fg)
    elif live:
        d.ellipse((mx - 3, my - 3, mx + 3, my + 3), fill=fg)
    else:
        d.ellipse((mx - 3, my - 3, mx + 3, my + 3), outline=fg)
    whole = int(minutes)
    num = str(whole) if whole < 100 else f"{whole // 60}:{whole % 60:02d}"
    FONTS.draw(img, num, 80, 66, 8 if whole < 100 else 7, fg, "MC")
    draw_fit(img, short_msg(whole), 80, 118, 4, width_for(118, 22), fg)
    if bus:
        bottom = f"{dep} BUS"
    elif late >= 2:
        bottom = f"{dep} +{late} late"
    elif nxt and int(minutes) <= RED:
        bottom = f"Next {nxt}"
    elif route:
        bottom = f"{route} {term}"
    elif track:
        bottom = f"{dep} {trackword} {track}"
    else:
        bottom = f"{dep} {term}"
    if scroll is None:
        draw_fit(img, bottom, 80, 138, 2, width_for(138, 14), fg)
    else:  # like drawMarqueeFrame(): clip to the line, slide left by `scroll` px
        w = width_for(138, 14)
        if FONTS.width(bottom, 2) <= w:
            FONTS.draw(img, bottom, 80, 138, 2, fg, "MC")
        else:
            strip = Image.new("RGB", (w, 16), bg)
            FONTS.draw(strip, bottom, -scroll, 8, 2, fg, "ML")
            img.paste(strip, (80 - w // 2, 130))
    return img


def qr_screen(text, label="SETUP"):
    img = Image.new("RGB", (W, H), (255, 255, 255))
    d = ImageDraw.Draw(img)
    q = qrcode.QRCode(error_correction=qrcode.constants.ERROR_CORRECT_L, border=0)
    q.add_data(text)
    q.make(fit=True)
    m = q.get_matrix()
    n = len(m)
    size = 96  # same as display.cpp: fractional module size, 6 px gap above the label
    x0, y0 = 80 - size // 2, 71 - size // 2
    edge = [i * size // n for i in range(n + 1)]
    for y in range(n):
        for x in range(n):
            if m[y][x]:
                d.rectangle((x0 + edge[x], y0 + edge[y], x0 + edge[x + 1] - 1, y0 + edge[y + 1] - 1), fill=(0, 0, 0))
    FONTS.draw(img, label, 80, 137, 4, (0, 0, 0), "MC")
    return img


def message(title, detail):
    img = Image.new("RGB", (W, H), (0, 0, 0))
    draw_fit(img, title, 80, 66, 4, width_for(66, 22), (255, 255, 255))
    draw_fit(img, detail, 80, 96, 2, width_for(96, 14), (198, 198, 198))
    return img


def info(lines):
    img = Image.new("RGB", (W, H), (0, 0, 0))
    y = 80 - (len(lines) - 1) * 10
    for i, s in enumerate(lines):
        draw_fit(img, s, 80, y, 2, width_for(y, 14), (255, 255, 255) if i == 0 else (198, 198, 198))
        y += 20
    return img


def scrolling_gif(out_path, scale=2):
    """The bottom line of a long destination scrolling, as the firmware does it."""
    text_w = FONTS.width("16:26 Stoke Newington", 2)
    w = width_for(138, 14)
    travel = text_w - w + 4
    frames, durations = [], []
    for off in [0] + list(range(0, travel + 1, 2)) + [travel]:
        img = board(24, "16:02", "16:26", "Stoke Newington", zone="GMT", scroll=off)
        frames.append(round_mask(img, scale, (32, 33, 37)))
        durations.append(80)
    durations[0] = durations[-1] = 1500  # the pauses at each end
    frames[0].save(out_path, save_all=True, append_images=frames[1:], duration=durations, loop=0)
    print("wrote", out_path)


def round_mask(img, scale, bezel):
    big = img.resize((W * scale, H * scale), Image.NEAREST)
    out = Image.new("RGB", big.size, bezel)
    mask = Image.new("L", big.size, 0)
    ImageDraw.Draw(mask).ellipse((0, 0, big.size[0] - 1, big.size[1] - 1), fill=255)
    out.paste(big, (0, 0), mask)
    return out


def sheet(items, out_path, cols=4, scale=2):
    """items: list of (image, caption)."""
    bg, ink = (32, 33, 37), (225, 227, 232)
    try:
        cap_font = ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", 17)
    except OSError:
        cap_font = ImageFont.load_default()
    pad, cap_h = 24, 52
    cell = W * scale
    rows = (len(items) + cols - 1) // cols
    out = Image.new("RGB", (pad + cols * (cell + pad), pad + rows * (cell + cap_h + pad)), bg)
    d = ImageDraw.Draw(out)
    for i, (img, cap) in enumerate(items):
        x = pad + (i % cols) * (cell + pad)
        y = pad + (i // cols) * (cell + cap_h + pad)
        out.paste(round_mask(img, scale, bg), (x, y))
        for j, line in enumerate(cap.split("\n")):
            d.text((x + cell / 2, y + cell + 8 + j * 21), line, font=cap_font, fill=ink, anchor="ma")
    out.save(out_path)
    print("wrote", out_path)


def logo(path):
    """The power-on logo: docs/logo.svg rendered at 160 px (pass a PNG made from it)."""
    return Image.open(path).convert("RGB").resize((W, H))


def main(out_dir, logo_png=None):
    out_dir = pathlib.Path(out_dir)
    sheet([
        (board(8, "9:14", "9:22", "GCT", nxt="9:53"), "8 min: red, and the\nnext train as an option"),
        (board(13, "9:09", "9:22", "GCT"), "13 min: green\n(11-15: leave now)"),
        (board(19, "9:03", "9:22", "GCT"), "19 min: blue"),
        (board(45, "9:08", "9:53", "GCT"), "45 min: deeper blue"),
        (board(12, "9:15", "9:27", "", late=5), "5 min late: yellow ring\n(countdown uses new time)"),
        (board(9, "9:13", "9:22", "", bus=True), "Bus replacing\nthe train"),
        (board(14, "9:08", "9:22", "", track="2"), "Track announced"),
        (board(135, "5:04", "7:19", "GCT", live=False, wifi=False), "Overnight, no Wi-Fi\n(2 h 15 min)"),
    ], out_dir / "round-screens.png")
    sheet([
        (board(9, "9:13", "9:22", "GCT", nxt="9:47"), "9:13  the 9:22 is red:\nrun for it, or..."),
        (board(5, "9:17", "9:22", "GCT", nxt="9:47"), "9:17  still catchable\nif you run"),
        (board(29, "9:18", "9:47", "GCT"), "9:18  under 5 min: skipped,\nthe 9:47 is shown: relax"),
        (board(15, "9:32", "9:47", "GCT"), "9:32  leave now\nfor the 9:47"),
    ], out_dir / "round-two-trains.png")
    sheet([
        (board(13, "16:01", "16:14", "", zone="GMT", track="6", trackword="Plat"),
         "London: Victoria line\nOxford Circus, platform 6"),
        (board(8, "16:04", "16:12", "Walthamstow Central", zone="GMT", nxt="16:15"),
         "Red: the next train\nis offered"),
        (board(24, "16:02", "16:26", "Stoke Newington", zone="GMT", route="73"), "London: buses at Stop OP\n(the 73 is next)"),
        (board(12, "11:03", "11:15", "Harvard"), "Boston bus 1\nto Harvard"),
        (qr_screen("http://192.168.1.42/", "SETUP"), "No stop yet: pick it\non the settings page"),
    ], out_dir / "round-london-bus.png", cols=5)
    scrolling_gif(out_dir / "round-scrolling.gif")
    sheet([
        (board(12, "7:41", "7:53", "Penn", zone="EDT"), "LIRR, Woodmere\n(summer: EDT)"),
        (board(18, "8:02", "8:20", "South Sta"), "MBTA, Needham Center\n(long name: time dropped)"),
        (board(7, "6:58", "7:05", "NY Penn", live=False), "NJ Transit, Princeton Jct\n(timetable)"),
        (board(26, "9:27", "9:53", "GCT", live=False), "Metro-North, timetable only\n(live feed down)"),
    ], out_dir / "round-railroads.png")
    sheet(([(logo(logo_png), "Power on")] if logo_png else []) + [
        (qr_screen("WIFI:T:WPA;S:TT-A2B;P:3fa2b19c;;"), "Setup 1: scan to join\nthe tracker's Wi-Fi"),
        (qr_screen("http://192.168.4.1/"), "Setup 2: if the page\ndidn't pop up"),
        (message("Connecting", "HomeNet"), "Joining your Wi-Fi"),
        (info(["Irvington", "Hudson, to NYC", "Metro-North", "traintracker.local", "192.168.1.42"]),
         "Short press BOOT"),
    ], out_dir / "round-setup.png", cols=5)


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else ".", sys.argv[2] if len(sys.argv) > 2 else None)
