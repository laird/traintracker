#include "feed.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <string.h>
#include <sys/time.h>

// Mozilla's root CAs in ESP-IDF bundle format (certs/x509_crt_bundle.bin,
// made by tools/gen_ca_bundle.py, embedded via board_build.embed_files).
extern const uint8_t kCaBundle[] asm("_binary_certs_x509_crt_bundle_bin_start");

namespace {
bool timeValid() { return time(nullptr) > 1700000000; }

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
}  // namespace

int DeviceFetcher::fetch(const HttpRequest& req, const Body& onBody) {
  WiFiClientSecure client;
  client.setCACertBundle(kCaBundle);
  HTTPClient http;
  http.useHTTP10(true);  // no chunked encoding: read the body as-is
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);  // GitHub release downloads redirect
  http.setTimeout(15000);
  http.setUserAgent("traintracker-esp32/4.0");
  if (!http.begin(client, req.url)) return -1;
  if (req.headerName) http.addHeader(req.headerName, req.headerValue);
  int code;
  if (!strcmp(req.method, "POST")) {
    if (req.contentType) http.addHeader("Content-Type", req.contentType);
    code = http.POST((uint8_t*)req.body, req.bodyLen);
  } else {
    code = http.GET();
  }
  if (req.status) *req.status = code;
  if (code == HTTP_CODE_OK || (req.errorBody && code > 0)) {
    StreamSource src(*http.getStreamPtr(), 10000);
    onBody(src, http.getSize());
    if (code != HTTP_CODE_OK) Serial.printf("http: %d for %.80s\n", code, req.url);
  } else {
    Serial.printf("http: %d for %.80s\n", code, req.url);
  }
  http.end();
  return code;
}

DeviceFetcher& deviceFetcher() {
  static DeviceFetcher f;
  return f;
}

namespace {
LiveHealth gHealth;
void failed(const char* error) {
  if (!gHealth.failingSince) gHealth.failingSince = time(nullptr);
  snprintf(gHealth.error, sizeof gHealth.error, "%s", error ? error : "failed");
}
}  // namespace

const LiveHealth& liveHealth() { return gHealth; }

const char* liveErrorWords(const char* e) {
  if (!e || !*e) return "";
  if (!strcmp(e, "network error") || !strcmp(e, "offline")) return "no connection";
  if (!strcmp(e, "login refused") || !strcmp(e, "unknown user ID") || !strcmp(e, "login missing"))
    return "login refused";
  if (!strcmp(e, "login wait") || !strcmp(e, "login limit") || !strcmp(e, "daily limit") ||
      !strcmp(e, "token expired"))
    return "waiting to log in";
  if (!strcmp(e, "no login")) return "no login entered";
  if (!strcmp(e, "bad station") || !strcmp(e, "no stop")) return "stop not found";
  return "server trouble";
}

bool fetchLive(const Settings& s, LiveData& live) {
  Provider* p = providerByKey(s.query.agency);
  if (!p) {
    snprintf(live.error, sizeof live.error, "no provider");
    failed("no stop");
    return false;
  }
  Departure fresh[LiveData::kCap];
  int n = 0;
  int64_t notBefore = timeValid() ? (int64_t)time(nullptr) - 60 : 0;
  uint32_t t0 = millis();
  LiveResult r = p->live(s.query, credsFor(s, *p), deviceFetcher(), notBefore, fresh, &n, LiveData::kCap);
  Serial.printf("live: %s %s in %lu ms, %d items, %d upcoming%s%s\n", p->key(), r.ok ? "ok" : "failed",
                (unsigned long)(millis() - t0), r.seen, n, r.error ? ": " : "", r.error ? r.error : "");
  if (!r.ok) {
    snprintf(live.error, sizeof live.error, "%s", r.error ? r.error : "failed");
    failed(r.error);
    return false;
  }
  // No NTP yet? A feed's own timestamp is good to a few seconds.
  if (!timeValid() && r.feedTime) {
    struct timeval tv = {(time_t)r.feedTime, 0};
    settimeofday(&tv, nullptr);
    return false;
  }
  memcpy(live.trains, fresh, sizeof fresh);
  live.count = n;
  live.fetchedAt = time(nullptr);
  live.error[0] = 0;
  gHealth.updated = live.fetchedAt;
  gHealth.failingSince = 0;
  gHealth.error[0] = 0;
  return true;
}
