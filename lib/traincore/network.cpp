#include "network.h"

#include <string.h>

#include <initializer_list>

// Which timetables are compiled in: a build flag per release variant
// (-D TT_BUILTIN_NYC, TT_BUILTIN_BOS, TT_BUILTIN_NONE); default: all of them.
// Anything not compiled in is downloaded (see netblob.h).
#if !defined(TT_BUILTIN_NONE) && !defined(TT_BUILTIN_NYC) && !defined(TT_BUILTIN_BOS)
#define TT_BUILTIN_NYC 1
#define TT_BUILTIN_BOS 1
#endif
#ifdef TT_BUILTIN_NYC
#include "data/lirr.h"
#include "data/mnr.h"
#include "data/njt.h"
#endif
#ifdef TT_BUILTIN_BOS
#include "data/mbta.h"
#endif

namespace {
const NetData* const kAgencies[] = {
#ifdef TT_BUILTIN_NYC
    &net_mnr::kData, &net_lirr::kData, &net_njt::kData,
#endif
#ifdef TT_BUILTIN_BOS
    &net_mbta::kData,
#endif
    nullptr};
const int kNumAgencies = sizeof kAgencies / sizeof kAgencies[0] - 1;

// Downloaded timetables, by key (newer than what's compiled in, if anything is).
const int kMaxDownloaded = 8;
const NetData* gDownloaded[kMaxDownloaded] = {};

const NetData* builtin(const char* key) {
  for (int i = 0; i < kNumAgencies; i++)
    if (!strcmp(kAgencies[i]->key, key)) return kAgencies[i];
  return nullptr;
}

struct Event {
  uint16_t dep;  // minutes after service-day midnight
  uint16_t arr;
  uint8_t term;
  uint8_t line;
  bool inbound;
};

// Walks one encoded departure list (see netdata.h).
class EventReader {
 public:
  EventReader(const uint8_t* p, const uint8_t* end) : p_(p), end_(end) {}
  bool next(Event* e) {
    if (p_ >= end_) return false;
    uint8_t d = *p_++;
    if (d == 255) {
      dep_ = (uint16_t)(p_[0] | (p_[1] << 8));
      p_ += 2;
    } else {
      dep_ += d;
    }
    e->dep = dep_;
    e->arr = dep_ + p_[0];
    e->term = p_[1];
    e->line = p_[2] & 0x7F;
    e->inbound = p_[2] & 0x80;
    p_ += 3;
    return true;
  }

 private:
  const uint8_t* p_;
  const uint8_t* end_;
  uint16_t dep_ = 0;
};

EventReader listReader(const NetData& net, int station, int dayType) {
  int list = net.stationDay[station * net.numDayTypes + dayType];
  return EventReader(net.events + net.listOffsets[list], net.events + net.listOffsets[list + 1]);
}

int dayTypeFor(const NetData& net, uint32_t date, int wday, bool* guessed) {
  int lo = 0, hi = net.numDates - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    if (net.dates[mid].date == date) return net.dates[mid].dayType;
    if (net.dates[mid].date < date) lo = mid + 1;
    else hi = mid - 1;
  }
  *guessed = true;
  return net.weekdayDefault[wday];
}

void copyStr(char* dst, size_t cap, const char* src) {
  strncpy(dst, src, cap - 1);
  dst[cap - 1] = 0;
}
}  // namespace

int numAgencies() { return kNumAgencies; }
const NetData& agencyAt(int i) { return *kAgencies[i]; }

const NetData* agencyByKey(const char* key) {
  if (!key) return nullptr;
  for (const NetData* d : gDownloaded)
    if (d && !strcmp(d->key, key)) return d;
  return builtin(key);
}

uint32_t builtinVersion(const char* key) {
  const NetData* d = builtin(key);
  return d ? d->version : 0;
}

bool useDownloadedNet(const NetData* net) {
  const NetData* b = builtin(net->key);
  if (b && b->version >= net->version) return false;  // what's compiled in is as new
  for (const NetData*& d : gDownloaded)
    if (d && !strcmp(d->key, net->key)) {
      d = net;
      return true;
    }
  for (const NetData*& d : gDownloaded)
    if (!d) {
      d = net;
      return true;
    }
  return false;
}

void clearDownloadedNets() {
  for (const NetData*& d : gDownloaded) d = nullptr;
}

int stationIndex(const NetData& net, const char* stopId) {
  if (!stopId || !*stopId) return -1;
  int lo = 0, hi = net.numStations - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    int c = strcmp(net.stations[net.stationsById[mid]].id, stopId);
    if (c == 0) return net.stationsById[mid];
    if (c < 0) lo = mid + 1;
    else hi = mid - 1;
  }
  lo = 0, hi = net.numAliases - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    int c = strcmp(net.aliases[mid].stopId, stopId);
    if (c == 0) return net.aliases[mid].station;
    if (c < 0) lo = mid + 1;
    else hi = mid - 1;
  }
  return -1;
}

