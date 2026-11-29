#pragma once
// Build-time settings. Station, line, direction, Wi-Fi and the color bands
// are chosen on the device's setup page instead (stored in flash).

// Live data (public, no API keys needed):
//   Metro-North and LIRR: MTA GTFS-realtime feeds.
//   MBTA: V3 API predictions for your station (see lib/traincore/mbta_v3.h).
//     Optionally -D MBTA_API_KEY=\"...\" (free) to lift the 20 requests/min limit.
//   NJ Transit: RailData GTFS-RT with the user's own developer login (setup
//     page); without one it runs on its timetable.
#ifndef MNR_FEED_URL
#define MNR_FEED_URL "https://api-endpoint.mta.info/Dataservice/mtagtfsfeeds/mnr%2Fgtfs-mnr"
#endif
#ifndef LIRR_FEED_URL
#define LIRR_FEED_URL "https://api-endpoint.mta.info/Dataservice/mtagtfsfeeds/lirr%2Fgtfs-lirr"
#endif

// How often to refresh live data, and how long it stays trustworthy.
#ifndef FETCH_INTERVAL_S
#define FETCH_INTERVAL_S 30
#endif
#ifndef LIVE_MAX_AGE_S
#define LIVE_MAX_AGE_S 300
#endif

// POSIX TZ string for New York and Boston (EST/EDT, handles daylight saving).
#ifndef TZ_INFO
#define TZ_INFO "EST5EDT,M3.2.0,M11.1.0"
#endif

// Setup Wi-Fi network: "<prefix>-XXX" (XXX from the chip's MAC). Keep the
// prefix at 2 characters so the join QR code stays version 2 (25x25), the
// largest modules the round screen can show. Its password is random per boot
// and only shown in the QR code (and as text on the bigger screens).
#ifndef SETUP_AP_PREFIX
#define SETUP_AP_PREFIX "TT"
#endif

// Name on the home network: http://traintracker.local/ opens the settings page.
#ifndef MDNS_NAME
#define MDNS_NAME "traintracker"
#endif

// Give up joining the saved Wi-Fi after this long and open the setup network.
#ifndef WIFI_CONNECT_TIMEOUT_S
#define WIFI_CONNECT_TIMEOUT_S 30
#endif

// Hold the setup button (BOOT) this long to reopen setup.
#ifndef SETUP_HOLD_MS
#define SETUP_HOLD_MS 2000
#endif

// Brightness of the onboard RGB LED (0-255), where the board has one.
#ifndef LED_BRIGHTNESS
#define LED_BRIGHTNESS 60
#endif

// GC9D01 memory-access-control byte (round display). 0x00 matches Waveshare's
// demo; use 0x08 if red and blue come out swapped on your panel.
#ifndef GC9D01_MADCTL
#define GC9D01_MADCTL 0x00
#endif
