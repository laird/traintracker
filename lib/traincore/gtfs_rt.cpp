#include "gtfs_rt.h"

#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include <initializer_list>

#include "network.h"

// Field numbers from gtfs-realtime.proto.
namespace {
enum : uint32_t {
  kFeedHeader = 1, kFeedEntity = 2,
  kHeaderTimestamp = 3,
  kEntityTripUpdate = 3,
  kTuTrip = 1, kTuStopTimeUpdate = 2,
  kTripId = 1, kTripScheduleRel = 4, kTripRouteId = 5, kTripDirectionId = 6,
  kStuArrival = 2, kStuDeparture = 3, kStuStopId = 4, kStuScheduleRel = 5,
  kStuProperties = 6,      // StopTimeProperties { 1: assigned_stop_id, 2: stop_headsign } (NJ Transit: "Track:3")
  kStuMtaRailroad = 1005,  // MTA extension: { 1: track, 2: trainStatus }
  kSteDelay = 1, kSteTime = 2,
};
enum : uint32_t { kWireVarint = 0, kWire64 = 1, kWireLen = 2, kWire32 = 5 };
const uint64_t kTripCanceled = 3;  // TripDescriptor.ScheduleRelationship.CANCELED
const uint64_t kStopSkipped = 1;   // StopTimeUpdate.ScheduleRelationship.SKIPPED
const uint32_t kUnbounded = 0xFFFFFFFFu;

class Reader {
 public:
  explicit Reader(ByteSource& s) : s_(s) {}
  uint32_t pos = 0;
  const char* error = nullptr;
  bool eof = false;  // clean end of stream seen at a field boundary

  bool fail(const char* e) {
    if (!error) error = e;
    return false;
  }

  bool byte(uint8_t* b) {
    int c = s_.read();
    if (c < 0) return fail("truncated");
    pos++;
    *b = (uint8_t)c;
    return true;
  }

  bool varint(uint64_t* v) {
    *v = 0;
    for (int shift = 0; shift < 64; shift += 7) {
      uint8_t b;
      if (!byte(&b)) return false;
      *v |= (uint64_t)(b & 0x7F) << shift;
      if (!(b & 0x80)) return true;
    }
    return fail("bad varint");
  }

  // Reads a field key. Returns false at `end` (or at clean EOF when unbounded).
  bool key(uint32_t end, uint32_t* field, uint32_t* wire) {
    if (pos >= end) return false;
    uint64_t k;
    if (end == kUnbounded) {
      int c = s_.read();
      if (c < 0) { eof = true; return false; }
      pos++;
      k = (uint64_t)c & 0x7F;
      if (c & 0x80) {
        uint64_t rest;
        if (!varint(&rest)) return false;
        k |= rest << 7;
      }
    } else if (!varint(&k)) {
      return false;
    }
    *field = (uint32_t)(k >> 3);
    *wire = (uint32_t)(k & 7);
    return true;
  }

  bool length(uint32_t end, uint32_t* subEnd) {
    uint64_t len;
    if (!varint(&len)) return false;
    if (len > 0x7FFFFFFF || (end != kUnbounded && pos + len > end)) return fail("bad length");
    *subEnd = pos + (uint32_t)len;
    return true;
  }

  bool skipTo(uint32_t end) {
    uint8_t b;
    while (pos < end)
      if (!byte(&b)) return false;
    return true;
  }

  bool skip(uint32_t wire, uint32_t end) {
    uint64_t v;
    uint32_t sub;
    switch (wire) {
      case kWireVarint: return varint(&v);
      case kWire64: return skipTo(pos + 8);
      case kWire32: return skipTo(pos + 4);
      case kWireLen: return length(end, &sub) && skipTo(sub);
      default: return fail("unsupported wire type");
    }
  }

  // Length-delimited string into buf (truncated to cap-1, always terminated).
  bool string(uint32_t end, char* buf, size_t cap) {
    uint32_t sub;
    if (!length(end, &sub)) return false;
    size_t i = 0;
    while (pos < sub) {
      uint8_t b;
      if (!byte(&b)) return false;
      if (i + 1 < cap) buf[i++] = (char)b;
    }
    buf[i] = 0;
    return true;
  }

