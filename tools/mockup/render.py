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
from vlw import load_pack  # noqa: E402

ROOT = pathlib.Path(__file__).resolve().parents[2]
FONTS = TftFonts(ROOT / ".pio/libdeps/c3round/TFT_eSPI/Fonts")
# City font packs (tools/gen_fonts.py): [rim, text, digits]; None = built-in fonts.
PACKS = {k: load_pack(ROOT / f"build/timetables/fnt-{k}.ttd")
         for k in ("us", "uk") if (ROOT / f"build/timetables/fnt-{k}.ttd").exists()}
PACK = None
BADGE = "\x02"  # the line-color dot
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
    return "Run!" if m <= RED else "Go now" if m <= GREEN else "Ready" if m <= GREEN + 5 else "Relax"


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

# ---- text around the rim, as drawRim()/drawRimFrame() in src/display.cpp
RIM_R, RIM_INNER, RIM_OUTER = 71.5, 63, 81
RIM_GAP = 7  # degrees between the top and bottom lines (the bottom gets the rest of the circle)
MARK = "\x01"


def rim_len(frm, to):
    return RIM_R * math.radians(abs(to - frm))


def top_half(text):
    """drawRoundBoard(): the top line's arc, half-width in degrees."""
    half = math.degrees(sum(glyph_w(c) for c in text) / RIM_R) / 2 + 2
    return min(100, max(30, half))


def glyph_w(c):
    if c == MARK:
        return 10
    if c == BADGE:
        return 15
    return PACK[0].width(c) if PACK else FONTS.width(c, 2)


def use_city(city):
    global PACK
    PACK = PACKS.get(city)


