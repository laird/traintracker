#!/usr/bin/env python3
"""Generate lib/traincore/network_data.h from the Metro-North static GTFS feed.

The table holds every Metro-North station (name, lines, distance from Grand
Central) and every departure from every station, grouped into "day types"
(sets of dates with identical service). The device uses it:

  * to fill the station picker on the Wi-Fi setup page,
  * to tell inbound from outbound trains in the live feed (inbound = the next
    stop is closer to Grand Central),
  * as the timetable fallback when the live feed is unavailable, and beyond
    the live feed's ~6 hour window.

Usage:
    python3 tools/gen_schedule.py                  # download the current feed
    python3 tools/gen_schedule.py --zip gtfsmnr.zip

Re-run it when Metro-North publishes a new timetable (a few times a year);
the device shows "SCHED*" once the table's last date has passed.
"""
import argparse
import collections
import csv
import datetime as dt
import io
import math
import pathlib
import sys
import urllib.request
import zipfile

FEED_URL = "https://rrgtfsfeeds.s3.amazonaws.com/gtfsmnr.zip"
HUB_STOP = "1"  # Grand Central: "toward NYC" means getting closer to it
OUT = pathlib.Path(__file__).resolve().parent.parent / "lib" / "traincore" / "network_data.h"

# route_id -> short display name, in picker order.
LINES = {"1": "Hudson", "2": "Harlem", "3": "New Haven", "4": "New Canaan", "5": "Danbury", "6": "Waterbury"}

# Short names for small screens (others are cut to fit).
SHORT = {"Grand Central": "GCT", "Harlem-125 St": "125 St", "Croton-Harmon": "Croton",
         "Poughkeepsie": "P'keepsie", "Southeast": "Southeast", "Stamford": "Stamford",
         "New Haven-State St": "NH State St", "New Haven": "New Haven", "Wassaic": "Wassaic",
         "North White Plains": "N White Pl", "White Plains": "White Pl", "Mount Kisco": "Mt Kisco"}


def read_csv(z, name):
    with z.open(name) as f:
        yield from csv.DictReader(io.TextIOWrapper(f, encoding="utf-8-sig"))


def hms_to_min(s):
    h, m, sec = (int(x) for x in s.split(":"))
    return h * 60 + m + (1 if sec >= 30 else 0)


def km(a, b):
    la1, lo1, la2, lo2 = map(math.radians, (a[0], a[1], b[0], b[1]))
    h = math.sin((la2 - la1) / 2) ** 2 + math.cos(la1) * math.cos(la2) * math.sin((lo2 - lo1) / 2) ** 2
    return 6371 * 2 * math.asin(math.sqrt(h))


