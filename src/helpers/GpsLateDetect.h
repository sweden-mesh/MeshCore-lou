#pragma once

// The GPS looked for after setup instead of during it (lou-22 companion, L22-X33).
//
// Stock 1.19's `LocationProvider::autoDetect` waits up to 5 s for NMEA sentences inside
// setup, so a companion with no GPS fitted answers no app for that long at every start
// (measured on LouMob3: 5 of the 10.4 s from a reset to the first answer, L22-X21). Here the
// GPS is switched on in setup and the same 5 s of listening happens in the loop, so the app
// is answered at once and a GPS that is there is found as soon as it speaks.
//
// What setup used to settle before the companion applied its saved settings is now settled
// later, so a "gps" setting that arrives while the look is still on (the saved one, from
// `applyGpsPrefs`, a few milliseconds after setup) is remembered and applied when the GPS is
// heard; with no GPS it is dropped, as stock drops it for a board it found none on.
//
// Pure, host-tested in test_lou_companion.

#include <stdint.h>

#define GPS_LATE_DETECT_MS  5000UL   // stock's detect(5000)

enum GpsLateStep : uint8_t { GPS_LATE_WAITING, GPS_LATE_FOUND, GPS_LATE_ABSENT };

struct GpsLateDetect {
  bool pending = false;
  uint32_t started_ms = 0;
  int8_t wanted = -1;          // a "gps" setting asked for while pending: -1 none, 0 off, 1 on
};

static inline void gpsLateStart(GpsLateDetect* d, uint32_t now_ms) {
  d->pending = true;
  d->started_ms = now_ms;
  d->wanted = -1;
}

// One look from the loop: `heard` is whether the GPS's serial has bytes waiting. Ends the look
// on the first byte, or after GPS_LATE_DETECT_MS without one (a difference, so a millis() wrap
// does not matter). A look already over answers ABSENT and changes nothing.
static inline GpsLateStep gpsLateStep(GpsLateDetect* d, uint32_t now_ms, bool heard) {
  if (!d->pending) return GPS_LATE_ABSENT;
  if (heard) {
    d->pending = false;
    return GPS_LATE_FOUND;
  }
  if (now_ms - d->started_ms >= GPS_LATE_DETECT_MS) {
    d->pending = false;
    return GPS_LATE_ABSENT;
  }
  return GPS_LATE_WAITING;
}

// A "gps" setting while the look is on: remembered, and true is returned so the caller
// reports it taken (the app is told OK, as it would be once the GPS is found).
static inline bool gpsLateWant(GpsLateDetect* d, bool on) {
  if (!d->pending) return false;
  d->wanted = on ? 1 : 0;
  return true;
}

// Whether the GPS stays on once the look has ended: as stock leaves it after detection
// (on only when found and the board keeps it on: PERSISTANT_GPS or keepEnabledAfterDetection),
// then the setting that arrived meanwhile, if any, as stock's applyGpsPrefs would have set it.
static inline bool gpsLateStaysOn(bool found, bool board_keeps_on, int8_t wanted) {
  if (!found) return false;
  if (wanted >= 0) return wanted == 1;
  return board_keeps_on;
}
