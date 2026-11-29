#include "timetables.h"

#include <Arduino.h>
#include <esp_partition.h>
#include <esp_spi_flash.h>
#include <string.h>

#include "config.h"
#include "timetable_sync.h"

namespace {
// The "ttdata" partition (partitions.csv), memory-mapped for reading in place.
class EspFlashArea : public FlashArea {
 public:
  bool begin() {
    part_ = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x40, "ttdata");
    return part_ != nullptr;
  }
  size_t size() const override { return part_ ? part_->size : 0; }
  bool erase(size_t off, size_t len) override { return part_ && esp_partition_erase_range(part_, off, len) == ESP_OK; }
  bool write(size_t off, const uint8_t* d, size_t len) override {
    return part_ && esp_partition_write(part_, off, d, len) == ESP_OK;
  }
  bool read(size_t off, uint8_t* d, size_t len) override {
    return part_ && esp_partition_read(part_, off, d, len) == ESP_OK;
  }
  const uint8_t* map(size_t len) override {
    unmap();
    const void* p = nullptr;
    if (!part_ || !len || esp_partition_mmap(part_, 0, len, SPI_FLASH_MMAP_DATA, &p, &handle_) != ESP_OK) return nullptr;
    mapped_ = true;
    return (const uint8_t*)p;
  }
  void unmap() override {
    if (mapped_) spi_flash_munmap(handle_);
    mapped_ = false;
  }

 private:
  const esp_partition_t* part_ = nullptr;
  spi_flash_mmap_handle_t handle_ = 0;
  bool mapped_ = false;
};

EspFlashArea gArea;
TimetableSync* gSync = nullptr;
}  // namespace

int timetablesBegin() {
  if (!gArea.begin()) {
    Serial.println("timetables: no ttdata partition");
    return 0;
  }
  static TimetableSync sync(gArea, TIMETABLE_URL);
  gSync = &sync;
  int n = gSync->load();
  Serial.printf("timetables: %d downloaded timetable(s) loaded\n", n);
  return n;
}

bool cityHasTimetables(const char* cityKey) {
  const City* c = cityByKey(cityKey);
  if (c && c->fontKey) return true;  // its font pack is downloaded the same way
  for (int i = 0; i < numProviders(); i++)
    if (!strcmp(providerAt(i).cityKey(), cityKey) && providerAt(i).needsTimetable()) return true;
  return false;
}

bool timetablesRenewalDue(const char* cityKey, uint32_t today) {
  return TimetableSync::renewalDue(cityKey, today, TIMETABLE_RENEW_DAYS);
}

bool timetablesUpdate(const char* cityKey, Fetcher& f, char* status, size_t cap) {
  if (!gSync) {
    snprintf(status, cap, "no storage");
    return false;
  }
  uint32_t t0 = millis();
  SyncResult r = gSync->sync(cityKey, f);
  snprintf(status, cap, "%s%s%d new", r.ok ? "" : r.error, r.ok ? "" : ", ", r.downloaded);
  Serial.printf("timetables: %s in %lu ms (%s)\n", r.ok ? "up to date" : "update failed",
                (unsigned long)(millis() - t0), status);
  return r.ok;
}