 private:
  ByteSource& s_;
};

const int kMaxStops = 64;  // longest trips here have ~40 stops

struct TripState {
  char tripId[40];
  int8_t line;     // -1 = unknown route
  int8_t direction;  // GTFS direction_id, -1 = not given
  bool canceled;
  int16_t origin;  // station index we're watching (input)
  int32_t originDelay;
  char originTrack[4];
  char originStatus[16];
  int numStops;
  struct {
    int16_t station;  // index into the station table, -1 if unknown
    int64_t time;     // departure (or arrival) time
    int64_t arrival;  // arrival (or departure) time
  } stops[kMaxStops];
};

// StopTimeEvent -> time (0 if absent) and delay (seconds, 0 if absent).
bool parseEvent(Reader& r, uint32_t end, int64_t* time, int32_t* delay) {
  uint32_t f, w;
  while (r.key(end, &f, &w)) {
    if ((f == kSteTime || f == kSteDelay) && w == kWireVarint) {
      uint64_t v;
      if (!r.varint(&v)) return false;
      if (f == kSteTime) *time = (int64_t)v;
      else *delay = (int32_t)(int64_t)v;  // int32: negatives are sign-extended varints
    } else if (!r.skip(w, end)) {
      return false;
    }
  }
  return !r.error;
}

// MTA railroad extension: track and train status strings. The feed may
// repeat the extension; the first non-empty value of each wins.
bool parseMtaRailroad(Reader& r, uint32_t end, char (&track)[4], char (&status)[16]) {
  char tr[sizeof track] = {0}, st[sizeof status] = {0};
  uint32_t f, w;
  while (r.key(end, &f, &w)) {
    bool ok;
    if (f == 1 && w == kWireLen) ok = r.string(end, tr, sizeof tr);
    else if (f == 2 && w == kWireLen) ok = r.string(end, st, sizeof st);
    else ok = r.skip(w, end);
    if (!ok) return false;
  }
  if (!track[0]) memcpy(track, tr, sizeof tr);
  if (!status[0]) memcpy(status, st, sizeof st);
  return !r.error;
}

// StopTimeProperties: NJ Transit gives the track as stop_headsign "Track:3"
// (and "Track:" with nothing until it's announced).
bool parseStopProperties(Reader& r, uint32_t end, char (&track)[4]) {
  char headsign[24] = {0};
  uint32_t f, w;
  while (r.key(end, &f, &w)) {
    bool ok = f == 2 && w == kWireLen ? r.string(end, headsign, sizeof headsign) : r.skip(w, end);
    if (!ok) return false;
  }
  if (!strncmp(headsign, "Track:", 6) && !track[0]) {
    const char* p = headsign + 6;
    while (*p == ' ') p++;
    snprintf(track, sizeof track, "%s", p);
  }
  return !r.error;
}

bool parseStopTimeUpdate(Reader& r, uint32_t end, const NetData& net, TripState* t) {
  char stopId[24] = {0}, track[4] = {0}, status[16] = {0};
  int64_t arr = 0, dep = 0;
  int32_t arrDelay = 0, depDelay = 0;
  uint64_t rel = 0;
  uint32_t f, w, sub;
  while (r.key(end, &f, &w)) {
    bool ok;
    if (f == kStuStopId && w == kWireLen) ok = r.string(end, stopId, sizeof stopId);
    else if (f == kStuArrival && w == kWireLen) ok = r.length(end, &sub) && parseEvent(r, sub, &arr, &arrDelay);
    else if (f == kStuDeparture && w == kWireLen) ok = r.length(end, &sub) && parseEvent(r, sub, &dep, &depDelay);
    else if (f == kStuScheduleRel && w == kWireVarint) ok = r.varint(&rel);
    else if (f == kStuMtaRailroad && w == kWireLen)
      ok = r.length(end, &sub) && parseMtaRailroad(r, sub, track, status);
    else if (f == kStuProperties && w == kWireLen)
      ok = r.length(end, &sub) && parseStopProperties(r, sub, track);
    else ok = r.skip(w, end);
    if (!ok) return false;
  }
  if (r.error) return false;
  if (rel == kStopSkipped || !(dep || arr) || t->numStops == kMaxStops) return true;
  auto& s = t->stops[t->numStops++];
  s.station = (int16_t)stationIndex(net, stopId);
  s.time = dep ? dep : arr;
  s.arrival = arr ? arr : dep;
  if (s.station == t->origin && t->origin >= 0) {
    t->originDelay = dep ? depDelay : arrDelay;
    memcpy(t->originTrack, track, sizeof track);
    memcpy(t->originStatus, status, sizeof status);
  }
  return true;
}

bool parseTrip(Reader& r, uint32_t end, const NetData& net, TripState* t) {
  uint32_t f, w;
  while (r.key(end, &f, &w)) {
    bool ok;
    uint64_t v = 0;
    if (f == kTripId && w == kWireLen) {
      ok = r.string(end, t->tripId, sizeof t->tripId);
    } else if (f == kTripScheduleRel && w == kWireVarint) {
      ok = r.varint(&v);
      if (v == kTripCanceled) t->canceled = true;
    } else if (f == kTripDirectionId && w == kWireVarint) {
      ok = r.varint(&v);
      t->direction = (int8_t)(v & 1);
    } else if (f == kTripRouteId && w == kWireLen) {
      char route[24];
      ok = r.string(end, route, sizeof route);
      t->line = (int8_t)lineIndex(net, route);
    } else {
      ok = r.skip(w, end);
    }
    if (!ok) return false;
  }
  return !r.error;
}

bool parseTripUpdate(Reader& r, uint32_t end, const NetData& net, TripState* t) {
  uint32_t f, w, sub;
  while (r.key(end, &f, &w)) {
    bool ok;
    if (f == kTuTrip && w == kWireLen) ok = r.length(end, &sub) && parseTrip(r, sub, net, t);
    else if (f == kTuStopTimeUpdate && w == kWireLen)
      ok = r.length(end, &sub) && parseStopTimeUpdate(r, sub, net, t);
    else ok = r.skip(w, end);
    if (!ok) return false;
  }
  return !r.error;
}

// Which way is the trip going at the origin? The feed's direction_id if it
// has one; else which of the timetable's "comes after on inbound/outbound
// trips" sets holds the next (then the last) stop; else straight-line distance.
bool tripInbound(const TripState& t, const NetData& net, int o, int next, int last) {
  if (t.direction >= 0) return t.direction == net.inboundDirectionId;
  int origin = t.stops[o].station;
  for (int i : {next, last}) {
    int s = t.stops[i].station;
    bool in = followsOn(net, origin, s, true), out = followsOn(net, origin, s, false);
    if (in != out) return in;
  }
  return net.stations[t.stops[next].station].distHm < net.stations[origin].distHm;
}

// Does the trip leave the query's station, on its line, in its direction?
bool matchTrip(const TripState& t, const Resolved& q, Departure* d) {
  if (q.line >= 0 && t.line != q.line) return false;
  int o = -1;
  for (int i = 0; i < t.numStops; i++)
    if (t.stops[i].station == q.station) { o = i; break; }
  if (o < 0) return false;
  // Next stop = earliest later time (stop order in the feed is not trusted); last stop = latest.
  int next = -1, last = o;
  for (int i = 0; i < t.numStops; i++) {
    if (t.stops[i].station < 0 || i == o) continue;
    int64_t ti = t.stops[i].time;
    if (ti > t.stops[o].time && (next < 0 || ti < t.stops[next].time)) next = i;
    if (ti > t.stops[last].time) last = i;
  }
  if (next < 0) return false;  // the train ends here
  // Already gone, according to the railroad's own status.
  if (!strcmp(t.originStatus, "Departed")) return false;
  if (tripInbound(t, *q.net, o, next, last) != q.inbound) return false;
  d->dep = t.stops[o].time;
  d->arr = t.stops[last].arrival;
  d->term = (uint8_t)t.stops[last].station;
  d->line = t.line;
  d->live = true;
  memcpy(d->trip, t.tripId, sizeof d->trip);
  strncpy(d->dest, q.net->stations[d->term].shortName, sizeof d->dest - 1);
  d->delaySec = t.originDelay;
  memcpy(d->track, t.originTrack, sizeof d->track);
  memcpy(d->status, t.originStatus, sizeof d->status);
  // Called off (the trip, or by its status): kept, marked, for the screen to explain.
  d->cancelled = t.canceled || !strncmp(t.originStatus, "Cancel", 6);
  return true;
}

bool alreadyListed(const Departure* list, int n, const char* trip) {
  for (int i = 0; i < n; i++)
    if (list[i].live && strcmp(list[i].trip, trip) == 0) return true;
  return false;
}
}  // namespace

