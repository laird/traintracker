# traintracker

A small ESP32 display that shows **the next Metro-North train from your
station**. The whole screen changes color with the time left before it
leaves. **Your ideal time (10 minutes by default) is pure green.**

Built for the **Waveshare ESP32-C3-LCD-0.71** (0.71" round 160×160 screen).
It also runs on the ESP32 "Cheap Yellow Display" and the LilyGO T-Display.

![Round screen mockups: 4, 10, 13 and 27 minutes, then the two setup QR codes](docs/round-screens.png)

*Mockups drawn with TFT_eSPI's real fonts and the same layout as the firmware
(`tools/mockup/render.py`).*

| Minutes left | Color | Says |
|---|---|---|
| under half the ideal | red | Run! |
| up to ideal − 1.5 | orange → yellow | Hurry! |
| ideal ± 1.5 | **green** | Leave now |
| up to ideal + 5 | green → teal | Get ready |
| more | teal → blue → indigo | Relax |

The round screen shows the current time with a data-source mark beside it:
* ● live data
* ○ timetable only
* × no Wi-Fi

Below the clock are the minutes left, what to do, and the departure time with
the train's last stop.

## Setting it up (no computer needed)

1. **Power it on.** With no settings saved, the screen shows a QR code.
2. **Scan the QR code with your phone's camera.** It joins the tracker's own
   setup Wi-Fi, named `TrainTracker-XXXX`.
   On the bigger screens, the network name and password are also printed next
   to the code.
3. **Fill in the page that opens**, the same way a hotel Wi-Fi login page pops
   up. If it doesn't open, the screen switches to a second QR code that opens
   `http://192.168.4.1/`. Choose:
   * your home Wi-Fi and its password
   * the **line**, or "Any line"
   * the **station**
   * the **direction**: toward NYC (Grand Central) or away
   * the **ideal minutes**: when the screen is green
   * **hide trains under N minutes**: trains you can't make anyway
4. **Tap Save.** The tracker restarts, joins your Wi-Fi and starts counting
   down.

<img src="docs/setup-page.png" alt="The setup page on a phone" width="300">

**To change settings later**, either:
* from any device on the same Wi-Fi, open **http://traintracker.local/**, or
  the IP address shown below, or
* **hold the BOOT button for 2 seconds** to bring back the setup QR code.

**Short-press BOOT** to show the station, line, direction and the settings
address for a few seconds.

If the saved Wi-Fi can't be reached for 30 seconds, the setup QR code comes
back on its own. While nobody is using it, the tracker retries your Wi-Fi
every 3 minutes.

## How it works

* **Live data:** every 30 s the tracker downloads the MTA's public
  [GTFS-realtime feed](https://api-endpoint.mta.info/Dataservice/mtagtfsfeeds/mnr%2Fgtfs-mnr)
  for Metro-North. No API key is needed. The feed is about 120 KB.
  `lib/traincore/gtfs_rt.cpp` decodes it as it streams in, without a protobuf
  library. It keeps trains that stop at your station on your line.
  * **Direction:** a train counts as "toward NYC" if its next stop is closer
    to Grand Central. On the Metro-North timetable this matches the official
    `direction_id` for all 386,461 stop-to-stop hops, including the branch
    shuttles.
  * Delays and cancellations are included.
* **Timetable fallback:** `lib/traincore/network_data.h` has every
  departure from all 111 stations, about 520 KB in flash. It is used when
  Wi-Fi or the feed is down. It also fills in trains beyond the feed's
  ~6-hour window. It also supplies the station list for the setup page.
* **Time:** comes from NTP, or from the feed's timestamp. New York time,
  including daylight saving.
* **Settings:** stored in flash (NVS). They survive power cuts and firmware
  updates.

## Flashing

Install [PlatformIO](https://platformio.org/install), either the CLI or the
VS Code extension. Then plug the board into USB-C:

```sh
pio run -e c3round -t upload     # Waveshare ESP32-C3-LCD-0.71 (default)
pio run -e cyd -t upload         # ESP32-2432S028R "Cheap Yellow Display"
pio run -e tdisplay -t upload    # LilyGO T-Display
pio device monitor               # optional: shows each feed fetch and the setup password
```

If the C3 board isn't detected, hold **BOOT**, tap **RESET**, release
**BOOT**, then upload again.

| Board | Env | Screen | Notes |
|---|---|---|---|
| Waveshare ESP32-C3-LCD-0.71 | `c3round` | 0.71" 160×160 round, GC9D01 | Pins from Waveshare's wiki: MOSI 7, SCLK 6, CS 5, DC 4, RST 8. BOOT = GPIO 9. |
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
| `WIFI_CONNECT_TIMEOUT_S` | `30` | Open setup if the saved Wi-Fi isn't joined by then |
| `SETUP_HOLD_MS` | `2000` | BOOT hold time to open setup |
| `MDNS_NAME` | `traintracker` | `http://<name>.local/` on your network |
| `GC9D01_MADCTL` | `0x00` | Set `0x08` if red and blue are swapped on the round screen |

## Updating the timetable

Metro-North publishes new timetables a few times a year. The bundled one
covers **Nov 19 2026 – May 22 2027**. After that date, the fallback guesses
from the same weekday, and the big screens show `SCHED*`. Live data is
unaffected. To refresh it:

```sh
python3 tools/gen_schedule.py      # downloads the current GTFS and rewrites network_data.h
pio run -e c3round -t upload
```

## Tests

```sh
pio test -e native
```

These run on your computer, not the board. They cover:
* the decoder, against synthetic feeds and a captured real feed, for every
  station and both directions
* timetable lookups, including trains after midnight and past the end of the
  timetable
* other lines, such as Stamford on the New Canaan branch
* settings-form handling
* the Wi-Fi QR text
* the color mapping

## Troubleshooting

* **Round screen blank or garbled:** check the serial monitor for errors.
  The panel init comes from Waveshare's Arduino demo for this board. If their
  demo works and this doesn't, please open an issue.
* **Colors look wrong:** on the round screen, set `GC9D01_MADCTL` to `0x08`.
  On a CYD, try `ILI9341_DRIVER` instead of `ILI9341_2_DRIVER`, or add
  `-D TFT_INVERSION_ON=1`.
* **Shows ○ / `SCHED` with Wi-Fi up:** `pio device monitor` prints the HTTP
  status, or the decode error, for each fetch.
* **Phone didn't open the setup page:** after joining `TrainTracker-XXXX`,
  scan the second QR code, or browse to `http://192.168.4.1/`.
