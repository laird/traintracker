#pragma once
// User settings and the pure (host-testable) helpers around them: parsing the
// setup form and building the Wi-Fi QR code text.
#include <stddef.h>
#include <stdint.h>

#include "departure.h"
#include "urgency.h"

struct Settings {
  char ssid[33] = "";
  char password[65] = "";
  Query query;               // railroad, station, line, direction (default: Metro-North, Irvington, Hudson, toward NYC)
  Timing timing;             // when to leave, when it's too late, ... (all minutes)
  char njtUser[48] = "";     // NJ Transit RailData API login (optional: live NJ Transit data)
  char njtPassword[64] = "";

  bool hasWifi() const { return ssid[0] != 0; }
};

// Apply one form field (URL-decoded, as WebServer::arg() returns it). Unknown keys are ignored.
// Field names: ssid, password, agency, stop, route ("" = any), dir ("in"/"out"),
// too_late, leave_from, leave_to, get_ready, late_ring (minutes), njt_user,
// njt_password (blank keeps the saved one unless the user name changed).
// Send ssid before password: a blank password keeps the saved one only if
// the network name is unchanged.
void applyFormField(Settings& s, const char* key, const char* value);

// After all fields: clamp numbers, fix an invalid station/line combination.
// Returns nullptr if OK, else a message for the user.
const char* validateSettings(Settings& s);

// "WIFI:T:WPA;S:<ssid>;P:<password>;;" (or T:nopass), escaping \ ; , : "
// Returns false if it does not fit in cap.
bool wifiQrText(const char* ssid, const char* password, char* out, size_t cap);