bool insertSorted(Departure* list, int* n, int cap, const Departure& d) {
  int i = *n;
  if (i == cap) {
    if (cap == 0 || d.dep >= list[cap - 1].dep) return false;
    i = cap - 1;
  } else {
    (*n)++;
  }
  while (i > 0 && list[i - 1].dep > d.dep) {
    list[i] = list[i - 1];
    i--;
  }
  list[i] = d;
  return true;
}

GtfsRtResult parseGtfsRt(ByteSource& src, uint32_t length, const Resolved& q, int64_t notBefore,
                         Departure* out, int* n, int cap) {
  GtfsRtResult res;
  Reader r(src);
  const uint32_t end = length ? length : kUnbounded;
  static TripState t;  // ~1.7 KB: keep it off the (small) task stack
  uint32_t f, w, sub;

  while (r.key(end, &f, &w)) {
    if (f == kFeedHeader && w == kWireLen) {
      if (!r.length(end, &sub)) break;
      uint32_t hf, hw;
      while (r.key(sub, &hf, &hw)) {
        if (hf == kHeaderTimestamp && hw == kWireVarint) {
          if (!r.varint(&res.feedTimestamp)) break;
        } else if (!r.skip(hw, sub)) {
          break;
        }
      }
    } else if (f == kFeedEntity && w == kWireLen) {
      if (!r.length(end, &sub)) break;
      uint32_t ef, ew, tuEnd;
      while (r.key(sub, &ef, &ew)) {
        if (ef == kEntityTripUpdate && ew == kWireLen && q.ok()) {
          if (!r.length(sub, &tuEnd)) break;
          memset(&t, 0, sizeof t);
          t.origin = (int16_t)q.station;
          t.line = -1;
          t.direction = -1;
          if (!parseTripUpdate(r, tuEnd, *q.net, &t)) break;
          res.tripsSeen++;
          Departure d;
          if (matchTrip(t, q, &d)) {
            res.matched++;
            if (d.dep >= notBefore && !alreadyListed(out, *n, d.trip)) insertSorted(out, n, cap, d);
          }
        } else if (!r.skip(ew, sub)) {
          break;
        }
      }
    } else if (!r.skip(w, end)) {
      break;
    }
    if (r.error) break;
  }

  if (!r.error && length && r.pos != length) r.fail("short body");
  res.error = r.error;
  res.ok = !r.error && res.feedTimestamp != 0;
  if (!r.error && !res.feedTimestamp) res.error = "no header";
  return res;
}

