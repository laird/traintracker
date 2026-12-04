# Adding a city or transit system

Everything city-specific lives in `lib/traincore/providers/`. The firmware,
screens and setup page are generic. They read the list of cities and
providers and use whatever each provider offers. Adding a system is usually
**one new file plus two lines in `registry.cpp`**.

## 1. Pick the kind of provider

| Kind | Use it when | Examples |
|---|---|---|
| **Search** | The system has an online API to find stops and get departures. Use this for big networks, buses, or anything with thousands of stops. | `tfl.cpp` (London), `mbta_local.cpp` (Boston bus and subway) |
| **Timetable** | A rail system small enough to store: stations, lines and schedule are downloaded into flash (and can be compiled in for tests), and live data is optional on top. | `rail.cpp` (Metro-North, LIRR, NJ Transit, MBTA Commuter Rail) |

Search providers are the easier start: no data to generate, just an API.

## 2. Write the provider

A search provider implements five things (see `provider.h` for the full
interface):

```cpp
class MyCity : public Provider {
 public:
  const char* key() const override { return "paris"; }    // stored in settings; keep it stable
  const char* name() const override { return "RATP (Métro, bus)"; }
  const char* cityKey() const override { return "par"; }   // matches the city in registry.cpp
  const char* searchHint() const override { return "Station or stop name"; }

  // Find stops by text. Fill StopChoice entries: stop id, name, label (what
  // the setup page lists). Set needsOptions for groups, such as a station
  // with several platforms.
  int search(const char* text, const CredValues& creds, Fetcher& f, StopChoice* out, int cap,
             const char** error) override;

  // Optional: concrete choices inside a group (platforms, directions, sides
  // of the road). Set route and dir to filter the departures.
  int options(const StopChoice& group, const CredValues& creds, Fetcher& f, StopChoice* out, int cap,
              const char** error) override;

  // Live departures for q.stop (and q.route / q.dir filters): fill Departure
  // dep (unix time), dest, and optionally track, routeLabel, delaySec, status,
  // and color (Departure::kHasColor | 0xRRGGBB, the line's color).
  LiveResult live(const Query& q, const CredValues& creds, Fetcher& f, int64_t notBefore, Departure* out,
                  int* n, int cap) override;
};

Provider& myCityProvider() { static MyCity p; return p; }
```

Some rules to follow:
* **HTTP:** use only the `Fetcher` you're given. Build an `HttpRequest` (URL;
  method, body and one extra header if needed) and parse the body in the
  callback. On the device this is HTTPS with Mozilla's root certificates; in
  tests and `livecheck` it's recorded or real responses.
* **JSON:** parse with ArduinoJson and a **filter** that keeps only the
  fields you use. Replies of 40–100 KB then need only a few KB of RAM.
  `json_source.h` adapts the body stream for ArduinoJson.
* **GTFS-realtime:** use `parseGtfsRt()`.
* **Sorting:** add departures with `insertSorted()`, which keeps the
  soonest `cap` of them.
* **API keys or logins:** declare them in `credFields()`. Each needs a key
  of at most 15 characters, a label, and whether it's secret and whether
  it's required. The setup page shows them only when your provider is
  selected, and stores them on the device. Use `hasLive()` to say whether
  live data works with the values given.
* **Platform wording:** override `trackWord()` if platforms are called
  something other than "Trk", for example `"Plat"` or `"Quai"`.
* **Status the screen can show:** set `Departure::status` to the system's
  own word at the stop ("Now boarding", "Arriving": shown in the last
  minutes), and `Departure::cancelled` for a cancelled train (keep it in the
  list: the screen says it's cancelled, then drops it).
* **Line news:** override `serviceNotes()` with the delays, suspensions or
  replacement buses that concern the rider's stop and line. Fetch them with
  the live data every few minutes; `service_notes.h` turns an alert's words
  into a title and keeps the list (see `tfl.cpp` for line status,
  `mbta_local.cpp` for an alerts API, `rail.cpp` for GTFS-realtime alerts).
* **Line colors:** keep the city's table of line colors in your provider,
  as `tfl.cpp` and `mbta_local.cpp` do. Set `Departure::color` from it: the
  round screen shows a dot in that color. Railroads get theirs from GTFS
  `route_color` automatically. Use colors only, never the system's logo.

## 3. Register it

In `providers/providers.h`, declare `Provider& myCityProvider();`.

In `providers/registry.cpp`, make two changes:

```cpp
const City kCities[] = {
    ...
    {"par", "Paris", "CET-1CEST,M3.5.0,M10.5.0/3", true, "fnt-fr"},  // time zone, 24-hour clock, font pack
};
...
      &tflProvider(), &myCityProvider(),
```

Update `kNumProviders` as well. That's all: the setup page shows the new
city, and the clock uses its time zone.

**The city's typeface:** the last field names its font pack. To give the
city a look-alike of its transit system's typeface:
1. Put a font that may be redistributed in `fonts/`, with its licence.
2. Add a pack to `PACKS` in `tools/gen_fonts.py`.

`fonts/README.md` has the details. A city can also share a pack, as New
York and Boston do (`fnt-us`), or use `nullptr` for the built-in fonts.

## 4. Try it against the real API

```sh
pio test -e native                  # once, to fetch ArduinoJson
tools/livecheck/build.sh
./livecheck search paris "chatelet"
./livecheck options paris <stop id> "<name>"
./livecheck live paris <stop id> [route] [dir]
```

If the API needs a key, pass it as `LIVECHECK_<fieldkey>=...` in the
environment.

## 5. Give it its own test suite

Every provider has its own suite, `test/test_provider_<key>/test_main.cpp`.
Copy `test/test_provider_tfl/` as a model.
1. **Record responses:** save a few real ones to `test/data/` with `curl`.
2. **Cover these:**
   * search and options, with `MockFetcher` replaying the recordings
   * live departures, including filters and sorting
   * credentials, if the provider has any
3. **Cover the failures:** `checkLiveErrors()` from
   `test/helpers/provider_checks.h` covers an HTTP error, being offline,
   and garbage data.

The suites run without network access:

```sh
pio test -e native -f test_provider_paris
```

## Timetable providers (rail with a stored schedule)

Follow the same steps, plus these:
Railroad providers get search and directions for free from `TimetableRail`.
Their timetables are also published for download automatically.

1. **Generate the tables:** add the system to `AGENCIES` in
   `tools/gen_schedule.py`. Give it:
   * the GTFS URL
   * the city hub's coordinates
   * which `direction_id` means "toward the city"
   * short names for long station names

   Then run the script. It writes `build/timetables/<key>.ttd` (what
   trackers download from the weekly `timetables` release) and
   `lib/traincore/data/<key>.h` (compiled into the host tests).
2. **Register the tables:** include the header in `network.cpp` and add it
   to `kAgencies`, under the city's `TT_BUILTIN_*` flag. Device builds use
   `TT_BUILTIN_NONE` and download every timetable, so this only affects the
   tests and custom builds.
3. **Write the provider:** derive from `TimetableRail` in `rail.cpp`, and
   implement `live()`.

Watch the flash budget:
* **App slots:** 1.4 MB each (two, for safe updates). The firmware uses
  about 1.2 MB.
* **Downloaded-timetable area:** 1 MB, holding one city's railroads at a
  time. New York's three take about 610 KB.
