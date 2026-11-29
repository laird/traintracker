#pragma once
#include <stdint.h>
#include <time.h>

// What to watch: trains leaving one station, on one line (or any), in one direction.
struct Query {
  uint16_t originStop = 25;  // GTFS stop_id (25 = Irvington)
  uint8_t route = 1;         // GTFS route_id (1 = Hudson), 0 = any line
  bool inbound = true;       // true = toward Grand Central / NYC
};

// One train leaving the origin station.
struct Departure {
  int64_t dep = 0;      // unix time it leaves the origin
  int64_t arr = 0;      // unix time it reaches its last stop
  uint8_t term = 0xFF;  // station index (net_data::kStations) of its last stop, 0xFF = unknown
  uint8_t route = 0;    // GTFS route_id
  bool live = false;    // true = from the real-time feed, false = timetable
  char trip[16] = {0};  // GTFS trip id (live only)
};

// Insert d into list (sorted by dep, size *n, capacity cap). If full, the
// latest departure is dropped. Returns false if d was not kept.
bool insertSorted(Departure* list, int* n, int cap, const Departure& d);
