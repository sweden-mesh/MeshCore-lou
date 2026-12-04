#pragma once
#include <stdint.h>

// "Nobody is connected" for the companion's idle power switch (lou-22; the design is in the
// workspace, planning/firmware/companion-idle-sleep-design-20261204.md). Pure; pinned by
// test/test_idle_sleep.
//
// Idle begins when no app connection has been active for IDLE_AFTER_MS. It ends at once when one
// is active, and a byte on a serial port ends it for IDLE_SERIAL_HOLD_MS even when no frame
// follows: a PC app whose first bytes woke a sleeping chip must find it awake at its second try.

#define IDLE_AFTER_MS         60000UL
#define IDLE_SERIAL_HOLD_MS   60000UL

class IdleSleep {
  bool _started = false;
  uint32_t _quiet_since = 0;     // when nobody was connected any more
  bool _serial_seen = false;
  uint32_t _serial_at = 0;
public:
  // Call every loop turn. [connected]: an app connection is the active one. [serial_byte]: a byte
  // arrived on a serial port since the last call. Returns whether the radio is idle now.
  bool update(uint32_t now_ms, bool connected, bool serial_byte) {
    // While an app is connected the minute starts over every turn, so it is never idle.
    if (!_started || connected) {
      _started = true;
      _quiet_since = now_ms;
    }
    if (serial_byte) {
      _serial_seen = true;
      _serial_at = now_ms;
    }
    if (_serial_seen) {
      if ((uint32_t)(now_ms - _serial_at) < IDLE_SERIAL_HOLD_MS) return false;
      _serial_seen = false;   // the hold is over; forget it, so that the clock may wrap
    }
    return (uint32_t)(now_ms - _quiet_since) >= IDLE_AFTER_MS;
  }
};
