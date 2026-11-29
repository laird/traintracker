# traintracker

An ESP32 display that shows the **next Metro-North train from Irvington, NY to
Grand Central**. The whole screen changes color to show how long you have
before it leaves. **10 minutes is ideal (pure green).**

![Screen mockups and color scale](docs/preview.png)

*(Mockup: the real screen uses TFT_eSPI's built-in fonts.)*

| Minutes left | Color | Message |
|---|---|---|
| < 5 | red | Run for it! |
| 5 – 8.5 | orange → yellow | Hurry - go now! |
| 8.5 – 11.5 | **green** | Perfect - leave now |
| 11.5 – 15 | green → teal | Get ready |
| > 15 | teal → blue → indigo | Relax |

The screen shows:
* the big countdown in minutes
* a short message telling you what to do
* the departure time and the arrival time at Grand Central
* the train after it
* where the data came from (`LIVE` or `SCHED`)

On the Cheap Yellow Display, the onboard RGB LED glows the same color.

## How it works

* **Live data:** the firmware downloads the MTA's public
  [GTFS-realtime feed](https://api-endpoint.mta.info/Dataservice/mtagtfsfeeds/mnr%2Fgtfs-mnr)
  for Metro-North every 30 s. No API key is needed. The feed is about 120 KB.
  `lib/traincore/gtfs_rt.cpp` decodes it as it streams in, without buffering
  it or using a protobuf library. It keeps trains that stop at Irvington
  (stop `25`) and then later at Grand Central (stop `1`). Delays and
  cancellations are therefore included.
* **Timetable fallback:** `lib/traincore/schedule_data.h` holds the published
  Irvington → GCT timetable, about 7 KB. It is used when Wi-Fi or the feed is
  down. It also fills in trains beyond the live feed's ~6-hour window.
* **Time:** comes from NTP, or from the feed's timestamp if NTP is blocked.
  Daylight saving is handled.
* **Missed trains:** a train leaving in under `MIN_MINUTES` (default 3) counts
  as missed. The big number always shows a train you can still catch.

## Hardware

Pick one. Either works out of the box:

| Board | PlatformIO env | Screen |
|---|---|---|
| ESP32-2432S028R "Cheap Yellow Display" | `cyd` (default) | 2.8" 320×240 ILI9341 + RGB LED |
| LilyGO T-Display (ESP32) | `tdisplay` | 1.14" 240×135 ST7789 |

For other ESP32 + TFT boards, copy an env in `platformio.ini` and change the
`TFT_*` pin flags.

## Setup

1. Install [PlatformIO](https://platformio.org/install), either the CLI or the
   VS Code extension.
2. Copy the Wi-Fi settings template and fill in your network:
   ```sh
   cp include/secrets.example.h include/secrets.h
   ```
3. Plug in the board over USB and flash it:
   ```sh
   pio run -e cyd -t upload        # or: -e tdisplay
   pio device monitor              # optional: shows each feed fetch
   ```

### Settings (`include/config.h`)

| Setting | Default | Meaning |
|---|---|---|
| `IDEAL_MINUTES` | `10` | Minutes-to-departure that shows pure green; the other colors scale with it |
| `MIN_MINUTES` | `3` | Hide trains leaving sooner than this |
| `ORIGIN_STOP_ID` / `DEST_STOP_ID` | `"25"` / `"1"` | GTFS stop ids (Irvington / Grand Central) |
| `FETCH_INTERVAL_S` | `30` | Live refresh period |
| `LED_BRIGHTNESS` | `60` | RGB LED brightness (CYD) |

## Updating the timetable

Metro-North publishes new timetables a few times a year. The bundled one
covers **Nov 19 2026 – May 22 2027**. After that date the footer reads
`SCHED*` and the fallback guesses from the same weekday in the old timetable.
Live data is unaffected. To refresh it:

```sh
python3 tools/gen_schedule.py     # downloads the current GTFS zip and rewrites schedule_data.h
pio run -e cyd -t upload
```

For a different station, find its `stop_id` in the GTFS `stops.txt`. Pass it
as `--origin`/`--dest` and set the same ids in `config.h`.

## Tests

```sh
pio test -e native
```

These run on your computer, not the board. They cover:
* the decoder, against synthetic feeds and a real captured feed in `test/data/mnr.pb`
* timetable lookups, including trains after midnight and running past the end of the timetable
* the color mapping

## Troubleshooting

* **Colors look inverted / wrong on a CYD:** some batches use different
  panels. Try replacing `ILI9341_2_DRIVER` with `ILI9341_DRIVER`, or add
  `-D TFT_INVERSION_ON=1` (or `OFF`).
* **Footer stays `SCHED` with Wi-Fi up:** watch `pio device monitor`. It
  prints the HTTP status, or the decode error, for each fetch.
