#pragma once
// Downloaded timetables (".ttd", written by tools/gen_schedule.py): the same
// tables as data/<key>.h in one binary the device keeps in flash. The loader
// builds a NetData whose big arrays point straight into the blob (memory-mapped
// flash on the device), so only the small station/line lists use RAM (~5 KB).
#include <stddef.h>
#include <stdint.h>

#include "netdata.h"

struct LoadedNet {
  NetData data = {};
  NetLine* lines = nullptr;
  NetStation* stations = nullptr;
  NetAlias* aliases = nullptr;
  char key[8] = "", name[32] = "", region[8] = "", hub[16] = "";
};

// Check and load a blob (which must stay in place, 4-byte aligned). On failure
// returns false and sets *error.
bool loadNetBlob(const uint8_t* blob, size_t size, LoadedNet* out, const char** error);
void freeLoadedNet(LoadedNet* n);

// Header fields without loading: key and version (0 if not a timetable blob).
uint32_t netBlobVersion(const uint8_t* blob, size_t size, char* key, size_t keyCap);
