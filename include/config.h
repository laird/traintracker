#pragma once
// User-tunable settings. Defaults can also be overridden with -D build flags.

// The sweet spot, in minutes: the screen is pure green when the next train
// leaves in this many minutes (e.g. your walk/drive to the platform).
#ifndef IDEAL_MINUTES
#define IDEAL_MINUTES 10
#endif

// Trains leaving sooner than this are treated as missed and skipped, so the
// big number always shows a train you can still catch. Set 0 to show all.
#ifndef MIN_MINUTES
#define MIN_MINUTES 3
#endif

// GTFS stop ids: 25 = Irvington, 1 = Grand Central. Change both and re-run
// tools/gen_schedule.py --origin/--dest for another station pair.
#ifndef ORIGIN_STOP_ID
#define ORIGIN_STOP_ID "25"
#endif
#ifndef DEST_STOP_ID
#define DEST_STOP_ID "1"
#endif

// Metro-North GTFS-realtime feed (public, no API key needed).
#ifndef FEED_URL
#define FEED_URL "https://api-endpoint.mta.info/Dataservice/mtagtfsfeeds/mnr%2Fgtfs-mnr"
#endif

// How often to refresh live data, and how long it stays trustworthy.
#ifndef FETCH_INTERVAL_S
#define FETCH_INTERVAL_S 30
#endif
#ifndef LIVE_MAX_AGE_S
#define LIVE_MAX_AGE_S 300
#endif

// POSIX TZ string for New York (handles daylight saving).
#ifndef TZ_INFO
#define TZ_INFO "EST5EDT,M3.2.0,M11.1.0"
#endif

// Brightness of the onboard RGB LED (0-255), where the board has one.
#ifndef LED_BRIGHTNESS
#define LED_BRIGHTNESS 60
#endif
