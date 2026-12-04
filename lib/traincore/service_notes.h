#pragma once
// Line-wide service news riders need before leaving: delays, suspensions,
// buses replacing trains, stops skipped. Each city module gets them from its
// own source and hands over the ones that concern the rider's station and
// line; the screen shows the most important one, alternating with the board.
//
//   MTA (Metro-North, LIRR)  GTFS-realtime alerts feeds ("Buses replace trains between ...")
//   NJ Transit               its GTFS-realtime alerts (besides single-train cancellations)
//   MBTA                     the V3 API's alerts (effect: DELAY, SHUTTLE, SUSPENSION ...)
//   TfL                      each line's status ("Minor Delays", "Part Suspended")
#include <stddef.h>
#include <stdint.h>

#include "gtfs_rt.h"
#include "network.h"

struct ServiceNote {
  char title[20] = "";  // "Delays", "Buses", "Part Suspended"
  char line[28] = "";   // what it's about: "Harlem line", "Victoria"
  char text[120] = "";  // the system's own words, shortened: "Buses replace trains between ..."
  int priority = 0;     // higher first: 5 suspended ... 2 minor change
};

// Service notes kept by a provider: refreshed every few minutes with the
// live data; a failed refresh keeps the last ones (for up to 20 minutes).
struct NoteList {
  static const int kCap = 4;
  ServiceNote list[kCap];
  int n = 0;
  int64_t fetchedAt = 0;  // last attempt
  int64_t goodAt = 0;     // last success
  bool due(int everySec) const;
  int get(const ServiceNote** out) const;
};

// A title and priority for an alert's text, from what it says; false if it's
// nothing a rider needs before leaving (extra trains, holiday schedules,
// elevators), or about one train (the live data shows that train itself).
bool noteFromText(const char* text, ServiceNote* out);

// Does a GTFS-realtime alert concern this station and line? Alerts naming
// stations count only at those stations; others by route (any line through
// the station when none is chosen).
bool alertConcerns(const GtfsAlert& a, const Resolved& r);

// Add to a list kept in priority order (at most cap; duplicates dropped).
void addNote(ServiceNote* list, int* n, int cap, const ServiceNote& note);

// Copy src into dst, cut at a word boundary with "..." if it doesn't fit.
void shortenText(char* dst, size_t cap, const char* src);
