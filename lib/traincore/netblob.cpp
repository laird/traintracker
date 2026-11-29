#include "netblob.h"

#include <string.h>

namespace {
const size_t kHeader = 160;

uint32_t u32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
uint16_t u16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }

void copyFixed(char* dst, size_t cap, const uint8_t* src, size_t n) {
  size_t i = 0;
  for (; i + 1 < cap && i < n && src[i]; i++) dst[i] = (char)src[i];
  dst[i] = 0;
}
}  // namespace

uint32_t netBlobVersion(const uint8_t* blob, size_t size, char* key, size_t keyCap) {
  if (!blob || size < kHeader || memcmp(blob, "TTD1", 4) || u32(blob + 4) != 1) return 0;
  if (key) copyFixed(key, keyCap, blob + 16, 8);
  return u32(blob + 8);
}

bool loadNetBlob(const uint8_t* b, size_t size, LoadedNet* out, const char** error) {
  *error = nullptr;
  if (!netBlobVersion(b, size, nullptr, 0)) {
    *error = "not a timetable";
    return false;
  }
  if (u32(b + 12) != size) {
    *error = "wrong size";
    return false;
  }
  if (((uintptr_t)b & 3) != 0) {
    *error = "misaligned";
    return false;
  }
  LoadedNet n;
  copyFixed(n.key, sizeof n.key, b + 16, 8);
  copyFixed(n.name, sizeof n.name, b + 24, 32);
  copyFixed(n.region, sizeof n.region, b + 56, 8);
  copyFixed(n.hub, sizeof n.hub, b + 64, 16);
  NetData& d = n.data;
  d.key = n.key;  // fixed below to point into *out
  d.inboundDirectionId = b[80];
  d.numLines = b[81];
  d.numStations = b[82];
  d.numAliases = u16(b + 84);
  d.numDayTypes = u16(b + 86);
  d.numDates = u16(b + 88);
  for (int i = 0; i < 7; i++) d.weekdayDefault[i] = u16(b + 92 + 2 * i);
  d.version = u32(b + 8);
  uint32_t off[13];
  for (int i = 0; i < 13; i++) off[i] = u32(b + 108 + 4 * i);
  enum { kLines, kStations, kById, kFollows, kAliases, kEvents, kEventsLen, kListOffs, kNumListOffs, kStationDay,
         kDates, kStrings, kStringsLen };

  // Every section must lie inside the blob, aligned.
  int stride = (d.numStations + 7) / 8;
  struct {
    uint32_t at, len;
  } need[] = {
      {off[kLines], 12u * d.numLines},
      {off[kStations], 20u * d.numStations},
      {off[kById], d.numStations},
      {off[kFollows], 2u * stride * d.numStations},
      {off[kAliases], 8u * d.numAliases},
      {off[kEvents], off[kEventsLen]},
      {off[kListOffs], 4u * off[kNumListOffs]},
      {off[kStationDay], 2u * d.numStations * d.numDayTypes},
      {off[kDates], 8u * d.numDates},
      {off[kStrings], off[kStringsLen]},
  };
  for (auto& s : need)
    if (s.at < kHeader || s.at > size || s.len > size - s.at || (s.at & 3)) {
      *error = "corrupt section";
      return false;
    }
  if (!d.numStations || !d.numDayTypes || off[kNumListOffs] < 2 || off[kStringsLen] == 0 ||
      b[off[kStrings] + off[kStringsLen] - 1] != 0) {
    *error = "corrupt tables";
    return false;
  }
  auto str = [&](uint32_t at, const char** dst) {
    if (at < off[kStrings] || at >= off[kStrings] + off[kStringsLen]) return false;
    *dst = (const char*)(b + at);
    return true;
  };

  n.lines = new NetLine[d.numLines ? d.numLines : 1];
  n.stations = new NetStation[d.numStations];
  n.aliases = new NetAlias[d.numAliases ? d.numAliases : 1];
  bool ok = true;
  for (int i = 0; i < d.numLines && ok; i++) {
    const uint8_t* p = b + off[kLines] + 12 * i;
    ok = str(u32(p), &n.lines[i].id) && str(u32(p + 4), &n.lines[i].name);
    n.lines[i].color = u32(p + 8);
  }
  for (int i = 0; i < d.numStations && ok; i++) {
    const uint8_t* p = b + off[kStations] + 20 * i;
    ok = str(u32(p), &n.stations[i].id) && str(u32(p + 4), &n.stations[i].name) &&
         str(u32(p + 8), &n.stations[i].shortName);
    n.stations[i].distHm = u16(p + 12);
    n.stations[i].lines = u32(p + 16);
  }
  for (int i = 0; i < d.numAliases && ok; i++) {
    const uint8_t* p = b + off[kAliases] + 8 * i;
    ok = str(u32(p), &n.aliases[i].stopId);
    n.aliases[i].station = (uint8_t)u32(p + 4);
    ok = ok && n.aliases[i].station < d.numStations;
  }
  // Every list offset must stay inside the events; station/day entries must name real lists.
  const uint32_t* lists = (const uint32_t*)(b + off[kListOffs]);
  for (uint32_t i = 0; i < off[kNumListOffs] && ok; i++)
    ok = lists[i] <= off[kEventsLen] && (i == 0 || lists[i] >= lists[i - 1]);
  const uint16_t* grid = (const uint16_t*)(b + off[kStationDay]);
  for (uint32_t i = 0; i < (uint32_t)d.numStations * d.numDayTypes && ok; i++) ok = grid[i] + 1u < off[kNumListOffs];
  const uint8_t* byId = b + off[kById];
  for (int i = 0; i < d.numStations && ok; i++) ok = byId[i] < d.numStations;
  if (!ok) {
    freeLoadedNet(&n);
    *error = "corrupt entries";
    return false;
  }

  d.lines = n.lines;
  d.stations = n.stations;
  d.stationsById = byId;
  d.follows = b + off[kFollows];
  d.aliases = n.aliases;
  d.events = b + off[kEvents];
  d.listOffsets = lists;
  d.stationDay = grid;
  d.dates = (const NetDate*)(b + off[kDates]);

  *out = n;
  out->data.key = out->key;
  out->data.name = out->name;
  out->data.region = out->region;
  out->data.hubName = out->hub;
  return true;
}

void freeLoadedNet(LoadedNet* n) {
  delete[] n->lines;
  delete[] n->stations;
  delete[] n->aliases;
  n->lines = nullptr;
  n->stations = nullptr;
  n->aliases = nullptr;
}
