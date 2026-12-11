#pragma once

// Quick start-up (lou-22 companion, L22-X33, operator 2026-12-11): one switch that gathers what
// makes a companion answer its app sooner after a start. `set boot.quick on|off`, `get boot.quick`;
// on by default; saved; it takes effect at the next start.
//
// What it does today:
//   - the GPS is looked for in the loop, not in setup (helpers/GpsLateDetect.h): a board with no
//     GPS answers at once instead of after stock's 5 s wait.
// Off, the companion starts as stock 1.19 does.
//
// Pure; pinned by test/test_lou_companion.

#define BOOT_QUICK_DEFAULT  1

// "on" or "off" as the setting's value: 1 or 0, and -1 for anything else.
static inline int bootQuickParse(const char* value) {
  if (value == 0) return -1;
  if (value[0] == 'o' && value[1] == 'n' && value[2] == 0) return 1;
  if (value[0] == 'o' && value[1] == 'f' && value[2] == 'f' && value[3] == 0) return 0;
  return -1;
}

// A saved value as the switch: anything but 0 is on, so a file from before the setting (where the
// field keeps its default) starts quick.
static inline bool bootQuickOn(unsigned char saved) { return saved != 0; }
