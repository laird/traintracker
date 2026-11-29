#include "timetable_sync.h"

#include <ArduinoJson.h>
#include <stdio.h>
#include <string.h>

#include "fontpack.h"
#include "network.h"
#include "providers/json_source.h"

namespace {
const char kMagic[8] = {'T', 'T', 'D', 'I', 'R', '0', '0', '1'};
const size_t kSector = 4096;

uint32_t u32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
void put32(uint8_t* p, uint32_t v) {
  p[0] = v;
  p[1] = v >> 8;
  p[2] = v >> 16;
  p[3] = v >> 24;
}
size_t roundUp(size_t v) { return (v + kSector - 1) / kSector * kSector; }
}  // namespace

uint32_t timetableValidUntil(const NetData* net) { return net && net->numDates ? net->dates[net->numDates - 1].date : 0; }

int daysBetween(uint32_t a, uint32_t b) {
  auto days = [](uint32_t ymd) {  // days since 1970-01-01 (civil calendar)
    int64_t y = ymd / 10000, m = ymd / 100 % 100, d = ymd % 100;
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy;
  };
  return (int)(days(b) - days(a));
}

bool TimetableSync::renewalDue(const char* cityKey, uint32_t today, int renewDays) {
  for (int i = 0; i < numProviders(); i++) {
    Provider& p = providerAt(i);
    if (strcmp(p.cityKey(), cityKey) || !p.needsTimetable()) continue;
    uint32_t until = timetableValidUntil(p.timetable());
    if (!until || daysBetween(today, until) < renewDays) return true;
  }
  // The city's font pack: fetched once (and again only when a newer one is published).
  const City* c = cityByKey(cityKey);
  return c && c->fontKey && !fontPackByKey(c->fontKey);
}

bool TimetableSync::readDirectory(Entry* entries, int* n) {
  *n = 0;
  uint8_t d[12 + kMaxEntries * 20];
  if (!area_.read(0, d, sizeof d) || memcmp(d, kMagic, 8)) return false;
  int count = (int)u32(d + 8);
  if (count < 0 || count > kMaxEntries) return false;
  for (int i = 0; i < count; i++) {
    const uint8_t* e = d + 12 + 20 * i;
    Entry& x = entries[(*n)++];
    memcpy(x.key, e, 8);
    x.key[7] = 0;
    x.offset = u32(e + 8);
    x.size = u32(e + 12);
    x.version = u32(e + 16);
    if (x.offset < kSector || x.offset % kSector || x.offset > area_.size() || x.size > area_.size() - x.offset) {
      *n = 0;
      return false;
    }
  }
  return true;
}

void TimetableSync::unload() {
  clearDownloadedNets();
  clearFontPacks();
  for (int i = 0; i < numLoaded_; i++) freeLoadedNet(&loaded_[i]);
  numLoaded_ = 0;
  area_.unmap();
}

int TimetableSync::load() {
  unload();
  for (bool& ok : dirOk_) ok = false;
  if (!readDirectory(dir_, &numDir_) || !numDir_) return 0;
  size_t end = 0;
  for (int i = 0; i < numDir_; i++)
    if (dir_[i].offset + dir_[i].size > end) end = dir_[i].offset + dir_[i].size;
  const uint8_t* base = area_.map(end);
  if (!base) return 0;
  for (int i = 0; i < numDir_; i++) {
    const uint8_t* blob = base + dir_[i].offset;
    if (fontPackVersion(blob, dir_[i].size)) {  // a city font pack
      FontPack f;
      dirOk_[i] = parseFontPack(blob, dir_[i].size, &f) && f.version == dir_[i].version;
      if (dirOk_[i]) registerFontPack(dir_[i].key, f);
      continue;
    }
    const char* err = nullptr;
    LoadedNet& n = loaded_[numLoaded_];
    dirOk_[i] = loadNetBlob(blob, dir_[i].size, &n, &err) &&
                netBlobVersion(blob, dir_[i].size, nullptr, 0) == dir_[i].version;
    if (!dirOk_[i]) continue;  // damaged: ignored, and downloaded again by sync()
    numLoaded_++;
    useDownloadedNet(&n.data);  // used only if newer than what's compiled in
  }
  return numLoaded_;
}

uint32_t TimetableSync::storedVersion(const char* key) const {
  for (int i = 0; i < numDir_; i++)
    if (!strcmp(dir_[i].key, key)) return dirOk_[i] ? dir_[i].version : 0;
  return 0;
}

