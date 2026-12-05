#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "CompanionPower.h"

// What a lou companion tells an app about itself (lou-22): one line, the answer to the console
// command `lou`, which an app sends over the companion protocol's console frame
// (CMD_RUN_CLI_COMMAND, protocol 14 and later). A radio that answers "Unknown command" is not a
// lou companion. Pure; pinned by test/test_lou_companion. For app writers: docs/companion-lou.md.
//
//   lou=1 chip=esp32 has=power,lowbatt,region,usb power=recommended pm=1 held=- region=learning lowbatt=3300
//
// The firmware's version is not in it: the console's `ver` has it, and the line must fit the
// companion's reply with room for more `has` words.
//
// lou      the version of this line's format; an app that knows 1 reads a higher one by ignoring
//          the keys and the `has` words it does not know
// has      what this image has, comma-separated: an app shows a control only for a word it finds
// power    off | recommended | extreme | custom (the switches: the `power` command)
// pm       ESP32 only: 1 when the chip's power management is in the build, 0 when the cpu and
//          light switches can change nothing
// held     why power saving is not all in force right now: wifi, usb, gps, repeat, joined by "+",
//          or "-"
// region   learning | pinned | off (the region itself: the protocol's default-scope frame)
// lowbatt  the power-off threshold in mV, 0 when off

#define LOU_LINE_FORMAT 1

// Called before the radio powers itself off, from whichever code does it (the low-battery rule,
// the console, the screen's menu): the companion saves its waiting messages there. Null until set.
extern void (*lou_before_power_off)();
// Set by a lou companion: true while its own buzzer and vibration are to stay silent for a
// message (helpers/QuietNotify.h). NULL anywhere else, and nothing is silenced.
extern bool (*lou_notify_silenced)();

struct LouStatus {
  PowerFamily family;
  uint16_t power_stored;      // the stored power word
  bool pm_supported;          // ESP32: the core has power management
  bool wifi_active;
  bool usb_host;
  bool gps_fixing;
  bool repeating;
  uint8_t region_state;       // AUTOSCOPE_DEFS_*: 0 pinned, 1 learning, 2 off
  bool region_named;          // a default region name is set
  uint16_t lowbatt_mv;
  const char* has;            // the image's feature words, e.g. "power,lowbatt,region,usb"
};

static inline const char* louChipName(PowerFamily family) {
  return family == POWER_FAMILY_ESP32 ? "esp32" : family == POWER_FAMILY_NRF52 ? "nrf52" : "other";
}

// The region state as an app shows it. Pinned with no name is a radio that learns (the state an
// untouched companion starts in), as in AutoScope::learningActive.
static inline const char* louRegionWord(uint8_t state, bool named) {
  if (state == 2) return "off";
  if (state == 1) return named ? "learned" : "learning";   // learned: it holds a region it heard (backlog L22-X31)
  return named ? "pinned" : "learning";
}

// Why not every switch is in force: only reasons that hold something back that is switched on.
static inline void louHeldWords(const LouStatus& s, char* out, size_t max_len) {
  uint16_t on = powerSwitches(s.power_stored, s.family);
  out[0] = 0;
  auto add = [&](const char* word) {
    size_t used = strlen(out);
    if (used + strlen(word) + 2 > max_len) return;
    if (used) strcat(out, "+");
    strcat(out, word);
  };
  if (on != 0 && s.wifi_active) add("wifi");
  if ((on & (POWER_SW_LIGHT | POWER_SW_IDLE)) && s.usb_host) add("usb");
  if ((on & (POWER_SW_LIGHT | POWER_SW_IDLE)) && s.gps_fixing) add("gps");
  if (powerRxLevel(on) != POWER_RX_OFF && s.repeating) add("repeat");
  if (!out[0] && max_len >= 2) strcpy(out, "-");
}

// Returns the length written (always NUL-terminated, cut when [max_len] is too small).
static inline int louStatusLine(const LouStatus& s, char* out, size_t max_len) {
  if (max_len == 0) return 0;
  char held[24];
  louHeldWords(s, held, sizeof(held));
  int n = snprintf(out, max_len, "lou=%d chip=%s has=%s power=%s", LOU_LINE_FORMAT, louChipName(s.family),
                   s.has, powerProfileName(powerProfileOf(s.power_stored, s.family)));
  if (n > 0 && (size_t)n < max_len && s.family == POWER_FAMILY_ESP32) {
    n += snprintf(out + n, max_len - n, " pm=%d", s.pm_supported ? 1 : 0);
  }
  if (n > 0 && (size_t)n < max_len) {
    n += snprintf(out + n, max_len - n, " held=%s region=%s lowbatt=%u", held,
                  louRegionWord(s.region_state, s.region_named), (unsigned)s.lowbatt_mv);
  }
  if (n < 0) { out[0] = 0; return 0; }
  return (size_t)n < max_len ? n : (int)max_len - 1;
}
