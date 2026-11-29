#pragma once
// Keeps railroad timetables up to date in a flash area that survives power-off.
//
// The release workflow publishes <key>.ttd files plus index.json
// ({"mnr": {"version": 20261129, "size": 274942}, ...}) under a fixed URL.
// sync() downloads the city's railroads, and its font pack (fontpack.h), when
// the index has a newer version than what's compiled in or stored; load()
// maps what's stored and hands it to agencyByKey() (see network.h) and
// fontPackByKey().
//
// Flash layout: a 4 KB directory at 0, then each timetable at a 4 KB
// boundary. The directory is written last, so a failed or interrupted
// download leaves either the old set or a consistent new one.
#include <stddef.h>
#include <stdint.h>

#include "netblob.h"
#include "provider.h"

class FlashArea {
 public:
  virtual ~FlashArea() {}
  virtual size_t size() const = 0;
  virtual bool erase(size_t offset, size_t len) = 0;  // 4 KB aligned
  virtual bool write(size_t offset, const uint8_t* data, size_t len) = 0;
  virtual bool read(size_t offset, uint8_t* data, size_t len) = 0;
  // Make [0, len) readable in place (memory-mapped flash on the device).
  virtual const uint8_t* map(size_t len) = 0;
  virtual void unmap() = 0;
};

// The last day a timetable covers (YYYYMMDD), 0 if none.
uint32_t timetableValidUntil(const NetData* net);
// Days from a to b (YYYYMMDD dates), negative if b is earlier.
int daysBetween(uint32_t a, uint32_t b);

struct SyncResult {
  bool ok = false;           // index read and everything needed is current
  int downloaded = 0;        // timetables written this time
  const char* error = nullptr;
};

class TimetableSync {
 public:
  TimetableSync(FlashArea& area, const char* baseUrl) : area_(area), baseUrl_(baseUrl) {}
  ~TimetableSync() { unload(); }

  // Map and register what's stored. Returns how many timetables were loaded
  // (font packs are registered too, not counted).
  int load();
  // Bring the city's railroads up to date (blocking; seconds to a minute).
  SyncResult sync(const char* cityKey, Fetcher& f);
  // Version stored (and loadable) for a key; 0 = none, or damaged.
  uint32_t storedVersion(const char* key) const;

  // Each timetable is valid through its last service date. A city needs new
  // ones when any of its railroads has none, or its timetable ends within
  // renewDays of today (YYYYMMDD), or its font pack isn't stored yet.
  // Until then the current ones are used.
  static bool renewalDue(const char* cityKey, uint32_t today, int renewDays);

 private:
  struct Entry {
    char key[8];
    uint32_t offset, size, version;
  };
  static const int kMaxEntries = 8;
  void unload();
  bool readDirectory(Entry* entries, int* n);

  FlashArea& area_;
  const char* baseUrl_;
  LoadedNet loaded_[kMaxEntries];
  int numLoaded_ = 0;
  Entry dir_[kMaxEntries];
  bool dirOk_[kMaxEntries] = {};  // loaded fine: a damaged one gets downloaded again
  int numDir_ = 0;
};
