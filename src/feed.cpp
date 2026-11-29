#include "feed.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <string.h>
#include <sys/time.h>

#include "config.h"
#include "gtfs_rt.h"
#include "mbta_v3.h"
#include "njt.h"

// Mozilla's root CAs in ESP-IDF bundle format (certs/x509_crt_bundle.bin,
// made by tools/gen_ca_bundle.py, embedded via board_build.embed_files).
extern const uint8_t kCaBundle[] asm("_binary_certs_x509_crt_bundle_bin_start");

namespace {
bool timeValid() { return time(nullptr) > 1700000000; }

enum class Source { None, MtaGtfsRt, MbtaV3, NjtGtfsRt };

char gNjtUser[48] = "", gNjtPassword[64] = "";
char gNjtToken[160] = "";
uint32_t gNjtLoginMs = 0;
bool gNjtLoggedInOnce = false;

Source sourceFor(const NetData& net, const char** url) {
  if (!strcmp(net.key, "mnr")) {
    *url = MNR_FEED_URL;
    return Source::MtaGtfsRt;
  }
  if (!strcmp(net.key, "lirr")) {
    *url = LIRR_FEED_URL;
    return Source::MtaGtfsRt;
  }
  if (!strcmp(net.key, "mbta")) return Source::MbtaV3;
  if (!strcmp(net.key, "njt") && gNjtUser[0] && gNjtPassword[0]) {
    *url = NJT_HOST NJT_TRIPS_PATH;
    return Source::NjtGtfsRt;
  }
  return Source::None;
}

// Buffered byte reader over the HTTP stream with an inactivity timeout.
class StreamSource : public ByteSource {
 public:
  StreamSource(WiFiClient& s, uint32_t timeoutMs) : s_(s), timeoutMs_(timeoutMs) {}
  int read() override {
    if (pos_ < len_) return buf_[pos_++];
    uint32_t start = millis();
    while (!s_.available()) {
      if (!s_.connected() || millis() - start > timeoutMs_) return -1;
      delay(2);
    }
    int got = s_.read(buf_, sizeof buf_);
    if (got <= 0) return -1;
    len_ = got;
    pos_ = 1;
    return buf_[0];
  }

 private:
  WiFiClient& s_;
  uint32_t timeoutMs_;
  uint8_t buf_[512];
  int len_ = 0, pos_ = 0;
};

// NJ Transit: exchange the user's login for a token. NJ Transit limits how
// often tokens may be requested, so this runs at most every 10 minutes and the
// token is reused until a request with it fails.
bool njtLogin(char* error, size_t errCap) {
  if (gNjtLoggedInOnce && millis() - gNjtLoginMs < 10 * 60 * 1000UL) {
    snprintf(error, errCap, "NJT login wait");
    return false;
  }
  gNjtLoginMs = millis();
  gNjtLoggedInOnce = true;

  static char body[400];
  const char* names[] = {"username", "password"};
  const char* values[] = {gNjtUser, gNjtPassword};
  size_t len = njtMultipart(body, sizeof body, names, values, 2);
  if (!len) {
    snprintf(error, errCap, "NJT login too long");
    return false;
  }
  WiFiClientSecure client;
  client.setCACertBundle(kCaBundle);
  HTTPClient http;
  http.setTimeout(15000);
  if (!http.begin(client, NJT_HOST NJT_TOKEN_PATH)) {
    snprintf(error, errCap, "bad URL");
    return false;
  }
  http.addHeader("Content-Type", "multipart/form-data; boundary=" NJT_BOUNDARY);
  int code = http.POST((uint8_t*)body, len);
  String reply = code == HTTP_CODE_OK ? http.getString() : String();
  http.end();
  if (code != HTTP_CODE_OK) {
    snprintf(error, errCap, code < 0 ? "NJT net %d" : "NJT login HTTP %d", code);
    return false;
  }
  const char* why = nullptr;
  if (!parseNjtToken(reply.c_str(), gNjtToken, sizeof gNjtToken, &why)) {
    snprintf(error, errCap, "NJT %s", why);
    Serial.printf("live: NJ Transit login failed (%s): %.80s\n", why, reply.c_str());
    return false;
  }
  Serial.println("live: NJ Transit login OK");
  return true;
}
}  // namespace

void setNjtLogin(const char* user, const char* password) {
  strncpy(gNjtUser, user, sizeof gNjtUser - 1);
  strncpy(gNjtPassword, password, sizeof gNjtPassword - 1);
  gNjtToken[0] = 0;
}

