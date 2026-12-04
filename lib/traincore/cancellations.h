#pragma once
// Cancelled trains, from a railroad's service alerts.
//
// NJ Transit's live feed only has trains that have left their first station,
// so a train cancelled before it starts would still be shown from the
// timetable. Its alerts say so in words, without a trip id:
//
//   "NEC train #3961, the 6:37 PM departure from Penn Station New York,
//    scheduled to arrive in Trenton at 7:58 PM, is canceled due to equipment
//    availability."
//   "ACRL train #4634, the 8:34 PM arrival to Philadelphia 30th St is cancelled ..."
//
// A train is pinned down by its line, its last stop and when it gets there,
// which is what the timetable keeps for every departure: so the tracker can
// tell which departure from your station is that train. When an alert only
// gives where and when the train starts, the timetable at that station
// supplies the rest.
#include <stdint.h>

#include "departure.h"
#include "gtfs_rt.h"
#include "network.h"

struct Cancellation {
  char train[8] = "";       // "3961"
  int line = -1;            // the timetable's line, -1 if unknown
  int term = -1;            // its last stop (station index)
  int64_t termArr = 0;      // when it gets there (unix time)
  char reason[48] = "";     // "equipment availability"
  int64_t until = 0;        // the alert's end (0 = open)
};

// Read a cancellation from one alert, using the railroad's timetable for
// station names, lines and (if the alert gives only where and when the train
// starts) the rest of the trip. False if the alert isn't a cancellation of
// one train, or can't be placed.
bool parseCancellation(const GtfsAlert& a, const NetData& net, Cancellation* out);

// The cancellation that departure d (from any station) belongs to, or nullptr.
const Cancellation* findCancellation(const Departure& d, const Cancellation* list, int n);
