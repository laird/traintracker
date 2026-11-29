// Downloaded timetables: fetch from the published index, store in flash,
// survive power-off, and never replace good data with a bad download.
#include "../helpers/helpers.h"
#include "fontpack.h"
#include "timetable_sync.h"

// NOR flash in RAM: erase sets 0xFF, writes can only clear bits; contents
// persist across "reboots" (new TimetableSync objects).
struct RamFlash : FlashArea {
  std::vector<uint8_t> mem;
  int erases = 0;
  explicit RamFlash(size_t n) : mem(n, 0xFF) {}
  size_t size() const override { return mem.size(); }
  bool erase(size_t off, size_t len) override {
    if (off % 4096 || len % 4096 || off + len > mem.size()) return false;
    memset(mem.data() + off, 0xFF, len);
    erases++;
    return true;
  }
  bool write(size_t off, const uint8_t* d, size_t len) override {
    if (off + len > mem.size()) return false;
    for (size_t i = 0; i < len; i++) mem[off + i] &= d[i];
    return true;
  }
  bool read(size_t off, uint8_t* d, size_t len) override {
    if (off + len > mem.size()) return false;
    memcpy(d, mem.data() + off, len);
    return true;
  }
  const uint8_t* map(size_t len) override { return len <= mem.size() ? mem.data() : nullptr; }
  void unmap() override {}
};

static const char* kBase = "https://example.test/timetables/";

// The recorded MBTA timetable, re-stamped as a newer version.
static std::vector<uint8_t> blobWithVersion(uint32_t v) {
  std::vector<uint8_t> b = readFile("test/data/mbta.ttd");
  b[8] = v;
  b[9] = v >> 8;
  b[10] = v >> 16;
  b[11] = v >> 24;
  return b;
}

static std::vector<uint8_t> indexFor(uint32_t version, size_t size) {
  char json[200];
  snprintf(json, sizeof json, R"({"mbta":{"version":%u,"size":%zu},"tfl-not-a-railroad":{"version":1,"size":1}})",
           version, size);
  return text(json);
}

void test_first_download_then_up_to_date() {
  uint32_t newer = builtinVersion("mbta") + 7;
  std::vector<uint8_t> blob = blobWithVersion(newer);
  RamFlash flash(1536 * 1024);
  MockFetcher f;
  f.on("index.json", indexFor(newer, blob.size()));
  f.on("mbta.ttd", blob);
  {
    TimetableSync sync(flash, kBase);
    TEST_ASSERT_EQUAL(0, sync.load());  // empty flash
    SyncResult r = sync.sync("bos", f);
    TEST_ASSERT_TRUE_MESSAGE(r.ok, r.error ? r.error : "");
    TEST_ASSERT_EQUAL(1, r.downloaded);
    TEST_ASSERT_EQUAL(newer, sync.storedVersion("mbta"));
    TEST_ASSERT_EQUAL(newer, agencyByKey("mbta")->version);  // the download is in use
    // Same index again: nothing downloaded or erased.
    int erases = flash.erases;
    r = sync.sync("bos", f);
    TEST_ASSERT_TRUE(r.ok);
    TEST_ASSERT_EQUAL(0, r.downloaded);
    TEST_ASSERT_EQUAL(1, f.count("mbta.ttd"));
    TEST_ASSERT_EQUAL(erases, flash.erases);
  }
  // Power off and on: a new TimetableSync finds it in flash.
  TEST_ASSERT_EQUAL(builtinVersion("mbta"), agencyByKey("mbta")->version);  // unloaded with the old object
  TimetableSync reboot(flash, kBase);
  TEST_ASSERT_EQUAL(1, reboot.load());
  TEST_ASSERT_EQUAL(newer, agencyByKey("mbta")->version);
  const NetData& d = *agencyByKey("mbta");
  TEST_ASSERT_EQUAL_STRING("South Station", d.stations[stationIndex(d, "place-sstat")].name);
}

void test_not_newer_than_builtin_is_skipped() {
  RamFlash flash(1536 * 1024);
  MockFetcher f;
  f.on("index.json", indexFor(builtinVersion("mbta"), 1000));
  TimetableSync sync(flash, kBase);
  SyncResult r = sync.sync("bos", f);
  TEST_ASSERT_TRUE(r.ok);
  TEST_ASSERT_EQUAL(0, r.downloaded);
  TEST_ASSERT_EQUAL(0, f.count(".ttd"));
  TEST_ASSERT_EQUAL(0, flash.erases);
  // Another city's railroads aren't touched either.
  r = sync.sync("lon", f);
  TEST_ASSERT_TRUE(r.ok);
  TEST_ASSERT_EQUAL(0, f.count(".ttd"));
}

