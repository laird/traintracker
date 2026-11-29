#pragma once
// Minimal streaming decoder for GTFS-realtime TripUpdates.
//
// The Metro-North feed is ~120 KB, too big to buffer comfortably on an ESP32,
// so this walks the protobuf wire format one byte at a time and keeps only
// trips that stop at `origin` and then later at `dest`. No protobuf library
// or generated code is needed.
#include <stddef.h>
#include <stdint.h>

#include "departure.h"

class ByteSource {
 public:
  virtual ~ByteSource() {}
  // Next byte (0..255), or -1 at end of stream / timeout.
  virtual int read() = 0;
};

class MemorySource : public ByteSource {
 public:
  MemorySource(const uint8_t* data, size_t len) : p_(data), end_(data + len) {}
  int read() override { return p_ < end_ ? *p_++ : -1; }

 private:
  const uint8_t* p_;
  const uint8_t* end_;
};

struct GtfsRtResult {
  bool ok = false;
  const char* error = nullptr;
  uint64_t feedTimestamp = 0;  // header.timestamp (unix seconds)
  int tripsSeen = 0;           // trip_update entities in the feed
  int matched = 0;             // trips going origin -> dest
};

// Decode the feed from `src`. `length` is the body length if known, or 0 to
// read until end of stream. Matching departures at or after `notBefore` are
// merged into `out` (sorted, at most `cap`); *n is updated.
GtfsRtResult parseGtfsRt(ByteSource& src, uint32_t length, const char* origin, const char* dest,
                         int64_t notBefore, Departure* out, int* n, int cap);
