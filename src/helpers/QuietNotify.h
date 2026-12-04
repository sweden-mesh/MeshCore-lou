#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// When a companion's own buzzer and vibration stay silent for a message (lou-22; after
// MeshCore-Solo). Pure; pinned by test/test_quiet_notify.
//
//   quiet.app     silent while an app is connected: the phone already makes the sound
//   quiet.hours   silent between two times of the local day, e.g. 22:00-07:00
//
// Both are off until the owner switches them on. Neither touches the stock mute (the triple
// click): a muted buzzer is silent whatever these say. Only the sound is held back; the message
// is kept and shown as always.

#define QUIET_NO_TIME        0xFFFF       // quiet.hours off
#define QUIET_CLOCK_SET_MIN  1704067200UL // 2024-01-01: an earlier clock was never set

struct QuietSettings {
  bool while_app;            // quiet.app
  uint16_t from_min;         // minutes after local midnight, QUIET_NO_TIME when off
  uint16_t to_min;
};

static inline bool quietHoursOn(const QuietSettings& s) {
  return s.from_min < 1440 && s.to_min < 1440 && s.from_min != s.to_min;
}

// Minutes after local midnight from the radio's clock (UTC seconds) and the owner's time zone in
// hours. -1 when the clock was never set: quiet hours on a clock that says 1970 would silence the
// wrong half of the day.
static inline int quietLocalMinute(uint32_t utc_seconds, float tz_offset_hours) {
  if (utc_seconds < QUIET_CLOCK_SET_MIN) return -1;
  int64_t local = (int64_t)utc_seconds + (int64_t)(tz_offset_hours * 3600.0f);
  return (int)((local % 86400 + 86400) % 86400) / 60;
}

// [from, to): 22:00-07:00 runs across midnight.
static inline bool quietHoursNow(const QuietSettings& s, int local_minute) {
  if (!quietHoursOn(s) || local_minute < 0) return false;
  if (s.from_min < s.to_min) return local_minute >= s.from_min && local_minute < s.to_min;
  return local_minute >= s.from_min || local_minute < s.to_min;
}

static inline bool notifySilenced(const QuietSettings& s, bool app_connected, int local_minute) {
  return (s.while_app && app_connected) || quietHoursNow(s, local_minute);
}

// "22:00-07:00" to the two times. False for anything else, and for two equal times.
static inline bool quietParseHours(const char* text, uint16_t* from_min, uint16_t* to_min) {
  if (strlen(text) != 11 || text[2] != ':' || text[5] != '-' || text[8] != ':') return false;
  int v[4];
  for (int i = 0; i < 4; i++) {
    const char* d = &text[i * 3];
    if (d[0] < '0' || d[0] > '9' || d[1] < '0' || d[1] > '9') return false;
    v[i] = (d[0] - '0') * 10 + (d[1] - '0');
  }
  if (v[0] > 23 || v[1] > 59 || v[2] > 23 || v[3] > 59) return false;
  int from = v[0] * 60 + v[1], to = v[2] * 60 + v[3];
  if (from == to) return false;
  *from_min = (uint16_t)from;
  *to_min = (uint16_t)to;
  return true;
}

// "app=on hours=22:00-07:00" / "app=off hours=off"
static inline int quietFormat(const QuietSettings& s, char* out, size_t max_len) {
  if (!quietHoursOn(s)) return snprintf(out, max_len, "app=%s hours=off", s.while_app ? "on" : "off");
  return snprintf(out, max_len, "app=%s hours=%02u:%02u-%02u:%02u", s.while_app ? "on" : "off",
                  (unsigned)(s.from_min / 60), (unsigned)(s.from_min % 60), (unsigned)(s.to_min / 60), (unsigned)(s.to_min % 60));
}
