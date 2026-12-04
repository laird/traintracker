#pragma once
// MBTA V3 API (https://api-v3.mbta.com) predictions for one station: small
// JSON (~5-10 KB) instead of the 570 KB all-modes GTFS-realtime feed.
// No API key needed at our rate (2 requests/minute; the keyless limit is 20).
#include <stddef.h>
#include <stdint.h>

#include "departure.h"
#include "gtfs_rt.h"  // ByteSource
#include "network.h"

// Predictions URL for a stop. routes: route id(s) ("" = any, '|' or ','
// separated); routeType: "2" commuter rail, "" = any; directionId -1 = any.
bool mbtaUrl(const char* stop, const char* routes, const char* routeType, int directionId, char* out, size_t cap);

// The same for a commuter-rail query (station, line, direction).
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
// General form: net (may be null) maps route ids to lines and headsigns to
// stations; line >= 0 keeps one line; wantDirection >= 0 keeps one direction_id.
MbtaResult parseMbtaPredictions(ByteSource& src, const NetData* net, int line, int wantDirection, int64_t notBefore,
                                Departure* out, int* n, int cap);

// Service alerts for the rider's routes and stop: GET alerts?filter[route]=...
// &filter[datetime]=NOW. routes: comma-separated route ids ("CR-Worcester",
// "Red", "1"). Builds the URL; false if it doesn't fit.
bool mbtaAlertsUrl(const char* routes, char* out, size_t cap);
struct ServiceNote;
// The alerts that concern these routes at this stop (or the whole route), as
// notes, most important first. `line`: what to call it on screen ("Red Line",
// "Worcester line"). Returns how many, or -1 (and *error) for a bad reply.
int parseMbtaAlerts(ByteSource& src, const char* routes, const char* stop, const char* line, ServiceNote* out,
                    int cap, const char** error);

// "2026-11-29T09:53:00-05:00" -> unix time; 0 if it can't be parsed.
int64_t parseIso8601(const char* s);
