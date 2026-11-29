#pragma once
#include <time.h>

#include "departure.h"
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
};

void displayBegin();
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
// The main screen: countdown in the urgency color.
void displayBoard(const BoardView& v);
// A QR code with a caption. On wide screens `lines` are shown beside it.
void displayQr(const char* qrText, const char* caption, const char* const* lines, int n);
