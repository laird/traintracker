// Firmware updates: an image is committed (made bootable) only when it is
// complete and its SHA-256 matches; anything else leaves the old firmware.
#include "../helpers/helpers.h"
#include "ota.h"
#include "sha256.h"

static std::string hex(const uint8_t d[32]) {
  char s[65];
  for (int i = 0; i < 32; i++) snprintf(s + 2 * i, 3, "%02x", d[i]);
  return s;
}
static std::string sha(const std::vector<uint8_t>& v) {
  Sha256 h;
  h.update(v.data(), v.size());
  uint8_t d[32];
  h.finish(d);
  return hex(d);
}

void test_sha256_vectors() {  // FIPS 180-2 examples
  TEST_ASSERT_EQUAL_STRING("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", sha({}).c_str());
  TEST_ASSERT_EQUAL_STRING("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", sha(text("abc")).c_str());
  TEST_ASSERT_EQUAL_STRING("248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1",
                           sha(text("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")).c_str());
  Sha256 h;  // a million 'a's, fed in uneven pieces
  std::vector<uint8_t> chunk(997, 'a');
  size_t left = 1000000;
  while (left) {
    size_t n = left < chunk.size() ? left : chunk.size();
    h.update(chunk.data(), n);
    left -= n;
  }
  uint8_t d[32];
  h.finish(d);
  TEST_ASSERT_EQUAL_STRING("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0", hex(d).c_str());
  uint8_t out[32];
  TEST_ASSERT_TRUE(parseHex32("BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD", out));
  TEST_ASSERT_EQUAL_HEX8(0xba, out[0]);
  TEST_ASSERT_FALSE(parseHex32("abc", out));
  TEST_ASSERT_FALSE(parseHex32("zz7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", out));
}

void test_versions() {
  TEST_ASSERT_TRUE(compareVersions("v1.2.0", "v1.10.0") < 0);
  TEST_ASSERT_TRUE(compareVersions("v2.0.0", "v1.99.99") > 0);
  TEST_ASSERT_EQUAL(0, compareVersions("v1.2", "1.2.0"));
  TEST_ASSERT_TRUE(compareVersions("dev", "v0.0.1") < 0);   // dev builds: any release is newer
  TEST_ASSERT_TRUE(compareVersions("v1.0.0", "garbage") > 0);  // never "update" to a non-release
  TEST_ASSERT_TRUE(compareVersions("v1.0.1-rc1", "v1.0.0") > 0);
}

static const char* kManifest = R"({"version":"v1.3.0","boards":{
  "c3round":{"url":"https://example.test/v1.3.0/traintracker-c3round-app.bin","size":5000,
             "sha256":"%s"},
  "cyd":{"url":"http://insecure.test/x.bin","size":10,"sha256":"%s"}}})";

static std::string manifest(const std::string& hash) {
  char buf[600];
  snprintf(buf, sizeof buf, kManifest, hash.c_str(), hash.c_str());
  return buf;
}

void test_manifest() {
  std::vector<uint8_t> image(5000, 0x5a);
  std::string m = manifest(sha(image));
  OtaManifest o;
  const char* err = nullptr;
  TEST_ASSERT_TRUE(parseOtaManifest(m.c_str(), "c3round", &o, &err));
  TEST_ASSERT_EQUAL_STRING("v1.3.0", o.version);
  TEST_ASSERT_EQUAL(5000, o.size);
  TEST_ASSERT_FALSE(parseOtaManifest(m.c_str(), "tdisplay", &o, &err));  // no image for this board
  TEST_ASSERT_FALSE(parseOtaManifest(m.c_str(), "cyd", &o, &err));       // not https
  TEST_ASSERT_FALSE(parseOtaManifest(manifest("nothex").c_str(), "c3round", &o, &err));
  TEST_ASSERT_FALSE(parseOtaManifest("<html>", "c3round", &o, &err));
}

// The inactive app slot, in RAM.
struct RamSink : OtaSink {
  std::vector<uint8_t> slot;
  size_t capacity;
  bool begun = false, committed = false, aborted = false;
  explicit RamSink(size_t cap) : capacity(cap) {}
  bool begin(uint32_t size) override {
    if (size > capacity) return false;
    begun = true;
    slot.clear();
    return true;
  }
  bool write(const uint8_t* d, size_t n) override {
    slot.insert(slot.end(), d, d + n);
    return slot.size() <= capacity;
  }
  bool commit() override { return committed = true; }
  void abort() override { aborted = true; }
};

void test_install_only_verified_images() {
  std::vector<uint8_t> image(5000);
  for (size_t i = 0; i < image.size(); i++) image[i] = (uint8_t)(i * 7);
  OtaManifest m;
  const char* err = nullptr;
  TEST_ASSERT_TRUE(parseOtaManifest(manifest(sha(image)).c_str(), "c3round", &m, &err));

  {  // Good image: committed, byte for byte.
    MockFetcher f;
    f.on("traintracker-c3round-app.bin", image);
    RamSink s(1 << 20);
    OtaResult r = downloadAndInstall(m, f, s);
    TEST_ASSERT_TRUE_MESSAGE(r.installed, r.error ? r.error : "");
    TEST_ASSERT_TRUE(s.committed);
    TEST_ASSERT_FALSE(s.aborted);
    TEST_ASSERT_TRUE(s.slot == image);
  }
  struct Case {
    const char* name;
    std::vector<uint8_t> body;
    int status;
    const char* error;
  } cases[] = {
      {"corrupted", image, 200, "checksum mismatch"},
      {"truncated", std::vector<uint8_t>(image.begin(), image.begin() + 4000), 200, "wrong size"},
      {"too long", image, 200, "wrong size"},
      {"offline", {}, -1, "offline"},
      {"server error", {}, 500, "download failed"},
  };
  cases[0].body[1234] ^= 1;
  cases[2].body.push_back(0);
  for (auto& c : cases) {
    MockFetcher f;
    f.on("traintracker-c3round-app.bin", c.body, c.status);
    RamSink s(1 << 20);
    OtaResult r = downloadAndInstall(m, f, s);
    TEST_ASSERT_FALSE_MESSAGE(r.installed, c.name);
    TEST_ASSERT_FALSE_MESSAGE(s.committed, c.name);  // never made bootable
    TEST_ASSERT_TRUE_MESSAGE(s.aborted, c.name);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(c.error, r.error, c.name);
  }
  {  // Bigger than the slot: refused before downloading.
    MockFetcher f;
    RamSink s(100);
    OtaResult r = downloadAndInstall(m, f, s);
    TEST_ASSERT_FALSE(r.installed);
    TEST_ASSERT_EQUAL(0, (int)f.urls.size());
  }
}

void setUp() {}
void tearDown() {}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_sha256_vectors);
  RUN_TEST(test_versions);
  RUN_TEST(test_manifest);
  RUN_TEST(test_install_only_verified_images);
  return UNITY_END();
}