bool hasLiveData(const NetData& net) {
  const char* url = nullptr;
  return sourceFor(net, &url) != Source::None;
}

bool fetchLive(const Resolved& q, LiveData& live) {
  if (!q.ok()) {
    snprintf(live.error, sizeof live.error, "bad station");
    return false;
  }
  const char* url = nullptr;
  Source source = sourceFor(*q.net, &url);
  if (source == Source::None) {
    snprintf(live.error, sizeof live.error, "no live data");
    return false;
  }
  static char mbtaUrl[512];
  if (source == Source::MbtaV3) {
    if (!mbtaPredictionsUrl(q, mbtaUrl, sizeof mbtaUrl)) {
      snprintf(live.error, sizeof live.error, "bad URL");
      return false;
    }
    url = mbtaUrl;
  }
  if (source == Source::NjtGtfsRt && !gNjtToken[0] && !njtLogin(live.error, sizeof live.error)) return false;

  WiFiClientSecure client;
  client.setCACertBundle(kCaBundle);
  HTTPClient http;
  http.useHTTP10(true);  // no chunked encoding: read the body as-is
  http.setTimeout(15000);
  http.setUserAgent("traintracker-esp32/3.0");
  if (!http.begin(client, url)) {
    snprintf(live.error, sizeof live.error, "bad URL");
    return false;
  }
  uint32_t t0 = millis();
  int code;
  if (source == Source::NjtGtfsRt) {
    static char body[300];
    const char* names[] = {"token"};
    const char* values[] = {gNjtToken};
    size_t len = njtMultipart(body, sizeof body, names, values, 1);
    http.addHeader("Content-Type", "multipart/form-data; boundary=" NJT_BOUNDARY);
    code = http.POST((uint8_t*)body, len);
  } else {
    if (source == Source::MbtaV3) {
      http.addHeader("Accept", "application/vnd.api+json");
#ifdef MBTA_API_KEY
      http.addHeader("x-api-key", MBTA_API_KEY);
#endif
    }
    code = http.GET();
  }
  if (code != HTTP_CODE_OK) {
    snprintf(live.error, sizeof live.error, code < 0 ? "net %d" : "HTTP %d", code);
    Serial.printf("live: %s (%s)\n", live.error, http.errorToString(code).c_str());
    http.end();
    if (source == Source::NjtGtfsRt && (code == 401 || code == 403)) gNjtToken[0] = 0;  // log in again next time
    return false;
  }

  int len = http.getSize();
  StreamSource src(*http.getStreamPtr(), 10000);
  Departure fresh[LiveData::kCap];
  int n = 0;
  int64_t notBefore = timeValid() ? (int64_t)time(nullptr) - 60 : 0;
  bool ok;
  const char* err = nullptr;
  uint64_t feedTime = 0;
  if (source == Source::MbtaV3) {
    MbtaResult r = parseMbtaPredictions(src, q, notBefore, fresh, &n, LiveData::kCap);
    ok = r.ok;
    err = r.error;
    Serial.printf("live: mbta %d bytes in %lu ms, %d predictions, %d upcoming\n", len,
                  (unsigned long)(millis() - t0), r.predictions, n);
  } else {
    GtfsRtResult r = parseGtfsRt(src, len > 0 ? (uint32_t)len : 0, q, notBefore, fresh, &n, LiveData::kCap);
    ok = r.ok;
    err = r.error;
    feedTime = r.feedTimestamp;
    Serial.printf("live: %s %d bytes in %lu ms, %d trips, %d match, %d upcoming\n", q.net->key, len,
                  (unsigned long)(millis() - t0), r.tripsSeen, r.matched, n);
  }
  http.end();
  if (!ok) {
    snprintf(live.error, sizeof live.error, "feed %s", err ? err : "?");
    Serial.printf("live: %s\n", live.error);
    // NJ Transit answers an expired token with an error text, not protobuf.
    if (source == Source::NjtGtfsRt) gNjtToken[0] = 0;
    return false;
  }

  // No NTP yet? The feed's own timestamp is good to a few seconds.
  if (!timeValid() && feedTime) {
    struct timeval tv = {(time_t)feedTime, 0};
    settimeofday(&tv, nullptr);
    return false;
  }

  memcpy(live.trains, fresh, sizeof fresh);
  live.count = n;
  live.fetchedAt = time(nullptr);
  live.error[0] = 0;
  return true;
}
