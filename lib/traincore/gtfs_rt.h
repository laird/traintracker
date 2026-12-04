#pragma once
// Minimal streaming decoder for GTFS-realtime TripUpdates.
//
// The Metro-North feed is ~120 KB, too big to buffer comfortably on an ESP32,
// so this walks the protobuf wire format one byte at a time and keeps only
// trips leaving the query's station on its line, in its direction. Works for
// any railroad with a table in data/ (Metro-North, LIRR, ...); reads the MTA
// railroad extension (track, status) where present. No protobuf library or
// generated code is needed.
#include <stddef.h>
#include <stdint.h>

#include "departure.h"
#include "network.h"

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
  int matched = 0;             // trips matching the query (any time)
};

// Decode the feed from `src`. `length` is the body length if known, or 0 to
// read until end of stream. Matching departures at or after `notBefore` are
// merged into `out` (sorted, at most `cap`); *n is updated.
GtfsRtResult parseGtfsRt(ByteSource& src, uint32_t length, const Resolved& q, int64_t notBefore,
                         Departure* out, int* n, int cap);

// Service alerts (FeedEntity.alert), one at a time. Texts are the first
// translation (NJ Transit has one, in English), cut to fit.
struct GtfsAlert {
  int64_t start = 0, end = 0;  // first active period (0 = open)
  int64_t periods[6][2] = {};  // all active periods (up to 6): [start, end], 0 = open
  int numPeriods = 0;
  char routes[4][24] = {};     // informed_entity route_ids
  int numRoutes = 0;
  char stops[6][24] = {};      // informed_entity stop_ids
  int numStops = 0;
  int effect = 0;              // Alert.Effect (1 = NO_SERVICE), 0 if not given
  char header[320] = "";
  char description[320] = "";
  // Active at unix time t (no periods given: always).
  bool activeAt(int64_t t) const {
    if (!numPeriods) return true;
    for (int i = 0; i < numPeriods; i++)
      if ((!periods[i][0] || periods[i][0] <= t) && (!periods[i][1] || t < periods[i][1])) return true;
    return false;
  }
};
// Calls onAlert for each alert in the feed; false (and *error) if the feed is broken.
bool parseGtfsRtAlerts(ByteSource& src, uint32_t length, void (*onAlert)(const GtfsAlert&, void*), void* ctx,
                       const char** error);
