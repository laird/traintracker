#pragma once
#include "departure.h"

// Live departures from the MTA GTFS-realtime feed.
struct LiveData {
  static const int kCap = 12;
  Departure trains[kCap];
  int count = 0;
  time_t fetchedAt = 0;  // wall-clock time of the last good fetch (0 = never)
  char error[40] = "";   // last failure, "" if the last fetch worked
};

// Download and decode the feed (blocking, ~1-3 s). On success replaces
// live.trains. If the clock is not set yet, sets it from the feed and
// returns false so the caller can fetch again with the right cutoff.
bool fetchLive(const Query& q, LiveData& live);
