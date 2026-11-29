#pragma once
// The railroads, their stations and timetables (generated tables in data/).
#include "departure.h"
#include "netdata.h"

int numAgencies();
const NetData& agencyAt(int i);
const NetData* agencyByKey(const char* key);  // nullptr if unknown

int stationIndex(const NetData& net, const char* stopId);  // station or platform id; -1 if unknown
int lineIndex(const NetData& net, const char* routeId);    // -1 if unknown
bool stationOnLine(const NetData& net, int station, int line);

// Does `other` come after `station` on trips toward the city (inbound) /
// away from it? Both can be true where lines branch and rejoin.
bool followsOn(const NetData& net, int station, int other, bool inbound);

// A Query looked up in the tables.
struct Resolved {
  const NetData* net = nullptr;
  int station = -1;
  int line = -1;  // -1 = any
  bool inbound = true;
  bool ok() const { return net && station >= 0; }
};
Resolved resolve(const Query& q);

// True if the query names a real station served by that line.
bool queryValid(const Query& q);

struct ScheduleInfo {
  bool pastEnd = false;  // today is after the timetable's last date (guessing by weekday)
};

// Merge timetable departures for the query at or after notBefore into out
// (sorted, <= cap). Uses the C library's local time: set TZ first.
ScheduleInfo addScheduled(const Resolved& r, time_t notBefore, Departure* out, int* n, int cap);

// Where trains from this station go in each direction (on a typical weekday),
// most frequent first: station indices into out, returns how many.
int commonDestinations(const Resolved& r, bool inbound, int* out, int max);

uint32_t scheduleLastDate(const NetData& net);