void test_bad_downloads_change_nothing_usable() {
  uint32_t newer = builtinVersion("mbta") + 7;
  std::vector<uint8_t> blob = blobWithVersion(newer);
  // Truncated: shorter than the index says.
  {
    RamFlash flash(1536 * 1024);
    MockFetcher f;
    f.on("index.json", indexFor(newer, blob.size()));
    f.on("mbta.ttd", std::vector<uint8_t>(blob.begin(), blob.begin() + blob.size() / 2));
    TimetableSync sync(flash, kBase);
    SyncResult r = sync.sync("bos", f);
    TEST_ASSERT_FALSE(r.ok);
    TEST_ASSERT_EQUAL(0, r.downloaded);
    TEST_ASSERT_EQUAL(builtinVersion("mbta"), agencyByKey("mbta")->version);  // compiled-in still used
    TimetableSync reboot(flash, kBase);
    TEST_ASSERT_EQUAL(0, reboot.load());
  }
  // Offline: nothing erased.
  {
    RamFlash flash(1536 * 1024);
    MockFetcher f;
    f.on("index.json", {}, -1);
    TimetableSync sync(flash, kBase);
    SyncResult r = sync.sync("bos", f);
    TEST_ASSERT_FALSE(r.ok);
    TEST_ASSERT_EQUAL_STRING("offline", r.error);
    TEST_ASSERT_EQUAL(0, flash.erases);
  }
  // Too big for the flash area.
  {
    RamFlash flash(64 * 1024);
    MockFetcher f;
    f.on("index.json", indexFor(newer, blob.size()));
    f.on("mbta.ttd", blob);
    TimetableSync sync(flash, kBase);
    SyncResult r = sync.sync("bos", f);
    TEST_ASSERT_EQUAL_STRING("no room", r.error);
    TEST_ASSERT_EQUAL(0, flash.erases);
  }
}

void test_corrupted_flash_is_ignored() {
  uint32_t newer = builtinVersion("mbta") + 7;
  std::vector<uint8_t> blob = blobWithVersion(newer);
  RamFlash flash(1536 * 1024);
  MockFetcher f;
  f.on("index.json", indexFor(newer, blob.size()));
  f.on("mbta.ttd", blob);
  {
    TimetableSync sync(flash, kBase);
    TEST_ASSERT_TRUE(sync.sync("bos", f).ok);
  }
  flash.mem[4096 + 200] ^= 0xFF;  // damage the stored timetable's header
  flash.mem[4096 + 108] = 0xEE;
  TimetableSync reboot(flash, kBase);
  TEST_ASSERT_EQUAL(0, reboot.load());
  TEST_ASSERT_EQUAL(builtinVersion("mbta"), agencyByKey("mbta")->version);
  // The next sync repairs it.
  SyncResult r = reboot.sync("bos", f);
  TEST_ASSERT_TRUE(r.ok);
  TEST_ASSERT_EQUAL(newer, agencyByKey("mbta")->version);
}

void test_used_until_it_expires() {
  TEST_ASSERT_EQUAL(1, daysBetween(20261231, 20270101));
  TEST_ASSERT_EQUAL(-59, daysBetween(20270301, 20270101));
  TEST_ASSERT_EQUAL(366, daysBetween(20280101, 20290101));  // leap year
  uint32_t mbtaUntil = timetableValidUntil(agencyByKey("mbta"));
  uint32_t nycUntil = timetableValidUntil(agencyByKey("lirr"));  // the earliest-ending NYC railroad here
  TEST_ASSERT_GREATER_THAN(20261200, mbtaUntil);
  // (Each city's font pack is in place: see test_font_packs for that part.)
  FontPack dummy;
  registerFontPack("fnt-us", dummy);
  registerFontPack("fnt-uk", dummy);
  // Well before the end: keep using it.
  TEST_ASSERT_FALSE(TimetableSync::renewalDue("bos", 20261129, 3));
  // Within 3 days of the end, or past it: time for the new one.
  TEST_ASSERT_TRUE(TimetableSync::renewalDue("bos", mbtaUntil - 1, 3));
  TEST_ASSERT_TRUE(TimetableSync::renewalDue("bos", 20270601, 3));
  TEST_ASSERT_FALSE(TimetableSync::renewalDue("nyc", 20261129, 3));
  TEST_ASSERT_TRUE(TimetableSync::renewalDue("nyc", nycUntil, 3));
  // London has no timetables to renew.
  TEST_ASSERT_FALSE(TimetableSync::renewalDue("lon", 20990101, 3));
}

