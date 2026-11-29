#!/usr/bin/env python3
"""Generate lib/traincore/data/<agency>.h from each railroad's static GTFS.

Each table holds the railroad's stations (name, lines, distance from the city
hub), aliases for platform-level stop ids, and every departure from every
station, grouped into "day types" (sets of dates with identical service).
The device uses it:

  * to fill the station picker on the setup page,
  * to tell "toward the city" from "away" in live data: per station, the set of
    stations that follow it on inbound trips and on outbound trips (from the
    railroad's own direction_id), so a live train's next stop says which way
    it is going -- even on lines that curve back toward the city,
  * as the timetable when live data is unavailable or beyond its horizon.

Departures are stored compactly, 4 bytes each: minutes since the previous
departure in the same list (1 byte, 255 = escape: next 2 bytes absolute),
ride time to the last stop (1 byte), last stop (1 byte), line|direction (1 byte).

Usage:
    python3 tools/gen_schedule.py                # all railroads, downloading GTFS
    python3 tools/gen_schedule.py mnr lirr       # some
    python3 tools/gen_schedule.py --zip mnr=gtfsmnr.zip
"""
import argparse
import collections
import json
import struct
import csv
import datetime as dt
import io
import math
import pathlib
import re
import sys
import urllib.request
import zipfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT_DIR = ROOT / "lib" / "traincore" / "data"
TTD_DIR = ROOT / "build" / "timetables"  # downloadable copies (published as a release)
TTD_MAGIC = b"TTD1"
TTD_FORMAT = 1


def write_ttd(path, meta, lines, stations, by_id, follows, aliases, events, offsets, grid, dates, wday_default):
    """The same tables as data/<key>.h, as one little-endian binary the device can
    download into flash and use in place (lib/traincore/netblob.cpp reads it)."""
    strings = bytearray()
    string_at = {}

    def sref(text):
        if text not in string_at:
            string_at[text] = len(strings)
            strings.extend(text.encode("utf-8") + b"\0")
        return string_at[text]

    sections = []  # (name, bytes)
    sections.append(("lines", b"".join(struct.pack("<III", sref(i), sref(n), c) for i, n, c in lines)))
    sections.append(("stations", b"".join(struct.pack("<IIIHHI", sref(i), sref(n), sref(sh), d, 0, m)
                                          for i, n, sh, d, m in stations)))
    sections.append(("byid", bytes(by_id)))
    sections.append(("follows", bytes(follows)))
    sections.append(("aliases", b"".join(struct.pack("<II", sref(a), st) for a, st in aliases)))
    sections.append(("events", bytes(events)))
    sections.append(("listoffsets", b"".join(struct.pack("<I", o) for o in offsets)))
    sections.append(("stationday", b"".join(struct.pack("<H", g) for g in grid)))
    sections.append(("dates", b"".join(struct.pack("<IHH", d, t, 0) for d, t in dates)))
    HEADER = 160
    pos, offs, body = HEADER, {}, bytearray()
    for name, data in sections:
        offs[name] = pos
        body += data
        pad = (-len(data)) % 4
        body += b"\0" * pad
        pos += len(data) + pad
    # Strings are referenced relative to the blob start.
    string_base = pos
    blob_strings = bytes(strings)
    # Re-pack string references now that their base is known.
    def fix(data, fmt, fields):
        out = bytearray()
        size = struct.calcsize(fmt)
        for i in range(0, len(data), size):
            vals = list(struct.unpack_from(fmt, data, i))
            for f in fields:
                vals[f] += string_base
            out += struct.pack(fmt, *vals)
        return bytes(out)
    body = bytearray(body)
    for name, fmt, fields in (("lines", "<III", (0, 1)), ("stations", "<IIIHHI", (0, 1, 2)), ("aliases", "<II", (0,))):
        start = offs[name] - HEADER
        size = len(dict(sections)[name])
        body[start:start + size] = fix(bytes(body[start:start + size]), fmt, fields)
    total = HEADER + len(body) + len(blob_strings)

    def fixed(text, n):
        b = text.encode("utf-8")[: n - 1]
        return b + b"\0" * (n - len(b))
    header = (TTD_MAGIC + struct.pack("<III", TTD_FORMAT, meta["version"], total) + fixed(meta["key"], 8)
              + fixed(meta["name"], 32) + fixed(meta["region"], 8) + fixed(meta["hub"], 16)
              + struct.pack("<BBBB", meta["inbound"], len(lines), len(stations), 0)
              + struct.pack("<HHHH", len(aliases), meta["daytypes"], len(dates), 0)
              + struct.pack("<7H", *wday_default) + b"\0\0"
              + struct.pack("<13I", offs["lines"], offs["stations"], offs["byid"], offs["follows"], offs["aliases"],
                            offs["events"], len(events), offs["listoffsets"], len(offsets), offs["stationday"],
                            offs["dates"], string_base, len(blob_strings)))
    assert len(header) == HEADER, len(header)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(header + bytes(body) + blob_strings)
    return total

