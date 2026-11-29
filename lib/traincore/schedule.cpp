#include "schedule.h"

#include "schedule_data.h"

using namespace sched_data;

namespace {
// Table for a date (YYYYMMDD); weekday 0 = Sunday.
int tableFor(uint32_t date, int wday, bool* guessed) {
  int lo = 0, hi = kNumDates - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    if (kDates[mid].date == date) return kDates[mid].table;
    if (kDates[mid].date < date) lo = mid + 1;
    else hi = mid - 1;
  }
  *guessed = true;
  return kWeekdayDefault[wday];
}

bool nearExisting(const Departure* out, int n, int64_t t, int window) {
  for (int i = 0; i < n; i++) {
    int64_t d = out[i].dep - t;
    if (d < 0) d = -d;
    if (d <= window) return true;
  }
  return false;
}
}  // namespace

ScheduleInfo addScheduled(time_t notBefore, Departure* out, int* n, int cap, int dedupeSeconds) {
  ScheduleInfo info;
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
    int table = tableFor(date, day.tm_wday, &guessed);
    if (guessed && date > kLastDate && offset == 0) info.pastEnd = true;
    if (guessed && date < kFirstDate) continue;  // before the timetable starts: nothing known

    for (int i = kTableOffsets[table]; i < kTableOffsets[table + 1]; i++) {
      Departure d;
      d.dep = (int64_t)noon - 12 * 3600 + kTrips[i].dep * 60;
      d.arr = (int64_t)noon - 12 * 3600 + kTrips[i].arr * 60;
      if (d.dep < notBefore) continue;
      if (dedupeSeconds && nearExisting(out, *n, d.dep, dedupeSeconds)) continue;
      if (!insertSorted(out, n, cap, d)) break;  // list full of earlier trains
    }
  }
  return info;
}

const char* scheduleOriginName() { return kOriginName; }
const char* scheduleDestName() { return kDestName; }
