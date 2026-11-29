#include "fontpack.h"

#include <stdio.h>
#include <string.h>

namespace {
uint32_t le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

// A .vlw font: 24-byte header, 28 bytes per glyph, then width*height bytes each.
bool vlwOk(const uint8_t* p, uint32_t n) {
  if (n < 24) return false;
  uint32_t count = be32(p);
  if (!count || count > 1000 || 24 + 28ull * count > n) return false;
  uint64_t bitmaps = 0;
  for (uint32_t i = 0; i < count; i++) {
    const uint8_t* g = p + 24 + 28 * i;
    uint32_t h = be32(g + 4), w = be32(g + 8), adv = be32(g + 12);
    if (h > 255 || w > 255 || adv > 255) return false;
    bitmaps += (uint64_t)w * h;
  }
  return 24 + 28ull * count + bitmaps <= n;
}

struct Entry {
  char key[8];
  FontPack pack;
};
Entry gPacks[4];
int gNumPacks = 0;
}  // namespace

uint32_t fontPackVersion(const uint8_t* p, size_t n) {
  if (n < 16 || memcmp(p, "TTFP", 4) || le32(p + 4) != 1) return 0;
  return le32(p + 8);
}

bool parseFontPack(const uint8_t* p, size_t n, FontPack* out) {
  uint32_t version = fontPackVersion(p, n);
  if (!version || le32(p + 12) != kNumFontRoles || n < 16 + 8 * kNumFontRoles) return false;
  FontPack f;
  f.version = version;
  for (int i = 0; i < kNumFontRoles; i++) {
    uint32_t off = le32(p + 16 + 8 * i), len = le32(p + 20 + 8 * i);
    if (off < 16 + 8 * kNumFontRoles || off > n || len > n - off || !vlwOk(p + off, len)) return false;
    f.font[i] = p + off;
    f.len[i] = len;
  }
  *out = f;
  return true;
}

void registerFontPack(const char* key, const FontPack& pack) {
  for (int i = 0; i < gNumPacks; i++)
    if (!strncmp(gPacks[i].key, key, sizeof gPacks[i].key)) {
      gPacks[i].pack = pack;
      return;
    }
  if (gNumPacks == (int)(sizeof gPacks / sizeof gPacks[0])) return;
  snprintf(gPacks[gNumPacks].key, sizeof gPacks[gNumPacks].key, "%s", key);
  gPacks[gNumPacks++].pack = pack;
}

const FontPack* fontPackByKey(const char* key) {
  if (!key) return nullptr;
  for (int i = 0; i < gNumPacks; i++)
    if (!strncmp(gPacks[i].key, key, sizeof gPacks[i].key)) return &gPacks[i].pack;
  return nullptr;
}

void clearFontPacks() { gNumPacks = 0; }
