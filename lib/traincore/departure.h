#pragma once
#include <stdint.h>
#include <time.h>

// One train from the origin station toward the destination.
struct Departure {
  int64_t dep = 0;      // unix time the train leaves the origin
  int64_t arr = 0;      // unix time it reaches the destination
  bool live = false;    // true = from the real-time feed, false = timetable
  char trip[16] = {0};  // GTFS trip id (live only)
};

// Insert d into list (sorted by dep, size *n, capacity cap). If full, the
// latest departure is dropped. Returns false if d was not kept.
bool insertSorted(Departure* list, int* n, int cap, const Departure& d);
