# Train Tracker

<img src="docs/logo.svg" alt="Train Tracker logo" width="120" align="right">

A small ESP32 display that shows **the next commuter train from your
station**. The whole screen changes color with the time left before it
leaves:

| Minutes left (defaults) | Color | Says |
|---|---|---|
| under 5 | (skipped: the next train is shown) | |
| 5 – 10 | **red** | Run! (and names the next train) |
| 11 – 15 | **green** | Leave now |
| 16 – 20 | blue | Get ready |
| more | deeper blue | Relax |

A **yellow ring** means the train is 2 or more minutes late, or a bus is
replacing it.

**Every one of these minute values is yours to set** on the setup page:
* **Best time to leave:** from 11 to 15 minutes before the train (green).
* **Too late under:** 5 minutes; those trains are skipped.
* **"Get ready" starting at:** 20 minutes.
* **Yellow ring if late by:** 2 minutes (0 turns it off).

A timeline on the page shows the result as you type:

<img src="docs/setup-timing.png" alt="The timing settings with their timeline" width="320">

The color follows the whole minutes on screen, so the number and the color
always agree.

**Cities and transit systems:**

| City | System | What | Stops | Live data |
|---|---|---|---|---|
| New York | Metro-North | 6 lines | 111 stations, built in | ✔ MTA feed |
| New York | Long Island Rail Road | 12 branches | 125 stations, built in | ✔ MTA feed |
| New York | NJ Transit | 11 rail lines | 164 stations, built in | ✔ with your NJ Transit API login* |
| Boston | MBTA Commuter Rail | 14 lines | 148 stations, built in | ✔ MBTA V3 API |
| Boston | MBTA bus & subway | every bus route, subway and Green Line | searched online | ✔ MBTA V3 API |
| London | TfL | Tube, Elizabeth line, Overground, DLR, trams, buses | searched online | ✔ TfL Unified API |

The railroads keep their stations and timetables in flash. They work even
when live data is down, and they give the yellow late-train ring.

Buses, subway and London have far too many stops to store. Instead:
* **Setup:** you search for your stop on the setup page, through the
  tracker.
* **Departures:** they come live from the internet.
* **Bus routes:** when several routes serve your stop, the screen shows
  which one is coming ("73 Stoke Newington").
* **Clock:** London shows 24-hour time with GMT/BST.

