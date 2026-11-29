#include "network.h"

#include "network_data.h"

using namespace net_data;

int numStations() { return kNumStations; }

StationInfo stationAt(int index) {
  const Station& s = kStations[index];
  return {s.stopId, s.distHm, s.lines, s.name, s.shortName};
}

int stationIndex(uint16_t stopId) {
  for (int i = 0; i < kNumStations; i++)
    if (kStations[i].stopId == stopId) return i;
  return -1;
}

int numLines() { return kNumLines; }
uint8_t lineRouteId(int index) { return kLines[index].routeId; }
const char* lineName(int index) { return kLines[index].name; }

const char* lineNameForRoute(uint8_t routeId) {
  for (int i = 0; i < kNumLines; i++)
    if (kLines[i].routeId == routeId) return kLines[i].name;
  return "";
}

bool queryValid(const Query& q) {
  int s = stationIndex(q.originStop);
  if (s < 0) return false;
  return q.route == 0 || (q.route <= 8 && (kStations[s].lines & (1 << (q.route - 1))));
}

uint32_t scheduleLastDate() { return kLastDate; }

namespace {
int dayTypeFor(uint32_t date, int wday, bool* guessed) {
  int lo = 0, hi = kNumDates - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    if (kDates[mid].date == date) return kDates[mid].dayType;
    if (kDates[mid].date < date) lo = mid + 1;
    else hi = mid - 1;
  }
  *guessed = true;
  return kWeekdayDefault[wday];
}
}  // namespace

ScheduleInfo addScheduled(const Query& q, time_t notBefore, Departure* out, int* n, int cap) {
  ScheduleInfo info;
  int st = stationIndex(q.originStop);
  if (st < 0) return info;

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
    int dtype = dayTypeFor(date, day.tm_wday, &guessed);
    if (guessed && date > kLastDate && offset == 0) info.pastEnd = true;
    if (guessed && date < kFirstDate) continue;  // before the timetable starts: nothing known

    int list = kStationDay[st * kNumDayTypes + dtype];
    for (uint32_t i = kListOffsets[list]; i < kListOffsets[list + 1]; i++) {
      const Event& e = kEvents[i];
      uint8_t route = e.info & 7;
      bool inbound = e.info & 8;
      if (inbound != q.inbound || (q.route && route != q.route)) continue;
      Departure d;
      d.dep = (int64_t)noon - 12 * 3600 + e.dep * 60;
      if (d.dep < notBefore) continue;
      d.arr = (int64_t)noon - 12 * 3600 + e.arr * 60;
      d.term = e.term;
      d.route = route;
      if (!insertSorted(out, n, cap, d)) break;  // list is sorted: nothing later fits either
    }
  }
  return info;
}