AGENCIES = {
    "mnr": dict(
        name="Metro-North", region="NYC", url="https://rrgtfsfeeds.s3.amazonaws.com/gtfsmnr.zip",
        hub=(40.752998, -73.977056), hub_name="NYC",  # Grand Central
        inbound_dir="1",
        line_names={"1": "Hudson", "2": "Harlem", "3": "New Haven", "4": "New Canaan", "5": "Danbury",
                    "6": "Waterbury"},
        short={"Grand Central": "GCT", "Harlem-125 St": "125 St", "Croton-Harmon": "Croton",
               "Poughkeepsie": "P'keepsie", "New Haven-State St": "NH State St", "North White Plains": "N White Pl",
               "White Plains": "White Pl", "Mount Kisco": "Mt Kisco"},
    ),
    "lirr": dict(
        name="Long Island Rail Road", region="NYC", url="https://rrgtfsfeeds.s3.amazonaws.com/gtfslirr.zip",
        hub=(40.75058844, -73.99358408), hub_name="NYC",  # Penn Station
        inbound_dir="1",
        line_names={}, strip_suffix=" Branch",
        short={"Penn Station": "Penn", "Grand Central": "GCM", "Atlantic Terminal": "Atlantic",
               "Long Island City": "LIC", "Hunterspoint Avenue": "Hunterspoint", "Port Washington": "Pt Washington"},
    ),
    "njt": dict(
        name="NJ Transit", region="NYC",
        url="https://content.njtransit.com/sites/default/files/developers-resources/rail_data.zip",
        hub=(40.750046, -73.992358), hub_name="NYC",  # New York Penn
        inbound_dir="0",  # NJ Transit: 0 = toward New York / Hoboken / Newark (Philadelphia on the AC line)
        line_names={}, strip_suffix=" Line", title_case=True,
        short={"New York Penn Station": "NY Penn", "Newark Penn Station": "Newark Penn",
               "30th St. Phl.": "Phila 30th St", "Trenton Transit Center": "Trenton"},
    ),
    "mbta": dict(
        name="MBTA Commuter Rail", region="BOS", url="https://cdn.mbta.com/MBTA_GTFS.zip",
        hub=(42.3555, -71.0595), hub_name="Boston",  # between North and South Station
        inbound_dir="1",
        line_names={}, strip_suffix=" Line", parent_stations=True,
        short={"South Station": "South Sta", "North Station": "North Sta", "Wickford Junction": "Wickford"},
    ),
}


def read_csv(z, name):
    with z.open(name) as f:
        yield from csv.DictReader(io.TextIOWrapper(f, encoding="utf-8-sig"))


def hms_to_min(s):
    h, m, sec = (int(x) for x in s.strip().split(":"))
    return h * 60 + m + (1 if sec >= 30 else 0)


def km(a, b):
    la1, lo1, la2, lo2 = map(math.radians, (a[0], a[1], b[0], b[1]))
    h = math.sin((la2 - la1) / 2) ** 2 + math.cos(la1) * math.cos(la2) * math.sin((lo2 - lo1) / 2) ** 2
    return 6371 * 2 * math.asin(math.sqrt(h))


