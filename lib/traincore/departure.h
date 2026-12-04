#pragma once
#include <stdint.h>
#include <time.h>

// What to watch: trains leaving one station of one railroad, on one line
// (or any), in one direction. Stored as ids so settings survive timetable
// updates.
struct Query {
  char agency[8] = "mnr";  // "mnr", "lirr", "njt", "mbta"
  char stop[24] = "25";    // GTFS stop_id of the station (25 = Irvington)
  char route[24] = "1";    // GTFS route_id, "" = any line (1 = Hudson)
  bool inbound = true;     // timetable providers: toward the city (NYC / Boston)
  char stopName[48] = "";  // search providers: the stop's name as picked on the setup page
  char dir[32] = "";       // search providers: direction/platform filter, "" = any
  char routeName[32] = ""; // railroads: the line's name as picked ("Northeast Corridor"), so the
                           // choice survives a railroad renumbering its routes in a new timetable
};

// One train leaving the origin station.
struct Departure {
  int64_t dep = 0;      // unix time it leaves the origin (live: expected time)
  int64_t arr = 0;      // unix time it reaches its last stop, 0 = unknown
  uint8_t term = 0xFF;  // station index of its last stop, 0xFF = unknown
  int8_t line = -1;     // line index in the railroad's table, -1 = unknown
  bool live = false;    // true = from live data, false = timetable
  char trip[40] = {0};  // trip id (live only)
  char dest[20] = {0};  // where it's going, for display ("GCT", "Babylon")
  char routeLabel[8] = {0};  // bus route number etc. ("73", "SL1"); "" for trains
  uint32_t color = 0;        // line color, kHasColor | 0xRRGGBB, set by the city's provider (0 = unknown;
                             // railroads' come from their timetable's line, GTFS route_color)
  static const uint32_t kHasColor = 0x1000000;
  // Live only, at the origin station:
  int32_t delaySec = 0;   // > 0 = running late
  char track[4] = {0};    // platform track, if announced
  char status[16] = {0};  // railroad's own status: "On-Time", "Late", "Bus", "All aboard" ...
  bool cancelled = false; // the live data says this train won't run (or won't stop here): kept
                          // so the screen can say so, then dropped

  // At least `minutes` behind schedule (0 = never counts as late).
  bool lateBy(int minutes) const { return minutes > 0 && delaySec >= minutes * 60 - 30; }
  int lateMinutes() const { return (int)((delaySec + 30) / 60); }
  bool bus() const { return status[0] == 'B' && status[1] == 'u' && status[2] == 's'; }
};

// Insert d into list (sorted by dep, size *n, capacity cap). If full, the
// latest departure is dropped. Returns false if d was not kept.
bool insertSorted(Departure* list, int* n, int cap, const Departure& d);