\*NJ Transit only gives live data to registered developers. Register (free)
at [developer.njtransit.com](https://developer.njtransit.com/), then enter
the user name and password on the setup page. Without them, NJ Transit runs
on its timetable.

**More cities:** each system is one small "provider" file. See
[docs/ADDING_A_CITY.md](docs/ADDING_A_CITY.md).

![London and bus examples](docs/round-london-bus.png)

**Boards:**
* The default target is the **Waveshare ESP32-C3-LCD-0.71** (0.71" round,
  160×160).
* It also runs on the ESP32 "Cheap Yellow Display" and the LilyGO T-Display.

![Round screen examples](docs/round-screens.png)

![Other railroads](docs/round-railroads.png)

*These are exact renderings, made with TFT_eSPI's real fonts and the
firmware's layout (`tools/mockup/render.py`). The screen is about 18 mm
across.*

### Reading the round screen

* **Top:** the time in New York / Boston, with **EST** or **EDT**. The mark
  before it shows where the data came from:
  * ● live
  * ○ timetable only
  * × no Wi-Fi
* **Middle:** whole minutes until the train leaves, or h:mm when it is
  100+ minutes away.
* **Below:** what to do, then the departure time. After the time comes one
  of these:
  * where the train is going, or
  * the **track** once it's announced, or
  * what's wrong (`+5 late`, `BUS`).

  If the destination name doesn't fit beside the time, the line shows just
  `to <destination>`.

### Delays and bus substitutions

Live data gives each train's delay. It also gives the railroad's own status
at your station: On-Time, Late, Arriving, Departed, Bus (MTA), or All
aboard and Delayed (MBTA).

* **Delays:** the countdown and its color always use the expected
  departure time, so "Leave now" stays right. A train 2 or more minutes late
  gets the **yellow ring**, and the bottom line reads `9:27 +5 late`. The
  2-minute threshold is a setting, and 0 turns the ring off.
* **Buses:** the yellow ring and `9:22 BUS`.
* **Departed or cancelled:** dropped, and the next train is shown.

## Setting it up (no computer needed)

![Power-on logo and setup screens](docs/round-setup.png)

1. **Power it on.** The logo shows, then a QR code labeled **SETUP** appears
   if no settings are saved yet.
2. **Scan the SETUP code with your phone's camera.** It joins the tracker's
   own setup Wi-Fi, named `TT-XXX`.
   * The name is short so the code stays 25×25 modules, as big as each
     module can be on a 0.71" screen.
   * The password is random each boot.
3. **Fill in the page that opens.** It pops up like a hotel Wi-Fi login
   page. If it doesn't, the screen shows a second code that opens
   `http://192.168.4.1/`. On the page:
   * **Wi-Fi:** your home network and its password.
   * **City:** New York, Boston or London.
   * **Station or stop:** type part of the name, such as "Irvington", and
     pick from the list. The list shows which system each one belongs to
     ("Irvington · Metro-North"). Railroads are searched on the tracker
     itself, even offline. Buses, subway and London are searched online:
     London by stop name, Boston buses by route number.
   * **Direction:** labeled with where the trains go, such as "To Grand
     Central" or "To Croton-Harmon, Poughkeepsie". At stations several lines
     serve, there are also per-line choices ("Harlem line: to …"). For
     London you pick a platform ("Victoria · Northbound - Platform 6"); for
     buses, the side of the road ("Stop OP, towards Marble Arch").
   * **Logins and keys:** only those the chosen system uses, such as the NJ
     Transit API login, or the optional free MBTA or TfL keys.
   * **When to leave:**
     * the best time to leave, from–to minutes before the train
     * when it's too late
     * when to "get ready"
     * how late a train must be for the yellow ring

   So for your stop: **New York → "Irvington" → Irvington · Metro-North →
   To Grand Central.**

   **Without internet yet:** if the stop can't be searched during
   first-time setup, save just the Wi-Fi and city. Once the tracker is
   online it shows a **SETUP** code that opens its settings page, where
   everything can be searched.

<img src="docs/setup-stop.png" alt="Picking a stop: city, station, direction" width="300">

4. **Tap Save.** The tracker restarts, joins your Wi-Fi and starts counting
   down.

**To change settings later**, either:
* from a device on the same Wi-Fi, open **http://traintracker.local/**, or
  the IP address on the info screen, or
* **hold BOOT for 2 seconds** to bring back the SETUP code.

**Short-press BOOT** to show the station, line, railroad and the settings
address for a few seconds.

If the saved Wi-Fi can't be reached for 30 seconds, the SETUP code comes
back on its own. While nobody is using it, the tracker retries your Wi-Fi
every 3 minutes.

## How it works

* **Live data:** fetched every 30 s. No API keys are needed, except NJ
  Transit's login.
  * **Metro-North and LIRR:** the MTA's GTFS-realtime feeds (60–120 KB).
    `lib/traincore/gtfs_rt.cpp` decodes them as they stream in, without a
    protobuf library. It also reads the MTA extension for track and train
    status.
  * **MBTA:** the V3 API's predictions for your station only, a few KB of
    JSON, rather than the 570 KB all-modes feed (`lib/traincore/mbta_v3.cpp`).
    Without a key the limit is 20 requests per minute; the tracker makes 2.
* **Direction:** "toward the city" comes from each railroad's own
  `direction_id`. The generator records, for each station, which stations
  follow it on inbound trips and which on outbound trips. A live train's
  next stop then tells which way it is going. This stays correct on lines
  that curve back toward the city, such as LIRR's Far Rockaway branch and
  the MBTA Needham and Greenbush lines, where straight-line distance would
  get it wrong.
* **Timetables:** `lib/traincore/data/*.h` holds every departure from all
  548 stations, about 670 KB in flash, at 4 bytes per departure. They are
  used when live data is down, beyond the live data's horizon, and for NJ
  Transit without a login. They also fill the setup page's station lists and direction
  labels.
* **Time:** comes from NTP, or from the MTA feed's timestamp. Shown as
  EST/EDT, with daylight saving handled.
* **HTTPS:** connections are verified against Mozilla's root certificates
  (`certs/x509_crt_bundle.bin`, made by `tools/gen_ca_bundle.py`). This works
  for any provider without pinning a particular certificate authority.
* **Settings:** stored in flash (NVS). They survive power cuts and firmware
  updates.

## Installing

**Pick a file for your board and city.** Every file supports every city
and system. The variant only decides which railroad timetables are built
in. Built-in timetables work offline from the first boot; the rest are
downloaded once the tracker is online.

| Board | New York | Boston | London, or download-only | Everything |
|---|---|---|---|---|
| Waveshare ESP32-C3-LCD-0.71 (round) | `traintracker-c3round-nyc.bin` | `…-bos.bin` | `…-none.bin` | `…-all.bin` |
| ESP32-2432S028R "Cheap Yellow Display" | `traintracker-cyd-nyc.bin` | `…-bos.bin` | `…-none.bin` | `…-all.bin` |
| LilyGO T-Display | `traintracker-tdisplay-nyc.bin` | `…-bos.bin` | `…-none.bin` | `…-all.bin` |

Flash the file at address 0. Any of these works:
* `esptool.py write_flash 0x0 traintracker-c3round-nyc.bin`
* a browser flasher such as [ESP Tool](https://espressif.github.io/esptool-js/)

No PlatformIO is needed.

### What is kept when the power is off

Everything that matters, in flash:
* **Settings:** Wi-Fi, stop, timing and logins, in NVS.
* **Downloaded timetables:** in their own flash area (`ttdata` in
  `partitions.csv`).

The tracker re-downloads timetables only when newer ones are published. It
checks at start-up and then weekly. A failed or partial download never
replaces good data. London and bus stops need no stored data: they are
looked up live.

**Making a release:** push a tag like `v1.0.0`. The GitHub workflow
(`.github/workflows/build.yml`) then:
1. refreshes all timetables
2. runs the tests
3. builds every board × variant and attaches them to the release

`.github/workflows/timetables.yml` rebuilds the timetables every Monday
and publishes them as the `timetables` release, which trackers download.
Run it once by hand (Actions → timetables → Run workflow) to create that
release.

Every other push builds and tests too, and keeps the images as a workflow
artifact. Rebuilding refreshes the timetables, and re-flashing brings them
to a device.

### Building it yourself

Install [PlatformIO](https://platformio.org/install), either the CLI or the
VS Code extension. Then plug the board into USB-C:

```sh
pio run -e c3round -t upload     # Waveshare ESP32-C3-LCD-0.71 (default)
pio run -e cyd -t upload         # ESP32-2432S028R "Cheap Yellow Display"
pio run -e tdisplay -t upload    # LilyGO T-Display
pio device monitor               # optional: shows each fetch
```

Each build also writes the merged release image to
`.pio/build/<env>/traintracker-<env>.bin`, via `tools/merge_firmware.py`.

If the C3 board isn't detected, hold **BOOT**, tap **RESET**, release
**BOOT**, then upload again.

| Board | Env | Screen | Notes |
|---|---|---|---|
| Waveshare ESP32-C3-LCD-0.71 | `c3round` | 0.71" 160×160 round, GC9D01 | Pins from Waveshare's docs: MOSI 7, SCLK 6, CS 5, DC 4, RST 8. BOOT = GPIO 9. |
| ESP32-2432S028R (CYD) | `cyd` | 2.8" 320×240 ILI9341 | Onboard RGB LED mirrors the color. |
| LilyGO T-Display | `tdisplay` | 1.14" 240×135 ST7789 | |

**About the GC9D01 driver:** TFT_eSPI has no GC9D01 driver. The firmware
uses TFT_eSPI's GC9A01 driver for the SPI transport, which uses the same
window and write commands. It then resets the panel and sends the GC9D01
init sequence from Waveshare's demo (`src/display.cpp`). Frames are drawn
off-screen and pushed at once, so there is no flicker.

### Build-time options (`include/config.h`)

| Option | Default | Meaning |
|---|---|---|
| `FETCH_INTERVAL_S` | `30` | Live refresh period |
| `MBTA_API_KEY` | (none) | Optional free MBTA key, e.g. `-D MBTA_API_KEY=\"...\"` |
| `WIFI_CONNECT_TIMEOUT_S` | `30` | Open setup if the saved Wi-Fi isn't joined by then |
| `SETUP_HOLD_MS` | `2000` | BOOT hold time to open setup |
| `MDNS_NAME` | `traintracker` | `http://<name>.local/` on your network |
| `GC9D01_MADCTL` | `0x00` | Set `0x08` if red and blue are swapped on the round screen |

## Updating the timetables

This is automatic. Trackers download newer timetables from the weekly
`timetables` release (`TIMETABLE_URL` in `include/config.h`) and keep them
in flash.

To refresh the built-in copies yourself, for a build or for offline use:

```sh
python3 tools/gen_schedule.py      # all railroads, from their published GTFS
python3 tools/gen_schedule.py mbta # just one
```

This writes:
* `lib/traincore/data/*.h`: compiled in
* `build/timetables/*.ttd` and `index.json`: what trackers download

## NJ Transit live data

NJ Transit's RailData API ([API reference](https://raildata.njtransit.com/swagger/index.html))
works in two steps:
1. The tracker posts your login to `/api/GTFSRT/getToken` and gets a token
   back.
2. It sends that token to `/api/GTFSRT/getTripUpdates`, which returns
   standard GTFS-realtime, decoded like the MTA feeds.

The token is kept and reused. The tracker logs in again only when NJ
Transit rejects it, and at most every 10 minutes. Your login stays on the
device, never in the firmware. NJ Transit's terms don't allow redistributing
its data from their servers, which is why each person uses their own login.

## Tests

```sh
pio test -e native                         # all suites (no network needed)
pio test -e native -f test_provider_tfl    # one
```

There is one suite per transit provider. Each runs that provider against
recorded real responses (`test/data/`) through a mock fetcher, including
failures:

| Suite | Covers |
|---|---|
| `test_provider_mnr` | Live feed: recorded, at every station, with delays. Offline search and directions. HTTP and garbage errors. Timetable. |
| `test_provider_lirr` | Live feed (`direction_id`), every station. The curving Far Rockaway branch. Errors. |
| `test_provider_njt` | Login form. Token reuse, rejection, expiry and rate limit. Credentials. Search. Timetable. |
| `test_provider_mbta` | V3 predictions (real and synthetic). API key header. API error documents. Search and directions. |
| `test_provider_mbtabus` | Route search, no such route, offline. Bus and subway predictions. Key. Errors. |
| `test_provider_tfl` | Search. Station platforms. Bus stop pairs, single stops and hubs. Arrivals. App key. Nothing found. Errors. |
| `test_timetable_sync` | Download, store, survive power-off. Skip when not newer. Truncated download. Offline. No room. Corrupted flash repaired. |
| `test_core` | GTFS-realtime decoding. Timetables after midnight and past their end. Downloaded tables identical to compiled ones. Settings forms. Colors and timing. |

Use `tools/livecheck` to try a provider against the real API (see
[docs/ADDING_A_CITY.md](docs/ADDING_A_CITY.md)).

## Troubleshooting

* **Round screen blank or garbled:** the panel init comes from Waveshare's
  Arduino demo for this board. If their demo works and this doesn't, please
  open an issue.
* **Colors look wrong:** on the round screen, set `GC9D01_MADCTL` to `0x08`.
  On a CYD, try `ILI9341_DRIVER`, or add `-D TFT_INVERSION_ON=1`.
* **Shows ○ with Wi-Fi up:** `pio device monitor` prints the HTTP status,
  or the decode error, for each fetch.
* **Phone didn't open the setup page:** after joining `TT-XXX`, scan the
  second code, or browse to `http://192.168.4.1/`.
