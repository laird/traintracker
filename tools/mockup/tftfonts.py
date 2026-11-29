"""Render TFT_eSPI's built-in fonts (2, 4, 7, 8) from the library's own C
sources, so screen mockups use the exact glyphs and widths the device uses.

    fonts = TftFonts(".pio/libdeps/c3round/TFT_eSPI/Fonts")
    fonts.draw(img, "10", 80, 66, font=8, color=(0, 0, 0), datum="MC")
"""
import pathlib
import re

FONT_FILES = {  # font number -> (file, table suffix, rle)
    2: ("Font16.c", "f16", False),
    4: ("Font32rle.c", "f32", True),
    7: ("Font7srle.c", "f7s", True),
    8: ("Font72x53rle.c", "f72", True),  # LOAD_FONT8N
}


def _bytes(body):
    return [int(x, 0) for x in re.findall(r"0x[0-9A-Fa-f]+|\b\d+\b", body)]


class TftFonts:
    def __init__(self, font_dir):
        self.fonts = {}
        d = pathlib.Path(font_dir)
        for num, (fname, suf, rle) in FONT_FILES.items():
            src = (d / fname).read_text(errors="ignore")
            src = re.sub(r"//[^\n]*", "", src)
            # Resolve the degree/grave #ifdef in Font16 by taking the first branch.
            src = re.sub(r"#ifdef[^\n]*\n(.*?)#else.*?#endif", r"\1", src, flags=re.S)
            widths = _bytes(re.search(r"widtbl_%s\[\d*\]\s*=\s*\{(.*?)\}" % suf, src, re.S).group(1))
            names = re.search(r"chrtbl_%s\[\d*\]\s*=\s*\{(.*?)\}" % suf, src, re.S).group(1)
            names = re.findall(r"chr_%s_\w+" % suf, names)
            glyphs = {}
            for m in re.finditer(r"(chr_%s_\w+)\[\d*\]\s*=\s*\{(.*?)\}" % suf, src, re.S):
                glyphs[m.group(1)] = _bytes(m.group(2))
            hdr = (d / fname.replace(".c", ".h")).read_text()
            height = int(re.search(r"chr_hgt_%s\s+(\d+)" % suf, hdr).group(1))
            self.fonts[num] = dict(widths=widths, glyphs=[glyphs.get(n, []) for n in names], height=height, rle=rle)

    def height(self, font):
        return self.fonts[font]["height"]

    def width(self, text, font):
        f = self.fonts[font]
        return sum(f["widths"][ord(c) - 32] if 32 <= ord(c) < 128 else 0 for c in text)

    def _glyph_pixels(self, f, idx):
        w, h, data = f["widths"][idx], f["height"], f["glyphs"][idx]
        if f["rle"]:
            px, i = [], 0
            for b in data:
                run = (b & 0x7F) + 1
                px.extend([bool(b & 0x80)] * run)
            for n, on in enumerate(px[: w * h]):
                if on:
                    yield n % w, n // w
        else:  # Font 2: rows of (w+6)//8 bytes, MSB first
            bpr = (w + 6) // 8
            for y in range(h):
                for bx in range(bpr):
                    b = data[y * bpr + bx] if y * bpr + bx < len(data) else 0
                    for bit in range(8):
                        if b & (0x80 >> bit):
                            yield bx * 8 + bit, y

    def draw(self, img, text, x, y, font, color, datum="TL"):
        """Draw like TFT_eSPI::drawString with setTextDatum(datum) (TL/TC/TR/ML/MC/MR/BL/BC/BR)."""
        f = self.fonts[font]
        w, h = self.width(text, font), f["height"]
        if datum[1] == "C": x -= w // 2
        elif datum[1] == "R": x -= w
        if datum[0] == "M": y -= h // 2
        elif datum[0] == "B": y -= h
        px = img.load()
        W, H = img.size
        for c in text:
            idx = ord(c) - 32
            if not 0 <= idx < 96:
                continue
            for gx, gy in self._glyph_pixels(f, idx):
                if 0 <= x + gx < W and 0 <= y + gy < H:
                    px[x + gx, y + gy] = color
            x += f["widths"][idx]
        return w