// London has no railroad timetables, but its font pack (Railway) is fetched
// the same way, kept across power-off, and checked before it's ever drawn.
void test_font_packs() {
  std::vector<uint8_t> pack = readFile("test/data/fnt-uk.ttd");
  FontPack f;
  TEST_ASSERT_TRUE(parseFontPack(pack.data(), pack.size(), &f));
  TEST_ASSERT_EQUAL(1, f.version);
  for (int i = 0; i < kNumFontRoles; i++) {
    TEST_ASSERT_NOT_NULL(f.font[i]);
    TEST_ASSERT_GREATER_THAN(1000, f.len[i]);
  }
  // Damaged packs are refused: truncated, a font's offset out of range, a glyph table that lies.
  TEST_ASSERT_FALSE(parseFontPack(pack.data(), pack.size() - 1, &f));
  std::vector<uint8_t> bad = pack;
  bad[20] = 0xFF, bad[21] = 0xFF, bad[22] = 0xFF;  // length of font 0
  TEST_ASSERT_FALSE(parseFontPack(bad.data(), bad.size(), &f));
  bad = pack;
  uint32_t off0 = bad[16] | bad[17] << 8 | bad[18] << 16;
  bad[off0 + 24 + 4 + 3] = 250, bad[off0 + 24 + 8 + 3] = 250;  // first glyph: 250x250 px
  TEST_ASSERT_FALSE(parseFontPack(bad.data(), bad.size(), &f));
  TEST_ASSERT_EQUAL(0, fontPackVersion((const uint8_t*)"TTD1....", 8));

  // Not stored yet: London needs a download; published: it's fetched.
  TEST_ASSERT_TRUE(TimetableSync::renewalDue("lon", 20261129, 3));
  RamFlash flash(1536 * 1024);
  MockFetcher f2;
  char json[120];
  snprintf(json, sizeof json, R"({"fnt-uk":{"version":1,"size":%zu,"kind":"font"}})", pack.size());
  f2.on("index.json", text(json));
  f2.on("fnt-uk.ttd", pack);
  {
    TimetableSync sync(flash, kBase);
    SyncResult r = sync.sync("lon", f2);
    TEST_ASSERT_TRUE_MESSAGE(r.ok, r.error ? r.error : "");
    TEST_ASSERT_EQUAL(1, r.downloaded);
    TEST_ASSERT_NOT_NULL(fontPackByKey("fnt-uk"));
    TEST_ASSERT_NULL(fontPackByKey("fnt-us"));  // only this city's
    TEST_ASSERT_FALSE(TimetableSync::renewalDue("lon", 20261129, 3));
    TEST_ASSERT_TRUE(sync.sync("lon", f2).ok);  // current: not fetched again
    TEST_ASSERT_EQUAL(1, f2.count("fnt-uk.ttd"));
  }
  clearFontPacks();
  {
    TimetableSync reboot(flash, kBase);  // power cycle: still there
    reboot.load();
    const FontPack* p = fontPackByKey("fnt-uk");
    TEST_ASSERT_NOT_NULL(p);
    TEST_ASSERT_EQUAL_MEMORY(pack.data() + (pack[16] | pack[17] << 8 | pack[18] << 16), p->font[0], 64);
  }
  // A damaged download is not used.
  clearFontPacks();
  RamFlash flash2(1536 * 1024);
  MockFetcher f3;
  std::vector<uint8_t> corrupt = pack;
  corrupt[20] = 0xFF, corrupt[21] = 0xFF, corrupt[22] = 0xFF;
  f3.on("index.json", text(json));
  f3.on("fnt-uk.ttd", corrupt);
  TimetableSync sync3(flash2, kBase);
  SyncResult r = sync3.sync("lon", f3);
  TEST_ASSERT_FALSE(r.ok);
  TEST_ASSERT_NULL(fontPackByKey("fnt-uk"));
}

void setUp() {}
void tearDown() {
  clearDownloadedNets();
  clearFontPacks();
}

int main() {
  useTimeZone("EST5EDT,M3.2.0,M11.1.0");
  UNITY_BEGIN();
  RUN_TEST(test_first_download_then_up_to_date);
  RUN_TEST(test_not_newer_than_builtin_is_skipped);
  RUN_TEST(test_bad_downloads_change_nothing_usable);
  RUN_TEST(test_corrupted_flash_is_ignored);
  RUN_TEST(test_used_until_it_expires);
  RUN_TEST(test_font_packs);
  return UNITY_END();
}