def draw_rim(img, text, top, fg, frm, to, mark=0, offset=0, line=None):
    """Each letter upright in a 17x17 sprite, rotated into place (nearest pixel, like pushRotated)."""
    length = rim_len(frm, to)
    text_w = sum(glyph_w(c) for c in text)
    s = (length - text_w) / 2 if text_w < length else -offset
    for c in text:
        w = glyph_w(c)
        mid = s + w / 2
        s += w
        if mid - w / 2 < -0.5 or mid + w / 2 > length + 0.5 or c == " ":
            continue
        deg = frm + math.degrees(mid / RIM_R) * (1 if top else -1)
        x = round(80 + RIM_R * math.cos(math.radians(deg)))
        y = round(80 + RIM_R * math.sin(math.radians(deg)))
        if c == BADGE:  # round, so not rotated: the line's color, ringed in the text color
            d = ImageDraw.Draw(img)
            d.ellipse((x - 6, y - 6, x + 6, y + 6), fill=fg)
            d.ellipse((x - 5, y - 5, x + 5, y + 5), fill=((line >> 16) & 255, (line >> 8) & 255, line & 255))
            continue
        g = Image.new("L", (GLYPH, GLYPH), 0)
        if c == MARK:
            gd = ImageDraw.Draw(g)
            m = GLYPH // 2
            if mark == 0:
                gd.ellipse((m - 3, m - 3, m + 3, m + 3), fill=255)
            elif mark == 1:
                gd.ellipse((m - 3, m - 3, m + 3, m + 3), outline=255)
            else:
                gd.line((m - 3, m - 3, m + 3, m + 3), fill=255)
                gd.line((m - 3, m + 3, m + 3, m - 3), fill=255)
        elif PACK:
            PACK[0].draw(g, c, GLYPH // 2, GLYPH // 2, None, "MC")
        else:
            rgb = Image.new("RGB", (GLYPH, GLYPH))
            FONTS.draw(rgb, c, GLYPH // 2, GLYPH // 2, 2, (255, 255, 255), "MC")
            g = rgb.convert("L")
        stamp_rotated(img, g, x, y, math.radians(deg + 90 if top else deg - 90), fg)


GLYPH = 21  # the letter sprite, as gGlyph in src/display.cpp


def stamp_rotated(img, glyph, x, y, rad, fg):
    """stampRotated() in src/display.cpp: 4x4 samples per pixel, blended by coverage."""
    gp = glyph.load()
    px = img.load()
    c, s = math.cos(rad), math.sin(rad)
    m = GLYPH / 2
    for dy in range(-15, 16):
        for dx in range(-15, 16):
            hits = 0
            for sy in range(4):
                for sx in range(4):
                    ox, oy = dx + (sx + .5) / 4 - .5, dy + (sy + .5) / 4 - .5
                    u, v = math.floor(m + ox * c + oy * s), math.floor(m - ox * s + oy * c)
                    if 0 <= u < GLYPH and 0 <= v < GLYPH:
                        hits += gp[u, v]
            if hits and 0 <= x + dx < W and 0 <= y + dy < H:
                a = hits / (16 * 255)
                old = px[x + dx, y + dy]
                px[x + dx, y + dy] = tuple(int(f * a + o * (1 - a) + .5) for f, o in zip(fg, old))


def draw_scaled(img, text, font, x, y, max_w, fg):
    """drawScaled() in src/display.cpp: full size off-screen, shrunk with 4x4 sampling."""
    if PACK:
        tw, th = PACK[2].width(text), PACK[2].height
        src = Image.new("RGB", (tw, th))
        PACK[2].draw(src, text, 0, 0, (255, 255, 255), "TL")
    else:
        tw, th = FONTS.width(text, font), FONTS.fonts[font]["height"]
        src = Image.new("RGB", (tw, th))
        FONTS.draw(src, text, 0, 0, font, (255, 255, 255), "TL")
    k = min(1, max_w / tw)
    sp, px = src.convert("L").load(), img.load()
    dw, dh = math.ceil(tw * k), math.ceil(th * k)
    left, top = x - dw // 2, y - dh // 2
    for dy in range(dh):
        for dx in range(dw):
            hits = 0
            for sy in range(4):
                for sx in range(4):
                    u, v = int((dx + (sx + .5) / 4) / k), int((dy + (sy + .5) / 4) / k)
                    if u < tw and v < th:
                        hits += sp[u, v]
            if hits:
                a = hits / (16 * 255)
                old = px[left + dx, top + dy]
                px[left + dx, top + dy] = tuple(int(f * a + o * (1 - a) + .5) for f, o in zip(fg, old))


def board(minutes, clock, dep, term, live=True, late=0, track="", bus=False, wifi=True, zone="EST", nxt=None,
          trackword="Trk", route="", scroll=0, stop="Irvington", arr="", nxt_arr="", line=None, city=None,
          status="", old=False):
    use_city(city or ("uk" if zone in ("GMT", "BST") else "us"))
    bg = rgb565(urgency(minutes))
    fg = text_on(urgency(minutes))
    img = Image.new("RGB", (W, H), bg)
    trouble = bus or late >= 2
    band_fg = (0, 0, 0) if trouble else fg
    if trouble:  # the band behind the rim text turns yellow
        d = ImageDraw.Draw(img)
        d.ellipse((0, 0, 159, 159), fill=rgb565(YELLOW))
        d.ellipse((80 - RIM_INNER, 80 - RIM_INNER, 80 + RIM_INNER, 80 + RIM_INNER), fill=bg)
    # Top: the line's color dot, the clock, then track / trouble / "timetable".
    top = (BADGE + " " if line is not None else "") + f"{clock} {zone}"
    if not wifi:
        top += "  no Wi-Fi"
    elif bus:
        top += "  BUS"
    elif late >= 2:
        top += f"  +{late} late"
    elif track:
        top += f"  {trackword} {track}" + (f" {status}" if status else "")
    elif status:
        top += f"  {status}"
    elif not live:
        top += "  old timetable" if old else "  timetable"
    half = top_half(top)
    draw_rim(img, top, True, band_fg, 270 - half, 270 + half, line=line)
    whole = int(minutes)
    num = str(whole) if whole < 100 else f"{whole // 60}:{whole % 60:02d}"
    if whole < 100 and PACK:
        PACK[2].draw(img, num, 80, 60, fg)
    elif whole < 100:
        FONTS.draw(img, num, 80, 60, 8, fg, "MC")
    else:
        draw_scaled(img, num, 8, 80, 66, 100, fg)
    inset = 80 - RIM_INNER
    r = 80 - inset
    hw = lambda y: 0 if abs(y - 80) >= r else int(math.sqrt(r * r - (y - 80) ** 2))  # noqa: E731
    if PACK:
        PACK[1].draw(img, short_msg(whole), 80, 110, fg)
    else:
        draw_fit(img, short_msg(whole), 80, 110, 4, 2 * min(hw(100), hw(120)) - 2, fg)
    route_s = f" {route}" if route else ""
    if nxt and whole <= RED:
        bottom = f"Next {nxt} {stop}{route_s} to {term}" + (f" {nxt_arr}" if nxt_arr else "")
    else:
        bottom = f"{dep} {stop}{route_s} to {term}" + (f" {arr}" if arr else "")
    draw_rim(img, bottom, False, band_fg, 270 - half - RIM_GAP, -90 + half + RIM_GAP, offset=scroll, line=line)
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


def qr_alert(text, title, city="us"):
    """displayQrAlert() in src/display.cpp: yellow ring, white inside, code and what's wrong."""
    use_city(city)
    img = Image.new("RGB", (W, H), rgb565(YELLOW))
    d = ImageDraw.Draw(img)
    d.ellipse((8, 8, 151, 151), fill=(255, 255, 255))
    q = qrcode.QRCode(error_correction=qrcode.constants.ERROR_CORRECT_L, border=0)
    q.add_data(text)
    q.make(fit=True)
    m = q.get_matrix()
    n = len(m)
    size, x0, y0 = 88, 80 - 44, 70 - 44
    edge = [i * size // n for i in range(n + 1)]
    for y in range(n):
        for x in range(n):
            if m[y][x]:
                d.rectangle((x0 + edge[x], y0 + edge[y], x0 + edge[x + 1] - 1, y0 + edge[y + 1] - 1), fill=(0, 0, 0))
    f = 1 if PACK[1].width(title) <= width_for(129, 22) - 16 else 0
    PACK[f].draw(img, title, 80, 129, (0, 0, 0))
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


def draw_wrapped(img, text, y, line_h, max_lines):
    """drawWrapped() in src/display.cpp: greedy word wrap in the rim font, "..." if cut."""
    words, used = text.split(), 0
    i = 0
    for k in range(max_lines):
        if i >= len(words):
            break
        max_w = width_for(y + k * line_h, 14)
        line = words[i]
        i += 1
        while i < len(words) and PACK[0].width(line + " " + words[i]) <= max_w:
            line += " " + words[i]
            i += 1
        if k == max_lines - 1 and i < len(words):
            while " " in line and PACK[0].width(line + "...") > max_w:
                line = line.rsplit(" ", 1)[0]
            line += "..."
        PACK[0].draw(img, line, 80, y + k * line_h, (0, 0, 0))
        used += 1
    return used


def alert(late=0, sched="", now="", bus=False, dep="", dest="", city="us", cancelled="", reason="",
          note=None):
    """drawAlert() in src/display.cpp: alternates with the board. note = (title, line, text)."""
    use_city(city)
    img = Image.new("RGB", (W, H), rgb565(YELLOW))
    d = ImageDraw.Draw(img)
    y0 = (H - 135) // 2
    if note:  # a small sign, then the system's own words over 4 lines
        d.polygon([(80, y0 + 2), (67, y0 + 25), (93, y0 + 25)], fill=(0, 0, 0))
        d.rectangle((79, y0 + 9, 81, y0 + 17), fill=rgb565(YELLOW))
        d.rectangle((79, y0 + 20, 81, y0 + 22), fill=rgb565(YELLOW))
        title, line, text = note
        f = 1 if PACK[1].width(title) <= width_for(y0 + 42, 22) else 0
        PACK[f].draw(img, title, 80, y0 + 42, (0, 0, 0))
        draw_wrapped(img, line, y0 + 63, 15, 1)
        draw_wrapped(img, text, y0 + 81, 15, 4)
        return img
    d.polygon([(80, y0 + 6), (56, y0 + 47), (104, y0 + 47)], fill=(0, 0, 0))
    PACK[1].draw(img, "!", 80, y0 + 34, rgb565(YELLOW))
    if cancelled:
        big, word, detail = "Cancelled", f"the {cancelled}", reason
    elif bus:
        big, word, detail = "Bus", "replaces train", f"the {dep} to {dest}"
    else:
        big, word, detail = f"{late} min", "delay", f"{sched} now {now}"
    PACK[1].draw(img, big, 80, y0 + 66, (0, 0, 0))
    if PACK[1].width(word) < width_for(y0 + 92, 22):
        PACK[1].draw(img, word, 80, y0 + 92, (0, 0, 0))
    else:
        draw_wrapped(img, word, y0 + 92, 15, 1)
    one = PACK[0].width(detail) <= width_for(y0 + 118, 14)
    draw_wrapped(img, detail, y0 + 118 if one else y0 + 112, 16, 2)
    return img


def alert_gif(out_path, scale=2):
    """A late train: the board for 4 s, the alert for 2.5 s, repeating."""
    frames = [round_mask(board(12, "9:15", "9:27", "Grand Central", late=5, arr="10:06", line=HUDSON), scale, (32, 33, 37)),
              round_mask(alert(late=5, sched="9:22", now="9:27"), scale, (32, 33, 37))]
    frames[0].save(out_path, save_all=True, append_images=frames[1:], duration=[4000, 2500], loop=0)
    print("wrote", out_path)


def scrolling_gif(out_path, scale=2):
    """A trip too long for the bottom arc scrolling along it, as the firmware does it."""
    args = dict(zone="EST", stop="Princeton Junction", arr="8:14")
    text = "6:58 Princeton Junction to New York Penn Station via Secaucus Junction 8:14"
    half = top_half(f"{BADGE} 6:44 EST")
    travel = int(sum(glyph_w(c) for c in text) - rim_len(270 - half - RIM_GAP, -90 + half + RIM_GAP) + 4)
    frames, durations = [], []
    for off in [0] + list(range(0, travel + 1, 3)) + [travel]:
        img = board(14, "6:44", "6:58", "New York Penn Station via Secaucus Junction", scroll=off, **args)
        frames.append(round_mask(img, scale, (32, 33, 37)))
        durations.append(120)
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


HUDSON = 0x009B3A  # Metro-North Hudson line green (GTFS route_color)


def main(out_dir, logo_png=None):
    out_dir = pathlib.Path(out_dir)
    sheet([
        (board(8, "9:14", "9:22", "Grand Central", line=HUDSON, arr="10:01", nxt="9:53", nxt_arr="10:32"),
         "8 min: red; the rim\noffers the next train"),
        (board(13, "9:09", "9:22", "Grand Central", line=HUDSON, arr="10:01"), "13 min: green\n(11-15: leave now)"),
        (board(19, "9:03", "9:22", "Grand Central", line=HUDSON, arr="10:01"), "19 min: blue"),
        (board(45, "9:08", "9:53", "Grand Central", line=HUDSON, arr="10:32"), "45 min: deeper blue"),
        (board(12, "9:15", "9:27", "Grand Central", line=HUDSON, late=5, arr="10:06"), "5 min late: yellow rim\n(countdown uses new time)"),
        (board(9, "9:13", "9:22", "Grand Central", line=HUDSON, bus=True), "Bus replacing\nthe train"),
        (board(14, "9:08", "9:22", "Grand Central", line=HUDSON, track="2", arr="10:01"), "Track announced"),
        (board(135, "5:04", "7:19", "Grand Central", line=HUDSON, live=False, wifi=False, arr="7:58"), "Overnight, no Wi-Fi\n(2 h 15 min)"),
    ], out_dir / "round-screens.png")
    sheet([
        (board(9, "9:13", "9:22", "Grand Central", line=HUDSON, nxt="9:47", nxt_arr="10:26"), "9:13  the 9:22 is red:\nrun for it, or..."),
        (board(5, "9:17", "9:22", "Grand Central", line=HUDSON, nxt="9:47", nxt_arr="10:26"), "9:17  still catchable\nif you run"),
        (board(29, "9:18", "9:47", "Grand Central", line=HUDSON, arr="10:26"), "9:18  under 5 min: skipped,\nthe 9:47 is shown: relax"),
        (board(15, "9:32", "9:47", "Grand Central", line=HUDSON, arr="10:26"), "9:32  leave now\nfor the 9:47"),
    ], out_dir / "round-two-trains.png")
    sheet([
        (board(13, "16:01", "16:14", "Walthamstow Central", line=0x0098D4, zone="GMT", track="6", trackword="Plat",
               stop="Oxford Circus"), "London: Victoria line\nOxford Circus, platform 6"),
        (board(8, "16:04", "16:12", "Brixton", line=0x0098D4, zone="GMT", nxt="16:15", stop="Oxford Circus"),
         "Red: the next train\nis offered"),
        (board(24, "16:02", "16:26", "Liverpool Street", line=0xDC241F, zone="GMT", route="73", stop="Stoke Newington", arr="16:27"),
         "London: buses at a stop\n(the 73 is next)"),
        (board(12, "11:03", "11:15", "Harvard", line=0xFFC72C, stop="Mass Ave @ Beacon"), "Boston bus 1\nto Harvard"),
        (qr_screen("http://192.168.1.42/", "SETUP"), "No stop yet: pick it\non the settings page"),
    ], out_dir / "round-london-bus.png", cols=5)
    scrolling_gif(out_dir / "round-scrolling.gif")
    alert_gif(out_dir / "round-delay.gif")
    cmp = []
    for city, kw, cap in [
        ("us", dict(minutes=13, clock="9:09", dep="9:22", term="Grand Central", arr="10:01", line=HUDSON),
         "New York: Metro-North"),
        ("us", dict(minutes=18, clock="8:02", dep="8:20", term="South Station", stop="Needham Center", arr="8:57",
                    line=0x80276C), "Boston: Commuter Rail"),
        ("uk", dict(minutes=13, clock="16:01", dep="16:14", term="Walthamstow Central", zone="GMT", track="6",
                    trackword="Plat", stop="Oxford Circus", line=0x0098D4), "London: Victoria line"),
        ("uk", dict(minutes=24, clock="16:02", dep="16:26", term="Liverpool Street", zone="GMT", route="73",
                    stop="Stoke Newington", arr="16:27", line=0xDC241F), "London: bus 73"),
    ]:
        cmp.append((board(city="none", **{k: v for k, v in kw.items() if k != "line"}), "Built-in font\n" + cap))
        cmp.append((board(city=city, **kw), "City font, line color\n" + cap))
    sheet(cmp, out_dir / "round-city-fonts.png")
    sheet([
        (board(12, "9:15", "9:27", "Grand Central", line=HUDSON, late=5, arr="10:06"), "Late train: the board\n(4 seconds)..."),
        (alert(late=5, sched="9:22", now="9:27"), "...alternates with\nthe alert (2.5 seconds)"),
        (board(9, "9:13", "9:22", "Grand Central", line=HUDSON, bus=True), "Bus instead\nof the train..."),
        (alert(bus=True, dep="9:22", dest="GCT"), "...and its alert"),
        (board(57, "7:13", "8:10", "Trenton", stop="Princeton Jct.", arr="8:27", line=0xDD3439),
         "NJ Transit cancelled the 7:40:\nthe board shows the 8:10..."),
        (alert(cancelled="7:40", reason="equipment availability"), "...and says why"),
    ], out_dir / "round-delays.png", cols=3)
    sheet([
        (alert(note=("Part Suspended", "Victoria", "No service between Brixton and Victoria due to a signal failure"),
               city="uk"), "London: TfL line status"),
        (alert(note=("Buses", "Harlem line", "Buses replace trains between Southeast and Wassaic")),
         "Metro-North alert\n(only at those stations)"),
        (alert(note=("Delays", "Route 44", "Route 44 is experiencing delays of about 20 minutes due to traffic")),
         "MBTA bus alert"),
        (board(3, "9:19", "9:22", "Grand Central", track="3", status="boarding", arr="10:01", line=HUDSON),
         "The railroad's own status\n(top: track 3, boarding)"),
        (board(26, "9:27", "9:53", "Grand Central", live=False, old=True, arr="10:32", line=HUDSON),
         "Timetable out of date\n(renewal failing)"),
    ], out_dir / "round-status.png", cols=5)
    sheet([
        (board(13, "9:09", "9:22", "Grand Central", live=False, wifi=False, arr="10:01", line=HUDSON),
         "Wi-Fi lost: the board\n(timetable)..."),
        (qr_alert("WIFI:T:WPA;S:TT-A2B;P:3fa2b19c;;", "Wi-Fi lost"), "...alternates with a code\nto join the tracker's Wi-Fi"),
        (board(18, "6:40", "6:58", "New York Penn Station", stop="Princeton Jct.", live=False, arr="8:14", line=0xDD3439),
         "NJ Transit refused\nthe login: the board..."),
        (qr_alert("http://192.168.1.42/", "Login failed"), "...alternates with a code\nto the settings page"),
    ], out_dir / "round-fix.png", cols=4)
    sheet([
        (board(12, "7:41", "7:53", "Penn Station", line=0x00985F, zone="EDT", stop="Woodmere", arr="8:31"), "LIRR, Woodmere\n(summer: EDT)"),
        (board(18, "8:02", "8:20", "South Station", line=0x80276C, stop="Needham Center", arr="8:57"), "MBTA, Needham Center"),
        (board(7, "6:58", "7:05", "New York Penn Station", line=0xDD3439, live=False, stop="Princeton Junction", arr="8:14"),
         "NJ Transit, Princeton Jct\n(timetable)"),
        (board(26, "9:27", "9:53", "Grand Central", line=HUDSON, live=False, arr="10:32"), "Metro-North, timetable only\n(live feed down)"),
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
