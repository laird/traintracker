"""Draw with a city font pack (tools/gen_fonts.py) the way TFT_eSPI's smooth
fonts do on the device, so mockups match: same bitmaps, metrics and datum."""
import pathlib
import struct


class Vlw:
    def __init__(self, data):
        count, _ver, size, _, self.ascent, self.descent = struct.unpack_from(">6i", data, 0)
        self.size = size
        self.glyphs = {}
        at = 24 + 28 * count
        for i in range(count):
            cp, h, w, adv, dy, dx, _ = struct.unpack_from(">7i", data, 24 + 28 * i)
            self.glyphs[cp] = (h, w, adv, dy, dx, data[at:at + w * h])
            at += w * h

    @property
    def height(self):  # TFT_eSPI fontHeight(): yAdvance = ascent + descent
        return self.ascent + self.descent

    def width(self, text):
        return sum(self.glyphs.get(ord(c), self.glyphs[0x20])[2] for c in text)

    def draw(self, img, text, x, y, color, datum="MC"):
        """Alpha-blend onto img (RGB). Datums: MC, TL."""
        w = self.width(text)
        left, top = (x - w // 2, y - self.height // 2) if datum == "MC" else (x, y)
        px = img.load()
        W, H = img.size
        cx = left
        for c in text:
            h, gw, adv, dy, dx, bm = self.glyphs.get(ord(c), self.glyphs[0x20])
            gx, gy = cx + dx, top + self.ascent - dy
            for j in range(h):
                for i in range(gw):
                    a = bm[j * gw + i]
                    X, Y = gx + i, gy + j
                    if a and 0 <= X < W and 0 <= Y < H:
                        old = px[X, Y]
                        if img.mode == "L":
                            px[X, Y] = max(old, a)
                        else:
                            px[X, Y] = tuple((f * a + o * (255 - a)) // 255 for f, o in zip(color, old))
            cx += adv
        return w


def load_pack(path):
    """The three fonts of a pack: rim, text, digits."""
    data = pathlib.Path(path).read_bytes()
    magic, fmt, _ver, n = struct.unpack_from("<4s3I", data, 0)
    assert magic == b"TTFP" and fmt == 1, path
    fonts = []
    for i in range(n):
        off, length = struct.unpack_from("<2I", data, 16 + 8 * i)
        fonts.append(Vlw(data[off:off + length]))
    return fonts