def c_str(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


SMALL_WORDS = {"of", "and", "at", "on", "the"}
UPPER_WORDS = {"ny": "NY", "nj": "NJ", "phl.": "Phl.", "mtv": "MTV", "ii": "II"}


def nice_name(name, title_case):
    name = name.strip()
    if not title_case:
        return name
    words = []
    for i, w in enumerate(name.lower().split()):
        if w in UPPER_WORDS:
            words.append(UPPER_WORDS[w])
        elif w in SMALL_WORDS and i:
            words.append(w)
        elif re.fullmatch(r"\d+(st|nd|rd|th)\.?", w):
            words.append(w)
        else:
            words.append(re.sub(r"(^|[-/])([a-z])", lambda m: m.group(1) + m.group(2).upper(), w))
    return " ".join(words)


SHORTEN = [(r"/.*$", ""), (r" Station$", " Sta"), (r" Junction$", " Jct"), (r" Heights$", " Hts"),
           (r" Landing$", " Ldg"), (r" Depot$", ""), (r"^Mount ", "Mt "), (r"^Port ", "Pt "),
           (r"^North ", "N "), (r"^South ", "S "), (r"^East ", "E "), (r"^West ", "W "), (r"-on-Hudson$", "")]


def short_name(name, overrides):
    """Name for small screens: an override, else common abbreviations."""
    if name in overrides:
        return overrides[name]
    for pat, rep in SHORTEN:
        name = re.sub(pat, rep, name)
    return name


def generate(key, cfg, zip_path=None):
    data = open(zip_path, "rb").read() if zip_path else urllib.request.urlopen(cfg["url"]).read()
    z = zipfile.ZipFile(io.BytesIO(data))
    title = cfg.get("title_case", False)

    routes = {r["route_id"]: r for r in read_csv(z, "routes.txt") if r.get("route_type", "2").strip() == "2"}
    trips = {r["trip_id"]: r for r in read_csv(z, "trips.txt") if r["route_id"] in routes}
    stops = {r["stop_id"]: r for r in read_csv(z, "stops.txt")}

    def station_of(sid):
        """The station a stop id belongs to (its parent, where the feed lists platforms)."""
        if cfg.get("parent_stations"):
            p = stops[sid].get("parent_station", "").strip()
            if p:
                return p
        return sid

    dist = {}

    def d(sid):
        st = station_of(sid)
        if st not in dist:
            s = stops[st]
            dist[st] = km(cfg["hub"], (float(s["stop_lat"]), float(s["stop_lon"])))
        return dist[st]

    by_trip = collections.defaultdict(list)
    for r in read_csv(z, "stop_times.txt"):
        if r["trip_id"] in trips:
            by_trip[r["trip_id"]].append(r)

    def boards(r):
        return r.get("pickup_type", "0").strip() != "1"

    def alights(r):
        return r.get("drop_off_type", "0").strip() != "1"

    def is_inbound(t, a, b):
        did = t.get("direction_id", "").strip()
        if did in ("0", "1"):
            return did == cfg["inbound_dir"]
        return d(b["stop_id"]) < d(a["stop_id"])  # no direction_id: closer to the hub = inbound

    lines_at = collections.defaultdict(set)
    aliases = collections.defaultdict(set)  # station -> platform stop ids
    follows = {True: collections.defaultdict(set), False: collections.defaultdict(set)}
    service_events = collections.defaultdict(lambda: collections.defaultdict(set))
    agree = disagree = 0
    for tid, rows in by_trip.items():
        rows.sort(key=lambda r: int(r["stop_sequence"]))
        t = trips[tid]
        public = [r for r in rows if boards(r) or alights(r)]
        if len(public) < 2:
            continue  # non-revenue move
        term = public[-1]
        for r in public:
            lines_at[station_of(r["stop_id"])].add(t["route_id"])
            if station_of(r["stop_id"]) != r["stop_id"]:
                aliases[station_of(r["stop_id"])].add(r["stop_id"])
        for i, a in enumerate(public[:-1]):
            b = public[i + 1]
            if station_of(a["stop_id"]) == station_of(b["stop_id"]):
                continue
            inbound = is_inbound(t, a, b)
            if (d(b["stop_id"]) < d(a["stop_id"])) == inbound:
                agree += 1
            else:
                disagree += 1
            for later in public[i + 1:]:
                follows[inbound][station_of(a["stop_id"])].add(station_of(later["stop_id"]))
            if not boards(a):
                continue
            service_events[t["service_id"]][station_of(a["stop_id"])].add(
                (hms_to_min(a["departure_time"]), t["route_id"], inbound, station_of(term["stop_id"]),
                 hms_to_min(term["arrival_time"])))

    services_on = collections.defaultdict(set)
    try:
        for r in read_csv(z, "calendar.txt"):
            days = [r[x] == "1" for x in ("monday", "tuesday", "wednesday", "thursday", "friday", "saturday", "sunday")]
            day = dt.datetime.strptime(r["start_date"], "%Y%m%d").date()
            end = dt.datetime.strptime(r["end_date"], "%Y%m%d").date()
            while day <= end:
                if days[day.weekday()]:
                    services_on[day.strftime("%Y%m%d")].add(r["service_id"])
                day += dt.timedelta(days=1)
    except KeyError:
        pass
    for r in read_csv(z, "calendar_dates.txt"):
        if r["exception_type"].strip() == "1":
            services_on[r["date"]].add(r["service_id"])
        elif r["exception_type"].strip() == "2":
            services_on[r["date"]].discard(r["service_id"])

    # From yesterday on (yesterday's late trains run past midnight).
    since = (dt.date.today() - dt.timedelta(days=1)).strftime("%Y%m%d")
    dates = sorted(x for x in services_on if x >= since and any(s in service_events for s in services_on[x]))
    if not dates:
        sys.exit(f"{key}: no service dates from today on")

    def line_name(rid):
        r = routes[rid]
        n = cfg["line_names"].get(rid) or r.get("route_long_name", "").strip() or r.get("route_short_name", "").strip()
        n = nice_name(n, title)
        suf = cfg.get("strip_suffix")
        if suf and n.endswith(suf):
            n = n[: -len(suf)]
        return n

    # Lines: routes with the same name are one line (NJ Transit lists some twice).
    used = [rid for rid in routes if any(rid in v for v in lines_at.values())]
    line_names_ordered = list(dict.fromkeys(line_name(r) for r in used))
    if len(line_names_ordered) > 31:
        sys.exit(f"{key}: too many lines")
    lidx = {rid: line_names_ordered.index(line_name(rid)) for rid in used}
    line_routes = {n: [r for r in used if line_name(r) == n] for n in line_names_ordered}

    station_ids = sorted(lines_at, key=lambda s: (d(s), s))
    if len(station_ids) > 254:
        sys.exit(f"{key}: too many stations for uint8 indices")
    sidx = {s: i for i, s in enumerate(station_ids)}

    daytype_of, daytypes, date_rows = {}, [], []
    for x in dates:
        k = frozenset(s for s in services_on[x] if s in service_events)
        if k not in daytype_of:
            daytype_of[k] = len(daytypes)
            daytypes.append(k)
        date_rows.append((x, daytype_of[k]))

    lists, list_idx, grid = [], {}, []
    long_rides = 0
    for st in station_ids:
        for dk in daytypes:
            ev = set()
            for svc in dk:
                ev |= service_events[svc].get(st, set())
            rows = []
            for dep, rid, inb, term, arr in ev:
                ride = arr - dep
                if ride > 255:
                    long_rides += 1
                    ride = 255
                rows.append((dep, max(ride, 0), sidx[term], lidx[rid] | (int(inb) << 7)))
            k = tuple(sorted(set(rows)))
            if k not in list_idx:
                list_idx[k] = len(lists)
                lists.append(k)
            grid.append(list_idx[k])

    blob, offsets = bytearray(), []
    for l in lists:
        offsets.append(len(blob))
        prev = 0
        for dep, ride, term, info in l:
            delta = dep - prev
            if 0 <= delta < 255:
                blob.append(delta)
            else:
                blob += bytes((255, dep & 0xFF, dep >> 8))
            prev = dep
            blob += bytes((ride, term, info))
    offsets.append(len(blob))

    per_wday = collections.defaultdict(collections.Counter)
    for x, t in date_rows:
        per_wday[(dt.datetime.strptime(x, "%Y%m%d").weekday() + 1) % 7][t] += 1
    wday_default = [per_wday[w].most_common(1)[0][0] if per_wday[w] else 0 for w in range(7)]

    ns = f"net_{key}"
    names = {s: nice_name(stops[s]["stop_name"], title) for s in station_ids}
    n_dep = sum(len(l) for l in lists)
    L = [
        "// AUTO-GENERATED by tools/gen_schedule.py -- do not edit by hand.",
        f"// {cfg['name']}: {len(station_ids)} stations, {len(line_names_ordered)} lines, {len(daytypes)} day types, "
        f"{n_dep} departures in {len(lists)} lists, service dates {dates[0]}..{dates[-1]}",
        f"// Generated {dt.date.today().isoformat()} from {pathlib.Path(zip_path).name if zip_path else cfg['url']}",
        "#pragma once",
        '#include "../netdata.h"',
        "",
        f"namespace {ns} {{",
        "",
        "static const NetLine kLines[] = {",
    ]
    for name in line_names_ordered:
        rids = line_routes[name]
        color = routes[rids[0]].get("route_color", "").strip() or "888888"
        L.append(f"  {{{c_str('|'.join(rids))}, {c_str(name)}, 0x{color.upper()}}},")
    L += ["};", "", "static const NetStation kStations[] = {"]
    for s in station_ids:
        n = names[s]
        short = short_name(n, cfg["short"])
        mask = sum(1 << lidx[r] for r in lines_at[s])
        L.append(f"  {{{c_str(s)}, {c_str(n)}, {c_str(short)}, {round(d(s) * 10)}, 0x{mask:X}}},")
    L += ["};", ""]
    # Every platform of a station, not just those in the timetable: live data may name any.
    if cfg.get("parent_stations"):
        for sid, st in stops.items():
            p = st.get("parent_station", "").strip()
            if p in sidx and sid != p:
                aliases[p].add(sid)
    alias_rows = sorted((a, sidx[s]) for s in station_ids for a in aliases[s])
    L.append("// Platform-level stop ids -> station, sorted for binary search.")
    L.append("static const NetAlias kAliases[] = {")
    L += [f"  {{{c_str(a)}, {i}}}," for a, i in alias_rows] or ['  {"", 0},']
    L += ["};", ""]
    by_id = sorted(range(len(station_ids)), key=lambda i: station_ids[i])
    L.append("// Station indices sorted by stop id, for binary search.")
    L.append(f"static const uint8_t kStationsById[] = {{{', '.join(map(str, by_id))}}};")
    # Direction sets: per station, a bitset of stations that follow it on inbound
    # trips, then one for outbound trips.
    stride = (len(station_ids) + 7) // 8
    sets = bytearray()
    for s_ in station_ids:
        for inb in (True, False):
            bits = bytearray(stride)
            for other in follows[inb][s_]:
                j = sidx[other]
                bits[j // 8] |= 1 << (j % 8)
            sets += bits
    L += ["", "// Per station: [stations after it on inbound trips][... on outbound trips], bitsets.",
          f"static const uint8_t kFollows[{len(sets)}] = {{"]
    for i in range(0, len(sets), 32):
        L.append("  " + ",".join(str(b) for b in sets[i:i + 32]) + ",")
    L += ["};"]
    L += ["", f"static const uint8_t kEvents[{len(blob)}] = {{"]
    for i in range(0, len(blob), 24):
        L.append("  " + ",".join(str(b) for b in blob[i:i + 24]) + ",")
    L += ["};", "", "static const uint32_t kListOffsets[] = {"]
    for i in range(0, len(offsets), 12):
        L.append("  " + ", ".join(map(str, offsets[i:i + 12])) + ",")
    L += ["};", "", "// kStationDay[station * numDayTypes + dayType] -> list index",
          "static const uint16_t kStationDay[] = {"]
    for i in range(0, len(grid), 24):
        L.append("  " + ", ".join(map(str, grid[i:i + 24])) + ",")
    L += ["};", "", "static const NetDate kDates[] = {"]
    for i in range(0, len(date_rows), 6):
        L.append("  " + " ".join(f"{{{a}, {b}}}," for a, b in date_rows[i:i + 6]))
    L += ["};", "",
          "static const NetData kData = {",
          f"  {c_str(key)}, {c_str(cfg['name'])}, {c_str(cfg['region'])}, {c_str(cfg['hub_name'])}, {cfg['inbound_dir']},",
          f"  kLines, {len(line_names_ordered)},",
          f"  kStations, kStationsById, {len(station_ids)},",
          f"  kFollows,",
          f"  kAliases, {len(alias_rows)},",
          f"  kEvents, kListOffsets, kStationDay, {len(daytypes)},",
          f"  kDates, {len(date_rows)}, {{{', '.join(map(str, wday_default))}}},",
          f"  {dt.date.today().strftime('%Y%m%d')},  // version (generation date)",
          "};", "", f"}}  // namespace {ns}", ""]

    OUT_DIR.mkdir(parents=True, exist_ok=True)
    out = OUT_DIR / f"{key}.h"
    out.write_text("\n".join(L))

    version = int(dt.date.today().strftime("%Y%m%d"))
    ttd_size = write_ttd(
        TTD_DIR / f"{key}.ttd",
        dict(key=key, name=cfg["name"], region=cfg["region"], hub=cfg["hub_name"], inbound=int(cfg["inbound_dir"]),
             daytypes=len(daytypes), version=version),
        [("|".join(line_routes[n]), n, int((routes[line_routes[n][0]].get("route_color", "").strip() or "888888"), 16))
         for n in line_names_ordered],
        [(s_, names[s_], short_name(names[s_], cfg["short"]), round(d(s_) * 10), sum(1 << lidx[r] for r in lines_at[s_]))
         for s_ in station_ids],
        by_id, sets, alias_rows, blob, offsets, grid, [(int(a), b) for a, b in date_rows], wday_default)
    index_path = TTD_DIR / "index.json"
    index = json.loads(index_path.read_text()) if index_path.exists() else {}
    index[key] = {"version": version, "size": ttd_size, "name": cfg["name"], "region": cfg["region"],
                  "first": int(dates[0]), "last": int(dates[-1])}
    index_path.write_text(json.dumps(index, indent=1, sort_keys=True))
    size = len(sets) + len(blob) + 4 * len(offsets) + 2 * len(grid) + 8 * len(date_rows) + 40 * len(station_ids) + 12 * len(alias_rows)
    print(f"{key}: {len(station_ids)} stations, {len(line_names_ordered)} lines, {len(daytypes)} day types, {n_dep} departures, "
          f"~{size // 1024} KB, dates {dates[0]}..{dates[-1]}; straight-line direction agrees with "
          f"direction_id on {agree}/{agree + disagree} hops" + (f"; {long_rides} rides capped at 255 min" if long_rides else ""))
    return size


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("agencies", nargs="*", default=list(AGENCIES))
    ap.add_argument("--zip", action="append", default=[], help="key=path to use a local GTFS zip")
    args = ap.parse_args()
    zips = dict(z.split("=", 1) for z in args.zip)
    total = sum(generate(k, AGENCIES[k], zips.get(k)) for k in args.agencies)
    print(f"total ~{total // 1024} KB")


if __name__ == "__main__":
    main()
