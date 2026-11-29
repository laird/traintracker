#pragma once
// City font packs: the anti-aliased fonts the round screen draws with
// (tools/gen_fonts.py). Downloaded with the city's timetables, kept in flash
// and used in place (lib/traincore/timetable_sync.cpp).
#include <stddef.h>
#include <stdint.h>

enum FontRole { kFontRim = 0, kFontText = 1, kFontDigits = 2, kNumFontRoles = 3 };

struct FontPack {
  const uint8_t* font[kNumFontRoles] = {};  // TFT_eSPI smooth fonts (.vlw), for loadFont()
  uint32_t len[kNumFontRoles] = {};
  uint32_t version = 0;
};

// Version of the pack at p, or 0 if it isn't one.
uint32_t fontPackVersion(const uint8_t* p, size_t n);
// Check every offset and glyph table so a damaged pack is refused, not drawn.
bool parseFontPack(const uint8_t* p, size_t n, FontPack* out);

// Packs available now, by key ("fnt-us"); see City::fontKey.
void registerFontPack(const char* key, const FontPack& pack);
const FontPack* fontPackByKey(const char* key);
void clearFontPacks();