SyncResult TimetableSync::sync(const char* cityKey, Fetcher& f) {
  SyncResult res;
  // 1. What's published.
  struct Want {
    char key[8];
    uint32_t version, size;
  } want[kMaxEntries];
  int numWant = 0;
  HttpRequest req;
  snprintf(req.url, sizeof req.url, "%sindex.json", baseUrl_);
  JsonDocument index;
  int status = f.fetch(req, [&](ByteSource& body, int) {
    JsonByteReader reader{body};
    return !deserializeJson(index, reader) && index.is<JsonObject>();
  });
  if (status != 200 || !index.is<JsonObject>()) {
    res.error = status < 0 ? "offline" : "no index";
    return res;
  }
  // 2. Which of this city's railroads need it: published is newer than both
  //    the compiled-in table and the stored one.
  bool needAny = false;
  for (int i = 0; i < numProviders() && numWant < kMaxEntries; i++) {
    Provider& p = providerAt(i);
    if (strcmp(p.cityKey(), cityKey) || !p.needsTimetable()) continue;
    JsonObjectConst e = index[p.key()];
    uint32_t v = e["version"] | 0u, size = e["size"] | 0u;
    if (!v || !size) continue;  // not published
    if (v <= builtinVersion(p.key())) continue;  // compiled in is as new
    Want& w = want[numWant++];
    snprintf(w.key, sizeof w.key, "%s", p.key());
    w.version = v;
    w.size = size;
    if (v > storedVersion(p.key())) needAny = true;
  }
  // ... and the city's font pack.
  const City* city = cityByKey(cityKey);
  if (city && city->fontKey && numWant < kMaxEntries) {
    JsonObjectConst e = index[city->fontKey];
    uint32_t v = e["version"] | 0u, size = e["size"] | 0u;
    if (v && size) {
      Want& w = want[numWant++];
      snprintf(w.key, sizeof w.key, "%s", city->fontKey);
      w.version = v;
      w.size = size;
      if (v > storedVersion(city->fontKey)) needAny = true;
    }
  }
  if (!needAny) {
    res.ok = true;
    return res;
  }

  // 3. Rewrite the area: directory last.
  size_t total = kSector;
  for (int i = 0; i < numWant; i++) total += roundUp(want[i].size);
  if (total > area_.size()) {
    res.error = "no room";
    return res;
  }
  unload();
  numDir_ = 0;
  if (!area_.erase(0, roundUp(total))) {
    res.error = "erase failed";
    return res;
  }
  Entry written[kMaxEntries];
  int numWritten = 0;
  size_t at = kSector;
  for (int i = 0; i < numWant; i++) {
    HttpRequest r;
    snprintf(r.url, sizeof r.url, "%s%s.ttd", baseUrl_, want[i].key);
    size_t got = 0;
    bool writeOk = true;
    int st = f.fetch(r, [&](ByteSource& body, int) {
      static uint8_t buf[1024];
      size_t n = 0;
      int c;
      while ((c = body.read()) >= 0) {
        buf[n++] = (uint8_t)c;
        if (n == sizeof buf || got + n == want[i].size) {
          if (got + n > want[i].size || !area_.write(at + got, buf, n)) {
            writeOk = false;
            return false;
          }
          got += n;
          n = 0;
        }
      }
      if (n) writeOk = false;  // longer than the index said
      return writeOk;
    });
    if (st != 200 || !writeOk || got != want[i].size) {
      res.error = st == 200 ? "bad download" : "download failed";
      continue;  // keep going: other railroads may still work
    }
    Entry& e = written[numWritten++];
    snprintf(e.key, sizeof e.key, "%s", want[i].key);
    e.offset = (uint32_t)at;
    e.size = want[i].size;
    e.version = want[i].version;
    at += roundUp(want[i].size);
    res.downloaded++;
  }
  uint8_t d[12 + kMaxEntries * 20] = {};
  memcpy(d, kMagic, 8);
  put32(d + 8, (uint32_t)numWritten);
  for (int i = 0; i < numWritten; i++) {
    uint8_t* e = d + 12 + 20 * i;
    memcpy(e, written[i].key, 8);
    put32(e + 8, written[i].offset);
    put32(e + 12, written[i].size);
    put32(e + 16, written[i].version);
  }
  if (!area_.write(0, d, sizeof d)) res.error = "write failed";
  load();
  int good = 0;
  for (int i = 0; i < numDir_; i++) good += dirOk_[i];
  if (good < numWritten && !res.error) res.error = "corrupt download";
  res.ok = !res.error;
  return res;
}
