#include "njt.h"

#include <ArduinoJson.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

size_t njtMultipart(char* out, size_t cap, const char* const* names, const char* const* values, int n) {
  size_t len = 0;
  for (int i = 0; i <= n; i++) {
    int w = i < n ? snprintf(out + len, cap - len,
                             "--" NJT_BOUNDARY "\r\nContent-Disposition: form-data; name=\"%s\"\r\n\r\n%s\r\n",
                             names[i], values[i])
                  : snprintf(out + len, cap - len, "--" NJT_BOUNDARY "--\r\n");
    if (w < 0 || (size_t)w >= cap - len) return 0;
    len += (size_t)w;
  }
  return len;
}

bool parseNjtToken(const char* json, char* token, size_t cap, const char** error) {
  JsonDocument doc;
  if (deserializeJson(doc, json)) {
    *error = "bad reply";
    return false;
  }
  if (doc.isNull()) {  // "Null": user name or password missing
    *error = "login missing";
    return false;
  }
  const char* msg = doc["errorMessage"] | "";
  if (strstr(msg, "usage limit")) {
    *error = "daily limit";
    return false;
  }
  if (strstr(msg, "Missing user")) {
    *error = "unknown user ID";
    return false;
  }
  const char* auth = doc["Authenticated"] | "";
  const char* tok = doc["UserToken"] | "";
  if (strcasecmp(auth, "true") != 0 || !*tok) {
    *error = "login refused";
    return false;
  }
  if (strlen(tok) >= cap) {
    *error = "token too long";
    return false;
  }
  strcpy(token, tok);
  return true;
}
