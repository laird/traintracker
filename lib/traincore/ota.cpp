#include "ota.h"

#include <ArduinoJson.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sha256.h"

bool parseOtaManifest(const char* json, const char* board, OtaManifest* out, const char** error) {
  JsonDocument doc;
  if (deserializeJson(doc, json) || !doc.is<JsonObject>()) {
    *error = "bad manifest";
    return false;
  }
  const char* version = doc["version"] | "";
  JsonObjectConst b = doc["boards"][board];
  const char* url = b["url"] | "";
  uint32_t size = b["size"] | 0u;
  if (!*version || b.isNull()) {
    *error = "no image for this board";
    return false;
  }
  if (strncmp(url, "https://", 8) || size == 0 || strlen(url) >= sizeof out->url ||
      strlen(version) >= sizeof out->version || !parseHex32(b["sha256"] | "", out->sha256)) {
    *error = "bad manifest entry";
    return false;
  }
  snprintf(out->version, sizeof out->version, "%s", version);
  snprintf(out->url, sizeof out->url, "%s", url);
  out->size = size;
  return true;
}

namespace {
// "v1.2.3" -> {1,2,3}; false if not a release version.
bool parseVersion(const char* s, long parts[3]) {
  if (*s == 'v' || *s == 'V') s++;
  for (int i = 0; i < 3; i++) parts[i] = 0;
  for (int i = 0; i < 3; i++) {
    if (*s < '0' || *s > '9') return i > 0 && !*s;
    char* end;
    parts[i] = strtol(s, &end, 10);
    s = end;
    if (*s == '.') s++;
    else if (*s && *s != '-' && *s != '+') return false;
    else break;
  }
  return true;
}
}  // namespace

int compareVersions(const char* a, const char* b) {
  long pa[3], pb[3];
  bool va = parseVersion(a, pa), vb = parseVersion(b, pb);
  if (!va || !vb) return (int)va - (int)vb;  // non-releases ("dev") are oldest
  for (int i = 0; i < 3; i++)
    if (pa[i] != pb[i]) return pa[i] < pb[i] ? -1 : 1;
  return 0;
}

OtaResult downloadAndInstall(const OtaManifest& m, Fetcher& f, OtaSink& sink) {
  OtaResult res;
  if (!sink.begin(m.size)) {
    res.error = "no room for update";
    return res;
  }
  Sha256 sha;
  uint32_t got = 0;
  bool ok = true;
  HttpRequest req;
  snprintf(req.url, sizeof req.url, "%s", m.url);
  int status = f.fetch(req, [&](ByteSource& body, int) {
    static uint8_t buf[1024];
    size_t n = 0;
    int c;
    while (ok && (c = body.read()) >= 0) {
      buf[n++] = (uint8_t)c;
      if (n == sizeof buf) {
        ok = got + n <= m.size && sink.write(buf, n);
        sha.update(buf, n);
        got += n;
        n = 0;
      }
    }
    if (ok && n) {
      ok = got + n <= m.size && sink.write(buf, n);
      sha.update(buf, n);
      got += n;
    }
    return ok;
  });
  uint8_t digest[32];
  sha.finish(digest);
  if (status != 200) res.error = status < 0 ? "offline" : "download failed";
  else if (!ok || got != m.size) res.error = "wrong size";
  else if (memcmp(digest, m.sha256, 32)) res.error = "checksum mismatch";
  if (res.error) {
    sink.abort();  // the running firmware stays the one that boots
    return res;
  }
  if (!sink.commit()) {
    res.error = "image rejected";
    return res;
  }
  res.installed = true;
  return res;
}