namespace {
// TranslatedString { repeated Translation translation = 1 { text = 1; language = 2; } }: the first text.
bool parseTranslated(Reader& r, uint32_t end, char* out, size_t cap) {
  uint32_t f, w, sub;
  while (r.key(end, &f, &w)) {
    bool ok;
    if (f == 1 && w == kWireLen && !out[0]) {
      ok = r.length(end, &sub);
      uint32_t tf, tw;
      while (ok && r.key(sub, &tf, &tw)) {
        ok = tf == 1 && tw == kWireLen ? r.string(sub, out, cap) : r.skip(tw, sub);
      }
    } else {
      ok = r.skip(w, end);
    }
    if (!ok) return false;
  }
  return !r.error;
}

// Alert { active_period = 1 { start = 1; end = 2; }, informed_entity = 5 { route_id = 2; },
//         effect = 7, header_text = 10, description_text = 11 }
bool parseAlert(Reader& r, uint32_t end, GtfsAlert* a) {
  uint32_t f, w, sub;
  bool havePeriod = false;
  while (r.key(end, &f, &w)) {
    bool ok = true;
    if (f == 1 && w == kWireLen) {
      ok = r.length(end, &sub);
      uint32_t pf, pw;
      uint64_t v;
      int64_t period[2] = {0, 0};
      while (ok && r.key(sub, &pf, &pw)) {
        if ((pf == 1 || pf == 2) && pw == kWireVarint) {
          ok = r.varint(&v);
          if (ok) period[pf - 1] = (int64_t)v;
        } else {
          ok = r.skip(pw, sub);
        }
      }
      if (!havePeriod) a->start = period[0], a->end = period[1];
      if (a->numPeriods < 6) a->periods[a->numPeriods][0] = period[0], a->periods[a->numPeriods++][1] = period[1];
      havePeriod = true;
    } else if (f == 5 && w == kWireLen) {
      ok = r.length(end, &sub);
      uint32_t ef, ew;
      while (ok && r.key(sub, &ef, &ew)) {
        if (ef == 2 && ew == kWireLen && a->numRoutes < 4) {
          char id[24];
          ok = r.string(sub, id, sizeof id);
          bool dup = false;
          for (int i = 0; i < a->numRoutes; i++) dup |= !strcmp(a->routes[i], id);
          if (ok && !dup) memcpy(a->routes[a->numRoutes++], id, sizeof id);
        } else if (ef == 5 && ew == kWireLen && a->numStops < 6) {
          char id[24];
          ok = r.string(sub, id, sizeof id);
          bool dup = false;
          for (int i = 0; i < a->numStops; i++) dup |= !strcmp(a->stops[i], id);
          if (ok && !dup) memcpy(a->stops[a->numStops++], id, sizeof id);
        } else {
          ok = r.skip(ew, sub);
        }
      }
    } else if (f == 7 && w == kWireVarint) {
      uint64_t v;
      ok = r.varint(&v);
      a->effect = (int)v;
    } else if ((f == 10 || f == 11) && w == kWireLen) {
      ok = r.length(end, &sub) && parseTranslated(r, sub, f == 10 ? a->header : a->description,
                                                   f == 10 ? sizeof a->header : sizeof a->description);
    } else {
      ok = r.skip(w, end);
    }
    if (!ok) return false;
  }
  return !r.error;
}
}  // namespace

bool parseGtfsRtAlerts(ByteSource& src, uint32_t length, void (*onAlert)(const GtfsAlert&, void*), void* ctx,
                       const char** error) {
  Reader r(src);
  const uint32_t end = length ? length : kUnbounded;
  static GtfsAlert a;
  uint32_t f, w, sub;
  bool header = false;
  while (r.key(end, &f, &w)) {
    if (f == kFeedHeader && w == kWireLen) {
      header = true;
      if (!r.skip(w, end)) break;
    } else if (f == kFeedEntity && w == kWireLen) {
      if (!r.length(end, &sub)) break;
      uint32_t ef, ew, aEnd;
      while (r.key(sub, &ef, &ew)) {
        if (ef == 5 && ew == kWireLen) {
          if (!r.length(sub, &aEnd)) break;
          a = GtfsAlert();
          if (!parseAlert(r, aEnd, &a)) break;
          onAlert(a, ctx);
        } else if (!r.skip(ew, sub)) {
          break;
        }
      }
    } else if (!r.skip(w, end)) {
      break;
    }
    if (r.error) break;
  }
  if (!r.error && length && r.pos != length) r.fail("short body");
  if (!r.error && !header) r.fail("no header");
  *error = r.error;
  return !r.error;
}
