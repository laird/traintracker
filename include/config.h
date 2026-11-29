#pragma once
// Build-time settings. Station, line, direction, Wi-Fi and the color bands
// are chosen on the device's setup page instead (stored in flash).

// Cities, transit systems, feed URLs and time zones are in
// lib/traincore/providers/ (see docs/ADDING_A_CITY.md). API logins and keys
// are entered on the setup page.

// Where railroad timetables are published (index.json + <key>.ttd), refreshed
// weekly by .github/workflows/timetables.yml, and how often to check.
#ifndef TIMETABLE_URL
#define TIMETABLE_URL "https://github.com/laird/traintracker/releases/download/timetables/"
#endif
// A timetable is used until it ends; this many days before, the new one is fetched.
#ifndef TIMETABLE_RENEW_DAYS
#define TIMETABLE_RENEW_DAYS 3
#endif

// How often to refresh live data, and how long it stays trustworthy.
#ifndef FETCH_INTERVAL_S
#define FETCH_INTERVAL_S 30
#endif
#ifndef LIVE_MAX_AGE_S
#define LIVE_MAX_AGE_S 300
#endif

// Setup Wi-Fi network: "<prefix>-XXX" (XXX from the chip's MAC). Keep the
// prefix at 2 characters so the join QR code stays version 2 (25x25), the
// largest modules the round screen can show. Its password is random per boot
// and only shown in the QR code (and as text on the bigger screens).
#ifndef SETUP_AP_PREFIX
#define SETUP_AP_PREFIX "TT"
#endif

// Name on the home network (zeroconf/mDNS): "traintracker-XXX" (XXX as in the
// setup Wi-Fi name), so http://traintracker-xxx.local/ opens the settings page
// and several trackers in one home don't clash.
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

// Firmware updates. Each release publishes manifest.json (version, and per
// board the image's URL, size and SHA-256); the tracker checks it daily and
// installs newer firmware at night (OTA_INSTALL_FROM..OTA_INSTALL_TO, local
// time), or right away from the setup page. See src/ota_device.cpp.
#ifndef FW_VERSION
#define FW_VERSION "dev"  // CI sets the release tag, e.g. -D FW_VERSION=\"v1.3.0\"
#endif
#ifndef OTA_MANIFEST_URL
#define OTA_MANIFEST_URL "https://github.com/laird/traintracker/releases/latest/download/manifest.json"
#endif
#ifndef OTA_INSTALL_FROM
#define OTA_INSTALL_FROM 2
#endif
#ifndef OTA_INSTALL_TO
#define OTA_INSTALL_TO 4
#endif
// New firmware must reach the internet within this long of its first boot,
// or the tracker goes back to the previous firmware.
#ifndef OTA_PROVE_WITHIN_S
#define OTA_PROVE_WITHIN_S 900
#endif

// Which release image this build is (the manifest's "boards" key).
#if defined(BOARD_C3_ROUND)
#define FW_BOARD "c3round"
#elif defined(BOARD_CYD)
#define FW_BOARD "cyd"
#elif defined(BOARD_TDISPLAY)
#define FW_BOARD "tdisplay"
#else
#define FW_BOARD "unknown"
#endif