// A line's id is one route_id or several joined by '|' ("10|11"); match the
// whole id (as stored in settings) or any one route_id (as live feeds send).
int lineIndex(const NetData& net, const char* routeId) {
  if (!routeId || !*routeId) return -1;
  size_t len = strlen(routeId);
  for (int i = 0; i < net.numLines; i++) {
    const char* id = net.lines[i].id;
    if (!strcmp(id, routeId)) return i;
    for (const char* p = id; *p;) {
      const char* bar = strchr(p, '|');
      size_t n = bar ? (size_t)(bar - p) : strlen(p);
      if (n == len && !strncmp(p, routeId, n)) return i;
      if (!bar) break;
      p = bar + 1;
    }
  }
  return -1;
}

bool stationOnLine(const NetData& net, int station, int line) {
  return station >= 0 && line >= 0 && (net.stations[station].lines >> line) & 1;
}

bool followsOn(const NetData& net, int station, int other, bool inbound) {
  int stride = (net.numStations + 7) / 8;
  const uint8_t* set = net.follows + (station * 2 + (inbound ? 0 : 1)) * stride;
  return (set[other / 8] >> (other % 8)) & 1;
}

Resolved resolve(const Query& q) {
  Resolved r;
  r.net = agencyByKey(q.agency);
  if (!r.net) return r;
  r.station = stationIndex(*r.net, q.stop);
  r.line = lineIndex(*r.net, q.route);
  // Railroads renumber routes now and then (NJ Transit did in Dec 2026): if
  // the saved number now means another line, follow the line by its name.
  if (q.routeName[0] && (r.line < 0 || strcmp(r.net->lines[r.line].name, q.routeName)))
    for (int i = 0; i < r.net->numLines; i++)
      if (!strcmp(r.net->lines[i].name, q.routeName)) r.line = i;
  r.inbound = q.inbound;
  return r;
}

bool queryValid(const Query& q) {
  Resolved r = resolve(q);
  if (!r.ok()) return false;
  return q.route[0] == 0 || stationOnLine(*r.net, r.station, r.line);
}

uint32_t scheduleLastDate(const NetData& net) { return net.numDates ? net.dates[net.numDates - 1].date : 0; }

ScheduleInfo addScheduled(const Resolved& r, time_t notBefore, Departure* out, int* n, int cap) {
  ScheduleInfo info;
  if (!r.ok()) return info;
  const NetData& net = *r.net;
  const uint32_t firstDate = net.numDates ? net.dates[0].date : 0, lastDate = scheduleLastDate(net);

  struct tm today;
  localtime_r(&notBefore, &today);

  // Yesterday's service runs past midnight (times > 24:00); tomorrow's covers late evening.
  for (int offset = -1; offset <= 1; offset++) {
    struct tm day = today;
    day.tm_mday += offset;
    day.tm_hour = 12;  // GTFS times count from "noon minus 12h", which is DST-safe
    day.tm_min = day.tm_sec = 0;
    day.tm_isdst = -1;
    time_t noon = mktime(&day);  // also normalises day/month/year/wday
    if (noon == (time_t)-1) continue;
    uint32_t date = (uint32_t)((day.tm_year + 1900) * 10000 + (day.tm_mon + 1) * 100 + day.tm_mday);

    bool guessed = false;
    int dtype = dayTypeFor(net, date, day.tm_wday, &guessed);
    if (guessed && date > lastDate && offset == 0) info.pastEnd = true;
    if (guessed && date < firstDate) continue;  // before the timetable starts: nothing known

    EventReader rd = listReader(net, r.station, dtype);
    Event e;
    while (rd.next(&e)) {
      if (e.inbound != r.inbound || (r.line >= 0 && e.line != r.line)) continue;
      Departure d;
      d.dep = (int64_t)noon - 12 * 3600 + e.dep * 60;
      if (d.dep < notBefore) continue;
      d.arr = (int64_t)noon - 12 * 3600 + e.arr * 60;
      d.term = e.term;
      d.line = (int8_t)e.line;
      copyStr(d.dest, sizeof d.dest, net.stations[e.term].shortName);
      if (!insertSorted(out, n, cap, d)) break;  // list is sorted: nothing later fits either
    }
  }
  return info;
}

int commonDestinations(const Resolved& r, bool inbound, int* out, int max) {
  if (!r.ok() || max <= 0) return 0;
  const NetData& net = *r.net;
  static uint16_t counts[256];
  memset(counts, 0, sizeof counts);
  // A weekday and a Saturday, so weekend-only patterns show up too.
  for (int wday : {3, 6}) {
    EventReader rd = listReader(net, r.station, net.weekdayDefault[wday]);
    Event e;
    while (rd.next(&e))
      if (e.inbound == inbound && (r.line < 0 || e.line == r.line)) counts[e.term]++;
  }
  int n = 0;
  while (n < max) {
    int best = -1;
    for (int i = 0; i < net.numStations; i++)
      if (counts[i] && (best < 0 || counts[i] > counts[best])) best = i;
    if (best < 0) break;
    out[n++] = best;
    counts[best] = 0;
  }
  return n;
}
