#include "settings.h"

#include <stdlib.h>
#include <string.h>

#include "network.h"

namespace {
void copyStr(char* dst, size_t cap, const char* src) {
  strncpy(dst, src, cap - 1);
  dst[cap - 1] = 0;
}

}  // namespace

void applyFormField(Settings& s, const char* key, const char* value) {
  if (!strcmp(key, "ssid")) {
    if (strcmp(s.ssid, value) != 0) s.password[0] = 0;  // new network: don't reuse the old password
    copyStr(s.ssid, sizeof s.ssid, value);
  } else if (!strcmp(key, "password")) {
    if (*value) copyStr(s.password, sizeof s.password, value);  // blank = keep the saved one
  }
  else if (!strcmp(key, "agency")) copyStr(s.query.agency, sizeof s.query.agency, value);
  else if (!strcmp(key, "stop")) copyStr(s.query.stop, sizeof s.query.stop, value);
  else if (!strcmp(key, "route")) copyStr(s.query.route, sizeof s.query.route, value);
  else if (!strcmp(key, "dir")) s.query.inbound = strcmp(value, "out") != 0;
  else if (!strcmp(key, "red")) s.bands.red = (uint8_t)atoi(value);
  else if (!strcmp(key, "green")) s.bands.green = (uint8_t)atoi(value);
  else if (!strcmp(key, "min")) s.minMinutes = (uint8_t)atoi(value);
}

const char* validateSettings(Settings& s) {
  if (s.bands.red > 60) s.bands.red = 60;
  if (s.bands.green <= s.bands.red) s.bands.green = s.bands.red + 1;
  if (s.bands.green > 90) s.bands.green = 90;
  if (s.minMinutes > 30) s.minMinutes = 30;
  if (!agencyByKey(s.query.agency)) return "Please pick a railroad.";
  if (resolve(s.query).station < 0) return "Please pick a station.";
  if (!queryValid(s.query)) s.query.route[0] = 0;  // line doesn't stop there: watch every line
  if (!s.hasWifi()) return "Please pick a Wi-Fi network.";
  return nullptr;
}

bool wifiQrText(const char* ssid, const char* password, char* out, size_t cap) {
  size_t n = 0;
  auto put = [&](char c) {
    if (n + 1 < cap) out[n] = c;
    n++;
  };
  auto puts_ = [&](const char* s) { while (*s) put(*s++); };
  auto escaped = [&](const char* s) {
    for (; *s; s++) {
      if (strchr("\\;,:\"", *s)) put('\\');
      put(*s);
    }
  };
  puts_("WIFI:T:");
  puts_(password && *password ? "WPA" : "nopass");
  puts_(";S:");
  escaped(ssid);
  if (password && *password) {
    puts_(";P:");
    escaped(password);
  }
  puts_(";;");
  if (cap) out[n < cap ? n : cap - 1] = 0;
  return n < cap;
}
