#include "gtfs_rt.h"

#include <string.h>

// Field numbers from gtfs-realtime.proto.
namespace {
enum : uint32_t {
  kFeedHeader = 1, kFeedEntity = 2,
  kHeaderTimestamp = 3,
  kEntityTripUpdate = 3,
  kTuTrip = 1, kTuStopTimeUpdate = 2,
  kTripId = 1, kTripScheduleRel = 4,
  kStuArrival = 2, kStuDeparture = 3, kStuStopId = 4, kStuScheduleRel = 5,
  kSteTime = 2,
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

struct TripState {
  char tripId[16];
  bool canceled;
  bool haveOrigin, haveDest;
  int64_t originDep, destArr;
};

// StopTimeEvent -> time (0 if absent).
bool parseEvent(Reader& r, uint32_t end, int64_t* time) {
  uint32_t f, w;
  while (r.key(end, &f, &w)) {
    if (f == kSteTime && w == kWireVarint) {
      uint64_t v;
      if (!r.varint(&v)) return false;
      *time = (int64_t)v;
    } else if (!r.skip(w, end)) {
      return false;
    }
  }
  return !r.error;
}

bool parseStopTimeUpdate(Reader& r, uint32_t end, const char* origin, const char* dest, TripState* t) {
  char stopId[16] = {0};
  int64_t arr = 0, dep = 0;
  uint64_t rel = 0;
  uint32_t f, w, sub;
  while (r.key(end, &f, &w)) {
    bool ok;
    if (f == kStuStopId && w == kWireLen) ok = r.string(end, stopId, sizeof stopId);
    else if (f == kStuArrival && w == kWireLen) ok = r.length(end, &sub) && parseEvent(r, sub, &arr);
    else if (f == kStuDeparture && w == kWireLen) ok = r.length(end, &sub) && parseEvent(r, sub, &dep);
    else if (f == kStuScheduleRel && w == kWireVarint) ok = r.varint(&rel);
    else ok = r.skip(w, end);
    if (!ok) return false;
  }
  if (r.error || rel == kStopSkipped) return !r.error;
  if (strcmp(stopId, origin) == 0 && (dep || arr)) {
    t->haveOrigin = true;
    t->originDep = dep ? dep : arr;
  } else if (strcmp(stopId, dest) == 0 && (arr || dep)) {
    t->haveDest = true;
    t->destArr = arr ? arr : dep;
  }
  return true;
}

bool parseTrip(Reader& r, uint32_t end, TripState* t) {
  uint32_t f, w;
  while (r.key(end, &f, &w)) {
    bool ok;
    if (f == kTripId && w == kWireLen) {
      ok = r.string(end, t->tripId, sizeof t->tripId);
    } else if (f == kTripScheduleRel && w == kWireVarint) {
      uint64_t v;
      ok = r.varint(&v);
      if (v == kTripCanceled) t->canceled = true;
    } else {
      ok = r.skip(w, end);
    }
    if (!ok) return false;
  }
  return !r.error;
}

bool parseTripUpdate(Reader& r, uint32_t end, const char* origin, const char* dest, TripState* t) {
  uint32_t f, w, sub;
  while (r.key(end, &f, &w)) {
    bool ok;
    if (f == kTuTrip && w == kWireLen) ok = r.length(end, &sub) && parseTrip(r, sub, t);
    else if (f == kTuStopTimeUpdate && w == kWireLen)
      ok = r.length(end, &sub) && parseStopTimeUpdate(r, sub, origin, dest, t);
    else ok = r.skip(w, end);
    if (!ok) return false;
  }
  return !r.error;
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

GtfsRtResult parseGtfsRt(ByteSource& src, uint32_t length, const char* origin, const char* dest,
                         int64_t notBefore, Departure* out, int* n, int cap) {
  GtfsRtResult res;
  Reader r(src);
  const uint32_t end = length ? length : kUnbounded;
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
        if (ef == kEntityTripUpdate && ew == kWireLen) {
          if (!r.length(sub, &tuEnd)) break;
          TripState t;
          memset(&t, 0, sizeof t);
          if (!parseTripUpdate(r, tuEnd, origin, dest, &t)) break;
          res.tripsSeen++;
          if (t.haveOrigin && t.haveDest && !t.canceled && t.destArr > t.originDep) {
            res.matched++;
            if (t.originDep >= notBefore && !alreadyListed(out, *n, t.tripId)) {
              Departure d;
              d.dep = t.originDep;
              d.arr = t.destArr;
              d.live = true;
              memcpy(d.trip, t.tripId, sizeof d.trip);
              insertSorted(out, n, cap, d);
            }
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
