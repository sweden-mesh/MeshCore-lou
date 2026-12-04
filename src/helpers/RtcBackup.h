#pragma once
#include <stdint.h>
#include <string.h>

// Whether the clock an ESP32 kept in RTC memory across a reset may be used (lou-22). Pure;
// pinned by test/test_rtc_backup.
//
// The backup is a few words of RTC memory that a reset does not clear: the time, and a magic
// word that says the time was written. Found on a Heltec V4 on 2026-12-04: after a new image was
// flashed the magic word was still there and the time word was not the time (the new image keeps
// its words elsewhere), and the radio started in the year 2072. A clock ahead of the real time
// cannot be set back by an app, and an advert sent with it makes every radio that hears it
// ignore the sender's later, rightly timed adverts.
//
// So the time is believed only when it can be a time:
//   - never outside RTC_BACKUP_TIME_MIN .. RTC_BACKUP_TIME_MAX;
//   - with its check word (written with it from lou-22): as it is;
//   - without one (the image before this one wrote none): only within a year or so of this
//     image's own build day, which is where a running radio's clock is when it is updated. A
//     stray word lands there once in about 130.
// Anything else starts the clock as never set, which the firmware and the apps know how to mend.

#define RTC_BACKUP_TIME_MIN   1772323200UL   // 1 Mar 2026, the firmware's own seed
#define RTC_BACKUP_TIME_MAX   2524608000UL   // 1 Jan 2050
#define RTC_BACKUP_BEFORE_BUILD_SECS   (30UL * 86400UL)     // a build clock that ran a little ahead
#define RTC_BACKUP_AFTER_BUILD_SECS    (400UL * 86400UL)    // an image in use for a year

static inline uint32_t rtcBackupCheckOf(uint32_t time) { return ~time ^ 0x3C5A96E1UL; }

// [magic_ok]: the magic word is there. [build]: this image's build day in epoch seconds, 0 when
// it is not known (then a time without a check word is not believed).
static inline bool rtcBackupUsable(bool magic_ok, uint32_t time, uint32_t check, uint32_t build) {
  if (!magic_ok) return false;
  if (time <= RTC_BACKUP_TIME_MIN || time >= RTC_BACKUP_TIME_MAX) return false;
  if (check == rtcBackupCheckOf(time)) return true;
  // An unknown build day (0) puts every usable time far outside the window: not believed.
  return time + RTC_BACKUP_BEFORE_BUILD_SECS >= build && time <= build + RTC_BACKUP_AFTER_BUILD_SECS;
}

// Whether a time can be the present for this image: not after 2050, and not more than ten years
// after the image was built. For a clock, and for a time a file says something was changed at.
// Found the same day on the same radio: its clock had been decades ahead since two days, every
// contact it saved was stamped with that time, and MeshCore sets the clock from the newest
// contact stamp at every start, so the wrong time came back however the clock was mended.
#define RTC_PLAUSIBLE_AFTER_BUILD_SECS   (3653UL * 86400UL)

static inline bool rtcTimePlausible(uint32_t time, uint32_t build) {
  if (time >= RTC_BACKUP_TIME_MAX) return false;
  return build == 0 || time <= build + RTC_PLAUSIBLE_AFTER_BUILD_SECS;
}

// A stored change stamp as it may be kept: itself when it can be a time, else the earliest time
// the firmware knows (never 0, which MeshCore's contact listing takes for "leave out").
static inline uint32_t rtcStampOrEarliest(uint32_t stamp, uint32_t build) {
  return rtcTimePlausible(stamp, build) ? stamp : RTC_BACKUP_TIME_MIN;
}

// Whether a stored stamp says anything about the present: a plausible time later than the
// firmware's own earliest. The earliest itself is what a mended stamp is set to, and what an
// unset clock counts up from: neither is a time anybody observed.
static inline bool rtcStampTellsTheTime(uint32_t stamp, uint32_t build) {
  return stamp > RTC_BACKUP_TIME_MIN && rtcTimePlausible(stamp, build);
}

// The compiler's __DATE__ ("Dec  4 2026") as epoch seconds at that day's midnight UTC, 0 when it
// cannot be read.
static inline uint32_t rtcBuildDayEpoch(const char* date) {
  static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
  if (date == NULL || strlen(date) < 11) return 0;
  int month = -1;
  for (int m = 0; m < 12; m++) if (memcmp(date, &months[m * 3], 3) == 0) month = m;
  if (month < 0) return 0;
  int day = (date[4] == ' ' ? 0 : date[4] - '0') * 10 + (date[5] - '0');
  int year = (date[7] - '0') * 1000 + (date[8] - '0') * 100 + (date[9] - '0') * 10 + (date[10] - '0');
  if (day < 1 || day > 31 || year < 2024 || year > 2099) return 0;
  // days from 1970-01-01, the civil calendar
  int y = year - (month < 2 ? 1 : 0);
  int era = y / 400, yoe = y - era * 400;
  int mp = (month + 10) % 12;
  int doy = (153 * mp + 2) / 5 + day - 1;
  int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  long days = (long)era * 146097 + doe - 719468;
  return (uint32_t)(days * 86400L);
}
