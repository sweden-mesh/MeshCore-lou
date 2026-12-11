#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// An alarm a companion sends on the hashtag channel #sos (lou-22). The text is FieldMesh's, so a
// FieldMesh radio that has the channel sounds its alarm on it, and a lou radio reads theirs:
//
//   !SOS 48.7758,9.1829 bat78%      with a position
//   !SOS no GPS bat78%              without one
//   !ALLCLEAR bat78%                lou's own: the alarm is over
//
// FieldMesh takes any text with "!SOS" in it for an alarm, so the all-clear must not contain it.
// The position in an alarm is the exact one, whatever the owner chose to round for adverts: an
// alarm is the one message where the true place is the point. A position that is not known is
// never guessed: a wrong place sends help the wrong way.
//
// Pure; pinned by test/test_sos_message.

#define SOS_CHANNEL_NAME      "#sos"
#define SOS_TEXT_MAX          48
#define SOS_MIN_GAP_MILLIS    60000UL    // between two alarms of one radio: an alarm is one message

// Battery as FieldMesh writes it: 0 to 100 between the board's empty and full voltages.
static inline int sosBatteryPercent(int millivolts, int empty_mv, int full_mv) {
  if (full_mv <= empty_mv) return 0;
  int pct = ((millivolts - empty_mv) * 100) / (full_mv - empty_mv);
  return pct < 0 ? 0 : pct > 100 ? 100 : pct;
}

static inline bool sosPositionOk(double lat, double lon) {
  if (!(lat >= -90.0 && lat <= 90.0 && lon >= -180.0 && lon <= 180.0)) return false;   // also refuses not-a-number
  return !(lat == 0.0 && lon == 0.0);   // 0, 0 is how MeshCore says "no position"
}

// The alarm's text. Returns its length.
static inline int sosText(bool has_position, double lat, double lon, int battery_pct, char* out, size_t max_len) {
  if (has_position && sosPositionOk(lat, lon)) {
    return snprintf(out, max_len, "!SOS %.4f,%.4f bat%d%%", lat, lon, battery_pct);
  }
  return snprintf(out, max_len, "!SOS no GPS bat%d%%", battery_pct);
}

static inline int sosAllClearText(int battery_pct, char* out, size_t max_len) {
  return snprintf(out, max_len, "!ALLCLEAR bat%d%%", battery_pct);
}

// A position an app hands over with the command: "57.1234,14.5678". False for anything else.
static inline bool sosParsePosition(const char* text, double* lat, double* lon) {
  const char* comma = strchr(text, ',');
  if (comma == NULL || comma == text || comma[1] == 0) return false;
  for (const char* c = text; *c; c++) {
    bool ok = (*c >= '0' && *c <= '9') || *c == '.' || *c == '-' || *c == ',';
    if (!ok || (*c == ',' && c != comma)) return false;
  }
  char first[20];
  size_t n = (size_t)(comma - text);
  if (n >= sizeof(first)) return false;
  memcpy(first, text, n);
  first[n] = 0;
  double a = atof(first), b = atof(comma + 1);
  if (!sosPositionOk(a, b)) return false;
  *lat = a;
  *lon = b;
  return true;
}

// One alarm is one message. A second within a minute is refused: a nervous thumb, an app that
// retries, a button that bounces. The all-clear has its own minute.
class SosLimiter {
  uint32_t _last = 0;
  bool _sent = false;
public:
  // Seconds still to wait, 0 when one may be sent now.
  uint32_t waitSeconds(uint32_t now) const {
    if (!_sent) return 0;
    uint32_t since = now - _last;   // right across the 49-day wrap of the millisecond clock
    return since >= SOS_MIN_GAP_MILLIS ? 0 : (SOS_MIN_GAP_MILLIS - since + 999) / 1000;
  }
  void sent(uint32_t now) { _last = now; _sent = true; }
};

// A second alarm when a fix arrives (lou-22, L22-C10c). An alarm sent without a position switches
// the radio's GPS on, when it has one, and sends once more, now with the position, if a fix comes
// within 10 minutes: FieldMesh's behaviour. At most one more transmission per alarm. An all-clear,
// or an alarm sent with a position, ends the wait; so do the 10 minutes. A GPS the alarm switched
// on goes off again when the wait ends.

#define SOS_FIX_WAIT_MILLIS  600000UL

enum SosFixStep { SOS_FIX_NOTHING = 0, SOS_FIX_SEND, SOS_FIX_GIVE_UP };

class SosFixWait {
  uint32_t _start = 0;
  bool _on = false, _gps_was_off = false;
public:
  void start(uint32_t now, bool gps_was_off) { _start = now; _on = true; _gps_was_off = gps_was_off; }
  void stop() { _on = false; }
  bool waiting() const { return _on; }
  bool gpsWasOff() const { return _gps_was_off; }
  // What to do now. Either answer but NOTHING ends the wait.
  SosFixStep check(uint32_t now, bool has_fix) {
    if (!_on) return SOS_FIX_NOTHING;
    if (now - _start >= SOS_FIX_WAIT_MILLIS) { _on = false; return SOS_FIX_GIVE_UP; }   // across the wrap too
    if (has_fix) { _on = false; return SOS_FIX_SEND; }
    return SOS_FIX_NOTHING;
  }
};

// An alarm heard (lou-22, L22-C10b). A radio with a buzzer, a vibration motor or a screen sounds
// an alarm from someone else at once, quiet hours or not, and keeps sounding it until a button is
// pressed: today only an app would notify, and a phone may be asleep or out of reach. Only on the
// channel #sos, read as FieldMesh reads it (any text with "!SOS" in it); "!SOS" in any other
// channel is someone talking. The all-clear heard on #sos ends it too.

#define SOS_HEARD_REPEAT_MILLIS  15000UL   // the alarm sounds again this often until pressed

static inline bool sosIsChannel(const char* channel_name) {
  const char* want = SOS_CHANNEL_NAME;
  for (; *want; want++, channel_name++) {
    char c = *channel_name;
    if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    if (c != *want) return false;
  }
  return *channel_name == 0;
}

static inline bool sosHeardAlarm(const char* channel_name, const char* text) {
  return sosIsChannel(channel_name) && strstr(text, "!SOS") != NULL;
}

static inline bool sosHeardAllClear(const char* channel_name, const char* text) {
  return sosIsChannel(channel_name) && strstr(text, "!SOS") == NULL && strstr(text, "!ALLCLEAR") != NULL;
}

// Sounding now, again every SOS_HEARD_REPEAT_MILLIS, until stopped.
class SosHeard {
  uint32_t _next = 0;
  bool _on = false;
public:
  void start(uint32_t now) { _on = true; _next = now; }
  void stop() { _on = false; }
  bool active() const { return _on; }
  // True when it should sound now; then not again for the repeat time.
  bool due(uint32_t now) {
    if (!_on || (int32_t)(now - _next) < 0) return false;   // right across the millis() wrap
    _next = now + SOS_HEARD_REPEAT_MILLIS;
    return true;
  }
};
