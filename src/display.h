#pragma once
#include <time.h>

#include "departure.h"
#include "fontpack.h"
#include "service_notes.h"
#include "netdata.h"
#include "settings.h"
#include "urgency.h"

struct BoardView {
  const Departure* trains = nullptr;  // sorted, first = the one to catch
  int count = 0;
  bool live = false;     // first train comes from the live feed
  bool pastEnd = false;  // timetable is out of date
  bool wifiOk = false;
  time_t now = 0;
  const Settings* settings = nullptr;
  const char* stationName = "";  // for the big screens' header
  const char* hubName = "";      // "NYC", "Boston" ("" for search providers)
  const char* trackWord = "Trk";  // "Trk 4", "Plat 6"
  const char* emptyDetail = "None in the timetable";  // shown when there's no train
  const NetData* net = nullptr;  // railroads: for full destination names
  bool alert = false;  // show the delay alert instead of the board (see boardHasAlert)
  // A cancelled train you might have taken (it's no longer in `trains`), and why.
  const Departure* cancelled = nullptr;
  const char* cancelReason = "";
  // The most important news about the line (delays, suspension, buses ...), or null.
  const ServiceNote* note = nullptr;
};

void displayBegin();
// The city's fonts (fontpack.h), or nullptr for the built-in ones. Round screen only.
void displaySetFonts(const FontPack* pack);
// 24-hour clock (London) instead of 12-hour (New York, Boston).
void displaySetClock24(bool on);
// Call often (every loop): scrolls names too long for their line.
void displayTick();
// The round Train Tracker logo (power-on); caption shown under it on big screens.
void displayLogo(const char* caption);
// Two lines of text on black, centered.
void displayMessage(const char* title, const char* detail);
// Up to 5 short lines of information (station, IP address, ...).
void displayInfo(const char* const* lines, int n);
// Is the first train late enough (or replaced by a bus) to show the alert?
bool boardHasAlert(const BoardView& v);
// How long each screen shows while they alternate.
const uint32_t kBoardShowMs = 4000, kAlertShowMs = 2500;
// The main screen: countdown in the urgency color, or (v.alert) the delay alert.
void displayBoard(const BoardView& v);
// A QR code with a caption. On wide screens `lines` are shown beside it.
void displayQr(const char* qrText, const char* caption, const char* const* lines, int n);
// Something the person must fix, with the code that leads there ("Wi-Fi
// lost", "Login failed"): alternates with the board. Yellow-framed.
void displayQrAlert(const char* qrText, const char* title, const char* const* lines, int n);
// How long each screen shows while the board alternates with a QR alert.
const uint32_t kQrShowMs = 5000;
