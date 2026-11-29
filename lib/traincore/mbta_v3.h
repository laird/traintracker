#pragma once
// MBTA V3 API (https://api-v3.mbta.com) predictions for one station: small
// JSON (~5-10 KB) instead of the 570 KB all-modes GTFS-realtime feed.
// No API key needed at our rate (2 requests/minute; the keyless limit is 20).
#include <stddef.h>
#include <stdint.h>

#include "departure.h"
#include "gtfs_rt.h"  // ByteSource
#include "network.h"

// Build the predictions URL for the query (station, line, direction).
bool mbtaPredictionsUrl(const Resolved& q, char* out, size_t cap);

struct MbtaResult {
  bool ok = false;
  const char* error = nullptr;
  int predictions = 0;  // in the response
};

// Parse a predictions response. Departures at or after notBefore are merged
// into out (sorted, <= cap).
MbtaResult parseMbtaPredictions(ByteSource& src, const Resolved& q, int64_t notBefore, Departure* out, int* n,
                                int cap);

// "2026-11-29T09:53:00-05:00" -> unix time; 0 if it can't be parsed.
int64_t parseIso8601(const char* s);