def c_str(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--zip", help="local gtfsmnr.zip (default: download)")
    ap.add_argument("--out", default=str(OUT))
    args = ap.parse_args()

    data = open(args.zip, "rb").read() if args.zip else urllib.request.urlopen(FEED_URL).read()
    z = zipfile.ZipFile(io.BytesIO(data))

    stops = {r["stop_id"]: r for r in read_csv(z, "stops.txt")}
    trips = {r["trip_id"]: r for r in read_csv(z, "trips.txt") if r["route_id"] in LINES}
    hub = (float(stops[HUB_STOP]["stop_lat"]), float(stops[HUB_STOP]["stop_lon"]))
    dist = {sid: km(hub, (float(s["stop_lat"]), float(s["stop_lon"]))) for sid, s in stops.items()}

    by_trip = collections.defaultdict(list)
    for r in read_csv(z, "stop_times.txt"):
        if r["trip_id"] in trips:
            by_trip[r["trip_id"]].append(r)

    # Passenger stations: stops where someone may board or alight (drops yards
    # and maintenance facilities that only appear on non-revenue moves).
    def boards(r):
        return r.get("pickup_type", "0") != "1"

    def alights(r):
        return r.get("drop_off_type", "0") != "1"

    # Departures per (service_id, stop): (dep, route, inbound, last stop, its arrival).
    lines_at = collections.defaultdict(set)
    service_events = collections.defaultdict(lambda: collections.defaultdict(set))
    mismatches = 0
    for tid, rows in by_trip.items():
        rows.sort(key=lambda r: int(r["stop_sequence"]))
        t = trips[tid]
        public = [r for r in rows if boards(r) or alights(r)]
        if len(public) < 2:
            continue  # non-revenue move
        term = public[-1]
        for r in public:
            lines_at[r["stop_id"]].add(t["route_id"])
        for a, b in zip(rows, rows[1:]):
            inbound = dist[b["stop_id"]] < dist[a["stop_id"]]
            if t.get("direction_id") in ("0", "1") and inbound != (t["direction_id"] == "1"):
                mismatches += 1
            if not boards(a) or a is term or int(a["stop_sequence"]) > int(term["stop_sequence"]):
                continue  # drop-off only, or past the last passenger stop
            service_events[t["service_id"]][a["stop_id"]].add(
                (hms_to_min(a["departure_time"]), int(t["route_id"]), inbound, term["stop_id"],
                 hms_to_min(term["arrival_time"])))
    if mismatches:
        print(f"warning: {mismatches} stop pairs where distance-based direction disagrees with direction_id")

    # Active services per date.
    services_on = collections.defaultdict(set)
    for r in read_csv(z, "calendar_dates.txt"):
        if r["exception_type"] == "1":
            services_on[r["date"]].add(r["service_id"])
    try:
        for r in read_csv(z, "calendar.txt"):
            days = [r[d] == "1" for d in ("monday", "tuesday", "wednesday", "thursday", "friday", "saturday", "sunday")]
            d = dt.datetime.strptime(r["start_date"], "%Y%m%d").date()
            end = dt.datetime.strptime(r["end_date"], "%Y%m%d").date()
            while d <= end:
                if days[d.weekday()]:
                    services_on[d.strftime("%Y%m%d")].add(r["service_id"])
                d += dt.timedelta(days=1)
        for r in read_csv(z, "calendar_dates.txt"):
            if r["exception_type"] == "2":
                services_on[r["date"]].discard(r["service_id"])
    except KeyError:
        pass  # MNR ships calendar_dates.txt only

    # Stations: everything a train stops at, ordered by distance from GCT.
    station_ids = sorted(lines_at, key=lambda s: (dist[s], s))
    sidx = {s: i for i, s in enumerate(station_ids)}
    if len(station_ids) > 255:
        sys.exit("too many stations for uint8 indices")

    # Day types: distinct sets of active services.
    dates = sorted(d for d in services_on if any(s in service_events for s in services_on[d]))
    if not dates:
        sys.exit("no service dates found")
    daytype_of, daytypes = {}, []
    for d in dates:
        key = frozenset(s for s in services_on[d] if s in service_events)
        if key not in daytype_of:
            daytype_of[key] = len(daytypes)
            daytypes.append(key)
    date_rows = [(d, daytype_of[frozenset(s for s in services_on[d] if s in service_events)]) for d in dates]

    # Per station x day type: an event list (deduplicated across the whole network).
    lists, list_idx, grid = [], {}, []
    for st in station_ids:
        for dtk in daytypes:
            ev = set()
            for svc in dtk:
                ev |= service_events[svc].get(st, set())
            key = tuple(sorted((dep, route, inb, sidx[term], arr) for dep, route, inb, term, arr in ev))
            if key not in list_idx:
                list_idx[key] = len(lists)
                lists.append(key)
            grid.append(list_idx[key])

    per_wday = collections.defaultdict(collections.Counter)
    for d, t in date_rows:
        per_wday[(dt.datetime.strptime(d, "%Y%m%d").weekday() + 1) % 7][t] += 1
    wday_default = [per_wday[w].most_common(1)[0][0] if per_wday[w] else 0 for w in range(7)]

    offsets, events = [0], []
    for l in lists:
        events.extend(l)
        offsets.append(len(events))

    L = [
        "// AUTO-GENERATED by tools/gen_schedule.py -- do not edit by hand.",
        f"// Metro-North network: {len(station_ids)} stations, {len(daytypes)} day types, "
        f"{len(events)} departures, service dates {dates[0]}..{dates[-1]}",
        f"// Generated {dt.date.today().isoformat()} from {pathlib.Path(args.zip).name if args.zip else FEED_URL}",
        "#pragma once",
        "#include <stdint.h>",
        "",
        "namespace net_data {",
        "",
        "struct Line { uint8_t routeId; const char* name; };",
        "struct Station {",
        "  uint16_t stopId;    // GTFS stop_id",
        "  uint16_t distHm;    // straight-line distance from Grand Central, in 100 m",
        "  uint8_t lines;      // bit (routeId-1) set for each line that stops here",
        "  const char* name;",
        "  const char* shortName;",
        "};",
        "// One departure. Times are minutes after service-day midnight (may exceed 1440).",
        "struct Event { uint16_t dep; uint16_t arr; uint8_t term; uint8_t info; };  // info: route | inbound<<3",
        "struct DateRow { uint32_t date; uint8_t dayType; };",
        "",
        f"static const uint8_t kHubStation = {sidx[HUB_STOP]};",
        f"static const uint32_t kFirstDate = {dates[0]};",
        f"static const uint32_t kLastDate = {dates[-1]};",
        "",
        f"static const Line kLines[{len(LINES)}] = {{",
    ]
    L += [f"  {{{rid}, {c_str(n)}}}," for rid, n in LINES.items()]
    L += ["};", f"static const uint8_t kNumLines = {len(LINES)};", "",
          f"static const Station kStations[{len(station_ids)}] = {{"]
    for s in station_ids:
        name = stops[s]["stop_name"]
        mask = sum(1 << (int(r) - 1) for r in lines_at[s])
        L.append(f"  {{{s}, {round(dist[s] * 10)}, 0x{mask:02X}, {c_str(name)}, {c_str(SHORT.get(name, name.replace("-on-Hudson", "")))}}},")
    L += ["};", f"static const uint8_t kNumStations = {len(station_ids)};", "",
          f"static const Event kEvents[{len(events)}] = {{"]
    for i in range(0, len(events), 5):
        L.append("  " + " ".join(f"{{{d},{a},{t},{r | (int(b) << 3)}}}," for d, r, b, t, a in events[i:i + 5]))
    L += ["};", "",
          f"static const uint32_t kListOffsets[{len(offsets)}] = {{"]
    for i in range(0, len(offsets), 16):
        L.append("  " + " ".join(f"{o}," for o in offsets[i:i + 16]))
    L += ["};", "",
          f"static const uint8_t kNumDayTypes = {len(daytypes)};",
          "// kStationDay[station * kNumDayTypes + dayType] -> index into kListOffsets.",
          f"static const uint16_t kStationDay[{len(grid)}] = {{"]
    for i in range(0, len(grid), len(daytypes)):
        L.append("  " + " ".join(f"{g}," for g in grid[i:i + len(daytypes)]))
    L += ["};", "",
          "// Most common day type per weekday (0 = Sunday), used past kLastDate.",
          f"static const uint8_t kWeekdayDefault[7] = {{{', '.join(map(str, wday_default))}}};", "",
          f"static const DateRow kDates[{len(date_rows)}] = {{"]
    for i in range(0, len(date_rows), 6):
        L.append("  " + " ".join(f"{{{a},{b}}}," for a, b in date_rows[i:i + 6]))
    L += ["};", f"static const uint16_t kNumDates = {len(date_rows)};", "", "}  // namespace net_data", ""]

    out = pathlib.Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text("\n".join(L))
    size = len(events) * 6 + len(offsets) * 4 + len(grid) * 2 + len(date_rows) * 8 + len(station_ids) * 40
    print(f"wrote {out}: {len(station_ids)} stations, {len(daytypes)} day types, {len(lists)} lists, "
          f"{len(events)} departures, ~{size // 1024} KB, dates {dates[0]}..{dates[-1]}")


if __name__ == "__main__":
    main()
