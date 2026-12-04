# Train Tracker

<img src="docs/logo.svg" alt="Train Tracker logo" width="120" align="right">

A small Wi-Fi display that tells you **when to leave for your train or bus**.

It shows the next departure from your stop. The whole screen changes color
with the time left, so you can read it from across the room:

| Minutes before it leaves (defaults) | Color | Round screen says |
|---|---|---|
| under 5 | skipped: too late, the next one is shown | |
| 5 – 10 | **red** | Run! (and the rim offers the next train) |
| 11 – 15 | **green** | Go now |
| 16 – 20 | blue | Ready |
| more | deeper blue | Relax |

You set up the tracker once from your phone. After that it looks after
itself:
* it fetches live times and delays every 30 seconds;
* it renews its timetables before they run out;
* it installs new firmware overnight, and goes back to the old version if
  the new one doesn't work.

![Round screen examples](docs/round-screens.png)

*These are exact renderings, made with the firmware's fonts and layout
(`tools/mockup/render.py`). The round screen is 18 mm across.*

Contents:
* [What it shows](#what-it-shows)
* [Cities and transit systems](#cities-and-transit-systems)
* [What you need](#what-you-need)
* [Installing the firmware](#installing-the-firmware)
* [Setting it up](#setting-it-up)
* [Keeping itself up to date](#keeping-itself-up-to-date)
* [Safe firmware updates](#safe-firmware-updates)
* [How it works](#how-it-works)
* [Building from source](#building-from-source)
* [Publishing releases](#publishing-releases)
* [Adding a city](#adding-a-city)
* [Tests](#tests)
* [Troubleshooting](#troubleshooting)

## What it shows

### The round screen

The time and the train are written around the edge of the screen:

* **Top edge:** a dot in the **line's color** (Hudson green, Victoria light
  blue, London bus red...), the time with its zone (`9:14 EST`, `16:01 GMT`),
  then what's worth knowing:
  * the **track or platform** once announced (`Trk 2`, `Plat 6`), with the
    railroad's own word in the last minutes: `boarding`, `all aboard`,
    `arriving`, `at platform`;
  * **`+5 late`**, or **`BUS`** when a bus replaces the train;
  * **`timetable`** when live data is unavailable (`old timetable` if it
    has run out and can't be renewed), or **`no Wi-Fi`**.
* **Middle:** whole minutes until it leaves (`h:mm`, slightly smaller, when 100+ minutes away),
  and what to do.
* **Bottom edge:** the trip, e.g. **`16:02 Stoke Newington to Liverpool Street 16:27`**:
  * when it leaves;
  * your stop;
  * the bus route, when several serve your stop;
  * where it goes;
  * when it gets there, if known.

  The trip uses the whole rim except the clock's arc at the top: short
  trips sit centered at the bottom, long ones wrap up both sides (about 45
  characters). Anything longer still scrolls slowly along it.

![A long trip scrolling along the rim](docs/round-scrolling.gif)

**When it's red** you'd have to run. If another train is coming, the bottom
edge offers it instead: `Next 9:53 Irvington to Grand Central 10:32`. Once
a train is under 5 minutes away it is skipped, and the next one is counted
down.

![Two trains close together](docs/round-two-trains.png)

### Delays, cancellations and line news

Live data gives each train's expected time and its status at your station.
When something is wrong, the board **alternates** with a black-on-yellow
alert (4 seconds board, 2.5 seconds alert), most important first:
1. a **cancelled** train you might have taken (`Cancelled · the 7:40 ·
   equipment availability`), from any railroad's live data or NJ Transit's
   alerts;
2. the next train **late** or replaced by a **bus**;
3. **news about your line**, in the transit system's own words: delays,
   suspensions, buses replacing trains, stations skipped or closed.

![Line news and the railroads' own status](docs/round-status.png)

| System | Where line news comes from | Shown for |
|---|---|---|
| Metro-North, LIRR | the MTA's GTFS-realtime alerts feeds | your line; alerts naming stations only at those stations |
| NJ Transit | its alerts (with your login) | your line |
| MBTA | the V3 API's alerts (effect: suspension, shuttle, delay ...) | your line or route; closures only at that stop |
| London | TfL's line status ("Minor Delays", "Part Suspended" ...) | the lines at your stop |

Left out on purpose: elevators, parking, extra trains, holiday schedules
(already in the timetable), and alerts about one late train (its own delay
is shown).

* **Late trains:** the countdown and the color always use the *expected*
  time, so "Go now" stays right. When a train is 2 or more minutes late, the
  **rim turns yellow** and the top edge says `+5 late`.
* **Replacement buses:** the rim turns yellow and the top edge says `BUS`.
* **Departed or cancelled:** the train is dropped and the next one shown.
* **Cancelled before it starts (NJ Transit):** NJ Transit's live feed only
  includes trains that have left their first station, so on its own a
  train cancelled at New York Penn would still show from the timetable. The
  tracker also reads NJ Transit's service alerts every 2 minutes, e.g. "NEC
  train #3961, the 6:37 PM departure from Penn Station New York, scheduled
  to arrive in Trenton at 7:58 PM, is canceled due to equipment
  availability".
  * **Matching:** a train is identified by its line, its last stop and its
    arrival time there, all of which the timetable knows. So the cancelled
    train is matched at your station too, and dropped.
  * **On screen:** for the next two hours, the board alternates with a
    "Cancelled · the 7:40 · equipment availability" alert.

While a train is late or replaced by a bus, the screen **alternates**: the
board for 4 seconds, then an alert for 2.5 seconds. The alert shows a
warning sign and what's wrong, black on yellow: `5 min delay` with the
scheduled and expected times (`9:22 now 9:27`), or `Bus replaces train`.

![A late train alternating with its alert](docs/round-delay.gif)

![Delay and bus alerts](docs/round-delays.png)

Delays are checked for **your stop and your line**:
* MBTA and TfL are asked about exactly your stop and route.
* The MTA (Metro-North, LIRR) and NJ Transit publish one feed per railroad.
  The tracker reads it as it streams in and keeps only trains calling at
  your station in your direction.

### Each city's look

The round screen is set in a free look-alike of each city's transit
typeface:
* **New York and Boston:** TeX Gyre Heros. The MTA and MBTA use Helvetica.
* **London:** Railway, Greg Fleming's revival of Edward Johnston's 1916
  Underground face. TfL uses New Johnston.

The originals are licensed fonts, and the systems' logos are trademarks, so
neither is used. Lines are identified by their colors:
* **Railroads:** the colors they publish in their GTFS data.
* **London and Boston buses and subway:** the colors in each city's module.

Fonts are downloaded with the city's timetables, about 115 KB. Until they
arrive, and on the rectangular boards, the built-in fonts are used.
`fonts/README.md` has the licences.

![Built-in font vs. city fonts](docs/round-city-fonts.png)

### Every minute value is yours

On the setup page you choose:
* the best time to leave (green: 11–15 minutes before the train);
* when it's too late (5 minutes);
* when to get ready (20 minutes);
* how late a train must be to turn the rim yellow and show the delay
  alert (2 minutes; 0 turns it off).

A timeline shows the result as you type.

<img src="docs/setup-timing.png" alt="The timing settings with their timeline" width="320">

### Other boards

The same firmware also runs on two rectangular boards:
* the ESP32 "Cheap Yellow Display", whose RGB LED mirrors the color;
* the LilyGO T-Display.

These show the same information in rows.

## Cities and transit systems

| City | System | Lines | Stops | Live data |
|---|---|---|---|---|
| New York | Metro-North | 6 lines | 111 stations | ✔ MTA feed |
| New York | Long Island Rail Road | 12 branches | 125 stations | ✔ MTA feed |
| New York | NJ Transit rail | 11 lines | 164 stations | ✔ with your free NJ Transit API login* |
| Boston | MBTA Commuter Rail | 14 lines | 148 stations | ✔ MBTA V3 API |
| Boston | MBTA bus and subway | every bus route, subway and Green Line | searched online | ✔ MBTA V3 API |
| London | TfL | Tube, Elizabeth line, Overground, DLR, trams, buses | searched online | ✔ TfL Unified API |

There are two kinds of system:

* **Railroads** (Metro-North, LIRR, NJ Transit, MBTA Commuter Rail): the
  tracker downloads the timetable of every station once and keeps it in
  flash. Live data is added on top. If live data is down, it carries on
  from the timetable (shown by the ○ mark).
* **Buses, subway and London:** far too many stops to store, so stops are
  searched online during setup and departures come live.

Clocks follow the city: 12-hour EST/EDT in New York and Boston, 24-hour
GMT/BST in London.

![London and bus examples](docs/round-london-bus.png)

![Other railroads](docs/round-railroads.png)

\*NJ Transit gives live data only to registered developers. Getting an
account is free, but NJ Transit approves each one by hand.

**Getting an NJ Transit account.** The setup page shows these steps, with
a button to NJ Transit's registration page, when an NJ Transit station is
picked:
1. Register at [developer.njtransit.com](https://developer.njtransit.com/registration/register)
   on a phone or computer with internet. The tracker's own setup Wi-Fi has
   none.
2. Enter your name, email, phone and address, then the code NJ Transit
   emails you.
3. Choose a **user ID** and password. The user ID (like `LAIRD`) is what
   the tracker needs, not your email address.
4. Select **GTFS-RAIL**, the live train times the tracker uses. RailData,
   GTFS-BUS and BUSDATA are optional extras. Accept the terms and submit.
5. Wait for the approval email. Ours took **4½ days** (submitted Sunday
   morning, approved Thursday evening).

Once the email arrives, enter the user ID and password on the setup page
and press **Check login**. It tries the login right away from the tracker
and says in words what NJ Transit answered:
* the login works;
* a wrong password, or an account not approved yet;
* an email address given instead of the user ID;
* the day's logins used up.

**A refused login is never retried by itself.** NJ Transit allows only 10
logins a day per account, and a wrong password stays wrong. The setup page
keeps showing the refusal until you enter a new login or press Check login.
Its help links go to NJ Transit's developer site, where you can:
* sign in to test the password and see whether the account is approved
  (its dashboard shows each API as Pending, Approved or Active);
* reset a forgotten password.

Other failures (no internet, NJ Transit's server down) are retried by
themselves at growing intervals. After NJ Transit's own "daily limit" reply
the tracker tries once after midnight, when the count resets.

A check that gets a new token keeps it for live data and proves it with
one small request that NJ Transit doesn't limit, so a successful check
never wastes a login. From a computer,
`LIVECHECK_njtUser=... LIVECHECK_njtPass=... ./livecheck check njt` runs
the same code.

**Every NJ Transit API.** `lib/traincore/njt_api.h` covers every read-only
call of NJ Transit's four developer APIs:
* **RailData:** departure boards with track and status, train stop lists,
  station messages, train positions.
* **Rail GTFS:** the schedule, plus live trip updates, alerts and vehicle
  positions.
* **Bus data:** routes, stops, the live departure board at a stop, bus
  positions.
* **Bus GTFS:** the bus schedule and live feeds.

Each API has its own token, kept across restarts and renewed only when NJ
Transit rejects it. To try any call from a computer:
`./livecheck njt list`, then for example
`./livecheck njt rail getTrainSchedule19Rec station=PJ line=`. The bus API's
operator console (dispatching and cancelling trips) is deliberately left
out.

The MBTA and TfL work without keys; free keys can be added on
the setup page for higher rate limits.

**How many cities can it support?** There is no fixed limit in the
firmware: each city is one entry in a list, and one firmware serves all of
them. What a city needs is public transit data:
* **Live departures:** a GTFS-realtime feed or a JSON API.
* **For railroads:** a published GTFS timetable.

Most large transit agencies in North America, Europe and Australia publish
both. Some examples that would fit the existing code with little more than
a new provider file:
* GTFS-realtime: Chicago Metra, SEPTA, Caltrain, Toronto GO, Sydney.
* JSON APIs: the Paris RATP, Germany's DB, Dutch NS, Swiss SBB.

A tracker downloads only the timetables of the city it is set to: up to
1 MB, which holds a system several times the size of Metro-North. See
[Adding a city](#adding-a-city).

## What you need

* **A board.** Any of these:
  * **Waveshare ESP32-C3-LCD-0.71:** 0.71" round, 160×160. This is the main
    target.
  * ESP32-2432S028R "Cheap Yellow Display" (2.8", 320×240).
  * LilyGO T-Display (1.14", 240×135).
* **A USB-C cable** and a computer with **Chrome or Edge**, once, to install
  the firmware.
* **2.4 GHz Wi-Fi** with internet access. ESP32 chips can't join 5 GHz-only
  networks.
* **A phone** to set it up.

## Installing the firmware

You do this once per tracker. After that it updates itself.

1. Download **`traintracker-<board>.bin`** for your board from the
   [latest release](https://github.com/laird/traintracker/releases/latest):

   | Board | File |
   |---|---|
   | Waveshare ESP32-C3-LCD-0.71 (round) | `traintracker-c3round.bin` |
   | ESP32-2432S028R "Cheap Yellow Display" | `traintracker-cyd.bin` |
   | LilyGO T-Display | `traintracker-tdisplay.bin` |

   The same file works in every city. (The `-app.bin` files and
   `manifest.json` are for trackers updating themselves; ignore them.)

2. Plug the board into your computer.

3. Open [espressif.github.io/esptool-js](https://espressif.github.io/esptool-js/)
   in Chrome or Edge and click **Connect**. Pick the board's port: "USB JTAG/serial
   debug unit" for the round board, or a CH340/CP210x port for the others.
   * If no port appears on the round board, hold its **BOOT** button, tap
     **RESET**, release **BOOT**, and try again.

4. Set **Flash Address** to `0x0`, choose the file, and click **Program**.
   It takes about a minute.

5. Press **RESET** (or unplug and replug). The logo appears, then a QR code.

From a terminal instead:

```sh
pip install esptool
esptool.py write_flash 0x0 traintracker-c3round.bin
```

The file is a complete image: bootloader, partition table and firmware.
Flashing it over USB erases nothing else. If you switch from a
much older build that had a different flash layout, run
`esptool.py erase_flash` first; you'll then redo the setup.

## Setting it up

No app and no computer: just your phone.

![Power-on logo and setup screens](docs/round-setup.png)

1. **Scan the WIFI code** on the screen with your phone's camera. Your phone
   joins the tracker's own setup network, `TT-XXX`. Its password is random
   each time and travels only in the code.
2. **The setup page opens by itself**, like a hotel Wi-Fi login. If it
   doesn't, the screen changes to a **SETUP** code: scan that, or browse to
   `http://192.168.4.1/`.
3. **Fill in the page:**
   * **Wi-Fi:** your home network (scanned for you) and its password.
   * **City:** New York, Boston or London.
   * **Station or stop:** type part of the name ("Irvington") and pick from
     the list, which says which system each belongs to ("Irvington ·
     Metro-North").
     * London: search by stop or station name.
     * Boston buses: search by route number.
   * **Direction:** labeled by where the trains go: "To Grand Central", or
     "To Croton-Harmon, Poughkeepsie".
     * Stations several lines serve also offer per-line choices.
     * London asks for a platform ("Victoria · Northbound - Platform 6").
     * Buses ask for the side of the road ("Stop OP, towards Marble Arch").
   * **Logins and keys:** only for the system you picked.
   * **When to leave:** the minute values above.

   For example: **New York → "Irvington" → Irvington · Metro-North → To
   Grand Central.**

4. **Tap Save.** The tracker restarts, joins your Wi-Fi and starts counting
   down.

<img src="docs/setup-stop.png" alt="Picking a stop: city, station, direction" width="300">

**First setup with a railroad:** the tracker has no timetables until it is
online. If your station can't be found yet, just save your Wi-Fi and city.
The tracker joins your network and downloads its city's timetables, which
takes under a minute. It then shows a **SETUP** code that opens the same
page from your home network. Pick your station there.

### Later

* **Settings page:** from any device on your Wi-Fi, open
  **http://traintracker-xxx.local/**. The name is unique to each tracker,
  so several in one home don't clash; short-press BOOT to see yours. The
  tracker announces itself with zeroconf (mDNS/Bonjour), so it also appears
  in browsers and apps that list local services. The IP address works too.
* **Short-press BOOT:** shows the stop, line, whether live data is working
  ("Metro-North live 9:14", or why not: "No live data: login refused"),
  the settings address
  and the IP address for a few seconds.
* **Hold BOOT for 2 seconds:** brings back the setup codes, for example to
  move the tracker to a new Wi-Fi.
* **If your Wi-Fi can't be joined at start-up** for 30 seconds, the setup
  codes come back by themselves. While nobody is using them, the tracker
  retries your Wi-Fi every 3 minutes.
* **If your Wi-Fi drops while running,** the tracker keeps counting down
  from the timetable and keeps reconnecting. After a minute it also opens
  its setup Wi-Fi, and the board alternates with a **Wi-Fi lost** code that
  joins it, so you can pick another network or fix the password from your
  phone. It closes again as soon as your Wi-Fi is back.
* **If a login stops working** (NJ Transit refuses it), the board
  alternates with a **Login failed** code that opens the settings page,
  where the login can be fixed and checked.

![Wi-Fi lost and login failed](docs/round-fix.png)

The settings page also says whether live data is working ("Live data:
updated 9:14 PM"), or since when and why not ("unavailable since 8:50 PM
(no connection): showing the timetable").

Settings live in flash and survive power cuts and firmware updates.

## Keeping itself up to date

| What | How often | Where from | Kept when off |
|---|---|---|---|
| Live times, delays, tracks | every 30 s | each system's live API | no (not needed) |
| Railroad timetables | renewed 3 days before they run out | the `timetables` release on GitHub | ✔ in flash |
| Firmware | checked daily, installed 2–4 am | the latest GitHub release | ✔ |
| Clock | at start-up and hourly | NTP (or the MTA feed's timestamp) | |

### Timetables

* **Publishing:** every Monday a GitHub workflow builds fresh timetables
  from each railroad's published schedule (GTFS). It publishes them as
  `.ttd` files with an `index.json` listing each one's version and dates.
* **Renewing:** each timetable covers a range of dates. The tracker uses
  it until three days before it runs out, then downloads the newest
  published one. It checks daily, and retries hourly while a download
  keeps failing.
* **Storing:** timetables are kept in their own 1 MB flash area, so they
  survive power-off. The directory of what's stored is written last, so an
  interrupted download leaves the previous set intact. A damaged entry is
  detected and downloaded again.
* **Checking:** the setup page shows how long the current timetable is
  valid.

### Firmware

The tracker checks the latest release once a day. When there's a newer
version for its board, it installs it between 2 and 4 am. The setup page
shows the running version, and an **Update now** button when an update is
available. See [Safe firmware updates](#safe-firmware-updates).

## Safe firmware updates

An update cannot brick the tracker. It can fail, and then the tracker keeps
running the firmware it had.

1. **Two firmware slots.** Flash holds two 1.4 MB app slots
   (`partitions.csv`). An update is written only into the slot that is
   *not* running; the running firmware is never touched.
2. **Verified before use.** The release's `manifest.json` lists each
   image's exact size and SHA-256 hash, and is fetched over HTTPS with
   verified certificates. The tracker refuses an image that is:
   * too short or too long;
   * corrupted (the hash doesn't match);
   * interrupted (Wi-Fi drops or power goes);
   * too big for the slot.

   ESP-IDF then checks the image's header, chip type and checksum.
3. **Atomic switch.** Choosing the boot slot is a single write to the
   `otadata` partition. That partition keeps two copies with sequence
   numbers and CRCs, so a power cut at any moment leaves either the old
   firmware or the new one bootable, never neither.
4. **Probation.** New firmware boots "pending verification". It confirms
   itself only after it has reached the internet: real departures fetched,
   or the release server reached over HTTPS. Until then:
   * **any crash, hang or reset** makes the bootloader go back to the
     previous firmware;
   * **not online within 15 minutes:** it rolls itself back.
5. **No retry loops.** A version that had to be rolled back is remembered
   and not installed again; the next release is.
6. **Nothing else changes.** Updates never rewrite the bootloader, the
   partition table, your settings or the stored timetables.
7. **USB still works.** The ESP32's ROM bootloader can't be overwritten, so
   flashing over USB always works as a last resort.

The update logic is tested on the host (`test/test_ota`): correct images
install byte for byte; corrupted, truncated, oversized, offline and server
error cases never mark an image bootable. Device side:
`src/ota_device.cpp`. Core: `lib/traincore/ota.cpp`.

## How it works

```
lib/traincore/        everything testable on a PC
  provider.h          the interface each transit system implements
  providers/          the city modules: registry.cpp (cities, time zones, font packs),
                      rail.cpp, tfl.cpp, mbta_local.cpp (each with its line colors)
  gtfs_rt.cpp         streaming GTFS-realtime decoder (no protobuf library)
  mbta_v3.cpp njt.cpp JSON / login handling for those APIs
  network.cpp         timetables: stations, lines, directions, departures
  netblob.cpp         the downloadable .ttd timetable format
  timetable_sync.cpp  download + store timetables and font packs, renew on expiry
  fontpack.cpp        city font packs: validation and lookup
  ota.cpp sha256.cpp  firmware update download and verification
  urgency.cpp         colors and messages from the minute settings
  settings.cpp        settings and the setup form's fields
src/                  the device: display, Wi-Fi, setup portal, flash, OTA
tools/                timetable and font generators, CA bundle, release manifest, mockups, livecheck
fonts/                the free look-alike typefaces, with their licences
```

* **Live data**, every 30 s, over HTTPS:
  * **Metro-North and LIRR:** the MTA's GTFS-realtime feeds, 60–120 KB
    each. They are decoded as they stream in, including the MTA's own
    extension for track and train status.
  * **NJ Transit:** its RailData API, which also returns GTFS-realtime. The
    tracker logs in with your account to get a token and uses that token
    for each request.
    * **Login limit:** tokens last 24 hours. NJ Transit allows 10 token
      requests a day per account, counted with `isValidToken` and reset at
      midnight. The tracker uses at most 6 in any 24 hours, leaving the
      rest for you. The data requests themselves aren't limited.
    * **Restarts:** the token is kept in flash, so restarts and updates
      don't use logins.
    * **Rejected token:** it logs in again only when NJ Transit rejects the
      token (HTTP 500 "Invalid token."), at least 10 minutes apart.
    * **Failed logins:** it waits longer after each one (20, 40, 80
      minutes, up to 6 hours), and starts afresh when you change the login.
    * **While it can't log in:** the timetable is used.
  * **MBTA:** the V3 API's predictions for your stop and route only, a few
    KB of JSON.
  * **TfL:** the Unified API's arrivals for your stop and line.
* **Direction:** "toward the city" comes from each railroad's own
  `direction_id`. For each station, the generator records which stations
  follow it on inbound and on outbound trips, so a live train's next stop
  tells which way it is going. This stays right on lines that curve back,
  such as LIRR's Far Rockaway branch, where distance would get it wrong.
* **Timetables:** every departure from every station, 4 bytes each, in a
  compact binary format. All four railroads take about 700 KB. A tracker
  stores only its own city's.
* **HTTPS:** connections are verified against Mozilla's root certificates
  (`certs/x509_crt_bundle.bin`, made by `tools/gen_ca_bundle.py`).
* **Display:** TFT_eSPI. Frames are drawn off-screen and pushed in one go,
  so there is no flicker. Rim letters are drawn upright, then rotated into
  place with 4×4 anti-aliasing.
* **Flash layout (4 MB):**

  | Partition | Size | Holds |
  |---|---|---|
  | `nvs` | 20 KB | settings |
  | `otadata` | 8 KB | which slot boots |
  | `app0`, `app1` | 1.4 MB each | firmware slots |
  | `ttdata` | 1 MB | timetables |
  | `coredump` | 64 KB | crash dumps |

## Building from source

Install [PlatformIO](https://platformio.org/install), either the CLI or the
VS Code extension. Then:

```sh
pio run -e c3round -t upload     # Waveshare ESP32-C3-LCD-0.71 (default)
pio run -e cyd -t upload         # ESP32-2432S028R "Cheap Yellow Display"
pio run -e tdisplay -t upload    # LilyGO T-Display
pio device monitor               # log: each fetch, timetable and update check
pio test -e native               # tests, on your computer
```

**On Arch Linux / Omarchy:**

```sh
sudo pacman -S --needed git python-pipx
pipx install platformio && pipx ensurepath   # then open a new terminal
sudo usermod -aG uucp $USER                  # serial port access; log out and back in
git clone https://github.com/laird/traintracker && cd traintracker
pio run -e c3round -t upload                 # board on USB-C: shows up as /dev/ttyACM0
```

**Building on one machine, board plugged into another** (e.g. over
Tailscale):
* **Build where the board is:** the simplest way. `ssh nuc-1`, clone, and
  `pio run -e c3round -t upload` there.
* **Build elsewhere, flash over the network:** on the machine with the
  board, run `esp_rfc2217_server.py -p 4000 /dev/ttyACM0`, which comes with
  esptool. Then on the build machine run
  `pio run -e c3round -t upload --upload-port rfc2217://nuc-1:4000`.
* **No build at all:** use the release file and the browser flasher (see
  [Installing the firmware](#installing-the-firmware)) in Chromium on the
  machine with the board.

Each build also writes a complete image, `.pio/build/<env>/traintracker-<env>.bin`,
to flash at 0x0 (`tools/merge_firmware.py`).

Local builds report version `dev`. A dev build treats any release as newer,
so a tracker running one updates itself to the latest release at night. Set
`OTA_MANIFEST_URL` to `""`, or build with
`-D FW_VERSION=\"v99.0.0\"`, to keep your own build.

| Board | Env | Screen | Notes |
|---|---|---|---|
| Waveshare ESP32-C3-LCD-0.71 | `c3round` | 0.71" 160×160 round, GC9D01 | MOSI 7, SCLK 6, CS 5, DC 4, RST 8; BOOT = GPIO 9 |
| ESP32-2432S028R (CYD) | `cyd` | 2.8" 320×240 ILI9341 | RGB LED mirrors the color |
| LilyGO T-Display | `tdisplay` | 1.14" 240×135 ST7789 | |

**The GC9D01 panel:** TFT_eSPI has no GC9D01 driver. The firmware uses its
GC9A01 driver for the SPI transport (the same window and write commands).
It then resets the panel and sends the init sequence from Waveshare's demo
(`src/display.cpp`).

**Build options** (`include/config.h`; override with `-D NAME=value`):

| Option | Default | Meaning |
|---|---|---|
| `FETCH_INTERVAL_S` | `30` | live refresh period |
| `TIMETABLE_URL` | this repo's `timetables` release | where timetables are downloaded from |
| `TIMETABLE_RENEW_DAYS` | `3` | renew this many days before a timetable ends |
| `OTA_MANIFEST_URL` | this repo's latest release | where firmware updates come from |
| `OTA_INSTALL_FROM`, `OTA_INSTALL_TO` | `2`, `4` | install updates between these hours |
| `OTA_PROVE_WITHIN_S` | `900` | new firmware must get online within this, or it rolls back |
| `FW_VERSION` | `dev` | set by the release build from the tag |
| `MDNS_NAME` | `traintracker` | `http://<name>-xxx.local/` |
| `WIFI_CONNECT_TIMEOUT_S` | `30` | open setup if Wi-Fi isn't joined by then |
| `SETUP_HOLD_MS` | `2000` | BOOT hold time to open setup |
| `GC9D01_MADCTL` | `0x00` | `0x08` if red and blue are swapped on the round screen |

To sell or give away trackers that update from **your own** fork, change
`TIMETABLE_URL` and `OTA_MANIFEST_URL` to your repository and publish
releases there.

## Publishing releases

Two GitHub workflows do all of it:

* **`.github/workflows/build.yml`** runs on every push and pull request. It
  runs the tests and builds all three boards. The images are kept as a
  workflow artifact.

  **Pushing a tag** like `v1.2.0` also publishes a GitHub release with:
  * `traintracker-<board>.bin`: complete image for USB installs;
  * `traintracker-<board>-app.bin`: firmware only, for self-updates;
  * `manifest.json`: version, size and SHA-256 of each app image.

  The release is marked *latest*, so every tracker installs it the
  following night:

  ```sh
  git tag v1.2.0 && git push origin v1.2.0
  ```

* **`.github/workflows/timetables.yml`** runs every Monday (or from
  Actions → timetables → Run workflow). It rebuilds every railroad's
  timetable from the published GTFS and each city's font pack
  (`tools/gen_fonts.py`). It checks them with the tests, then uploads
  `*.ttd` and `index.json` to the `timetables` release. That
  release is never marked latest, so it doesn't interfere with firmware
  updates.

  It also runs for every release tag, so the first release creates the
  `timetables` release. Until one of these has run, trackers have no
  railroad timetables or fonts to download.

To regenerate timetables locally:

```sh
python3 tools/gen_schedule.py        # all railroads
python3 tools/gen_schedule.py mbta   # just one
python3 tools/gen_fonts.py           # the cities' font packs (needs Pillow)
```

This writes `build/timetables/*.ttd` plus `index.json`, which trackers
download. It also writes `lib/traincore/data/*.h`, used by the tests and by
builds with timetables compiled in.

## Adding a city

Everything city-specific lives in `lib/traincore/providers/`. The screens
and the setup page are generic. Adding a system is usually one new file
plus two lines in `registry.cpp`, and a test suite:
* **Search providers** use an online API: no data to prepare.
* **Timetable providers** add a railroad to `tools/gen_schedule.py`.
* **Look:** the city's line colors go in its provider. Its typeface goes in
  `fonts/` and `tools/gen_fonts.py`.

The step-by-step guide is [docs/ADDING_A_CITY.md](docs/ADDING_A_CITY.md).
`tools/livecheck` tries a provider against the real API from your
computer.

## Tests

```sh
pio test -e native                         # everything; no network needed
pio test -e native -f test_provider_tfl    # one suite
```

Each transit provider has its own suite. Each runs against recorded real
responses (`test/data/`) through a mock fetcher, including failures:

| Suite | Covers |
|---|---|
| `test_provider_mnr` | Live feed at every station, delays, offline search and directions, HTTP and garbage errors, timetable |
| `test_provider_lirr` | Live feed (`direction_id`) at every station, the curving Far Rockaway branch, errors |
| `test_provider_njt` | Login form, token reuse, rejection, expiry and rate limit, credentials, search, timetable |
| `test_provider_mbta` | V3 predictions, API key header, API error documents, search and directions |
| `test_provider_mbtabus` | Route search, unknown route, offline, bus and subway predictions, key, errors |
| `test_provider_tfl` | Search, station platforms, bus stop pairs, single stops and hubs, arrivals, app key, errors |
| `test_timetable_sync` | Download, store, survive power-off, skip when current, renew near expiry, truncated download, offline, no room, damaged flash repaired; city font packs fetched, kept and validated |
| `test_ota` | SHA-256 test vectors, version ordering, manifest checks, installs that must never commit a bad image |
| `test_core` | GTFS-realtime decoding, timetables across midnight and past their end, downloaded vs compiled tables, settings forms, colors and timing |

## Troubleshooting

* **Phone didn't open the setup page:** after joining `TT-XXX`, scan the
  SETUP code that appears, or browse to `http://192.168.4.1/`.
* **Can't find my station during first setup:** the railroad timetables
  download once the tracker is online. Save Wi-Fi and city, then use the
  SETUP code it shows.
* **"Timetables / Downloading…" stays, or no railroad stations:** has the
  `timetables` release been published (see
  [Publishing releases](#publishing-releases))? `pio device monitor` shows
  each download.
* **Shows ○ although Wi-Fi works:** the live API isn't answering. The log
  shows each fetch's HTTP status. For NJ Transit, check your login.
* **`traintracker-xxx.local` doesn't open:** some Android versions and
  guest networks don't support `.local` names. Use the IP address shown by
  a short press of BOOT.
* **Update failed:** the setup page says why, and which version is running.
  The tracker tries again the next day, or with **Update now**.
* **Round screen blank or garbled:** the panel init comes from Waveshare's
  demo. If their demo works and this doesn't, please open an issue.
* **Colors swapped:** on the round screen, build with
  `-D GC9D01_MADCTL=0x08`. On a CYD, try `ILI9341_DRIVER` or
  `-D TFT_INVERSION_ON=1`.
