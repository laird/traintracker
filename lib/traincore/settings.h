#pragma once
// User settings and the pure (host-testable) helpers around them: parsing the
// setup form and building the Wi-Fi QR code text.
#include <stddef.h>
#include <stdint.h>

#include "departure.h"
#include "provider.h"
#include "urgency.h"

// Every login/key field any provider declares, each once (by key).
const int kMaxCredFields = 8;
int numCredFields();
const CredField& credFieldAt(int i);
int credFieldIndex(const char* key);  // -1 if unknown

struct Settings {
  char ssid[33] = "";
  char password[65] = "";
  Query query;               // provider, stop, line, direction (default: Metro-North, Irvington, Hudson, toward NYC)
  Timing timing;             // when to leave, when it's too late, ... (all minutes)
  char creds[kMaxCredFields][64] = {};  // by credFieldAt() index: API logins and keys

  bool hasWifi() const { return ssid[0] != 0; }
};

// Apply one form field (URL-decoded, as WebServer::arg() returns it). Unknown keys are ignored.
// Field names: ssid, password, agency (provider key), stop, stop_name,
// route ("" = any), dir ("in"/"out", timetable providers), dirf (direction
// filter, search providers), too_late, leave_from, leave_to, get_ready,
// late_ring (minutes), and each credential field's key (a blank secret keeps
// the saved one).
// Send ssid before password: a blank password keeps the saved one only if
// the network name is unchanged.
void applyFormField(Settings& s, const char* key, const char* value);

// After all fields: clamp numbers, fix an invalid station/line combination.
// Returns nullptr if OK, else a message for the user.
const char* validateSettings(Settings& s);

// The selected (or any) provider's credential values, in its field order.
CredValues credsFor(const Settings& s, const Provider& p);

// "WIFI:T:WPA;S:<ssid>;P:<password>;;" (or T:nopass), escaping \ ; , : "
// Returns false if it does not fit in cap.
bool wifiQrText(const char* ssid, const char* password, char* out, size_t cap);
