#pragma once
// Layout of the generated per-railroad tables in data/<agency>.h
// (tools/gen_schedule.py writes them; keep the two in sync).
#include <stdint.h>

struct NetLine {
  const char* id;    // GTFS route_id
  const char* name;  // "Hudson", "Babylon", ...
  uint32_t color;    // route_color, 0xRRGGBB
};

struct NetStation {
  const char* id;         // GTFS stop_id (parent station where the railroad has platforms)
  const char* name;       // "Irvington"
  const char* shortName;  // for small screens: "GCT"
  uint16_t distHm;        // straight-line distance from the city hub, 100 m units
  uint32_t lines;         // bit i set if line i stops here
};

struct NetAlias {
  const char* stopId;  // platform-level stop_id ("NEC-2287-13")
  uint8_t station;     // its station
};

struct NetDate {
  uint32_t date;  // YYYYMMDD
  uint16_t dayType;
};

struct NetData {
  const char* key;      // "mnr", "lirr", "njt", "mbta"
  const char* name;     // "Metro-North"
  const char* region;   // "NYC", "BOS"
  const char* hubName;  // "NYC", "Boston"
  uint8_t inboundDirectionId;  // GTFS direction_id meaning "toward the city"

  const NetLine* lines;
  uint8_t numLines;

  const NetStation* stations;    // ordered by distance from the hub
  const uint8_t* stationsById;   // station indices sorted by id
  uint8_t numStations;
  // Per station, two bitsets of (numStations+7)/8 bytes: the stations that
  // follow it on inbound trips, then on outbound trips.
  const uint8_t* follows;

  const NetAlias* aliases;  // sorted by stopId
  uint16_t numAliases;

  // Timetable. kStationDay[station * numDayTypes + dayType] = list index;
  // list i is events[listOffsets[i] .. listOffsets[i+1]), each departure:
  //   [delta minutes since previous dep (255 = escape: 2 bytes absolute, LE)]
  //   [ride minutes to the last stop] [last stop index] [line | inbound << 7]
  const uint8_t* events;
  const uint32_t* listOffsets;
  const uint16_t* stationDay;
  uint16_t numDayTypes;

  const NetDate* dates;  // sorted
  uint16_t numDates;
  uint16_t weekdayDefault[7];  // day type per weekday (0 = Sunday) past the last date
  uint32_t version;            // when the table was generated (YYYYMMDD): newer downloads replace it
};
