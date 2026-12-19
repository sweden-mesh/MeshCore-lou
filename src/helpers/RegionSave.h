#pragma once
#include <stdint.h>
#include <string.h>

// Where the companion keeps a region it learned (lou-23 companion, L23-6, operator 2026-12-19).
// `set region.save on|off`, `get region.save`; off by default; saved.
//
// Off, a learned region lives in RAM only: the settings file is written with the name and key left
// out, and after a start the radio learns again, within about a minute where repeaters answer its
// request (sent 30 s after the start), else at the next beacon (5 to 10 minutes). On, the learned
// region is written too, at most once every 10 minutes (AUTOSCOPE_SAVE_MILLIS). A region the owner
// pinned is always written; the switch is about learned ones only.
//
// A file written before the switch existed may hold a learned region: it is read once, as before,
// and the next write leaves it out.
//
// Pure; pinned by test/test_lou_companion.

#define REGION_SAVE_DEFAULT  0
#define REGION_SAVE_LEARNED  1   // AUTOSCOPE_DEFS_LEARNED, NodePrefs::default_scope_auto

// "on" or "off" as the setting's value: 1 or 0, and -1 for anything else.
static inline int regionSaveParse(const char* value) {
  if (value == 0) return -1;
  if (strcmp(value, "on") == 0) return 1;
  if (strcmp(value, "off") == 0) return 0;
  return -1;
}

// Does the settings file get the region name and key? Always, but for a learned one with the switch off.
static inline bool regionSaveKeepsName(uint8_t setting, uint8_t defs_auto) {
  return setting != 0 || defs_auto != REGION_SAVE_LEARNED;
}

// A region learned or dropped: is a (lazy) write due? Only when the file is to hold it.
static inline bool regionSaveDueOnChange(uint8_t setting) { return setting != 0; }

// Just after the settings were read: is a write due? When the file held a learned region it is no
// longer to hold, so that it is read this once and not at every start.
static inline bool regionSaveDueAtStart(uint8_t setting, uint8_t defs_auto, bool named) {
  return named && !regionSaveKeepsName(setting, defs_auto);
}

// Writes the settings with [write] (returns its result), leaving a learned region out of the file
// when [setting] says so; the region in RAM is the same afterwards.
template <class Prefs, class Write>
static inline bool regionSaveWrite(Prefs& prefs, uint8_t setting, Write write) {
  if (regionSaveKeepsName(setting, prefs.default_scope_auto) || prefs.default_scope_name[0] == 0) return write();
  char name[sizeof(prefs.default_scope_name)];
  uint8_t key[sizeof(prefs.default_scope_key)];
  memcpy(name, prefs.default_scope_name, sizeof(name));
  memcpy(key, prefs.default_scope_key, sizeof(key));
  memset(prefs.default_scope_name, 0, sizeof(name));
  memset(prefs.default_scope_key, 0, sizeof(key));
  bool ok = write();
  memcpy(prefs.default_scope_name, name, sizeof(name));
  memcpy(prefs.default_scope_key, key, sizeof(key));
  return ok;
}
