#pragma once
#include <stdint.h>

// A lou companion powers itself off before its battery is drained flat (lou-22; the owner's ruling
// of 2026-12-04: on by default, with guards). Pure; pinned by test/test_low_battery.
//
// Off happens after LOWBATT_READINGS readings in a row under the threshold, one a minute, and
// never before the radio has been up for LOWBATT_GRACE_MS: a threshold set too high by mistake
// (or a board that reads its battery wrong) leaves five minutes after every start to correct it.
// A reading of zero is no reading. A radio on external power is not switched off, and a reading
// taken then does not count. The threshold is a setting; 0 switches the whole thing off.

#define LOWBATT_DEFAULT_MV    3300
#define LOWBATT_MIN_MV        2800     // under this a lithium cell is already harmed: no use as a threshold
#define LOWBATT_MAX_MV        3700     // over this a healthy cell would switch off: refused as a threshold
#define LOWBATT_READINGS      3
#define LOWBATT_PERIOD_MS     60000UL
#define LOWBATT_GRACE_MS      300000UL
#define LOWBATT_WARN_ABOVE_MV 200      // an app warns from this much over the threshold (3.50 V by default)

// 0, or a value a threshold may have.
static inline bool lowBatteryThresholdOk(uint32_t mv) {
  return mv == 0 || (mv >= LOWBATT_MIN_MV && mv <= LOWBATT_MAX_MV);
}

class LowBattery {
  bool _started = false;
  uint32_t _start = 0;
  uint32_t _last_reading = 0;
  uint8_t _low = 0;
public:
  uint8_t lowReadings() const { return _low; }

  // True when it is time to take a reading (the caller then calls reading()).
  bool due(uint32_t now_ms) {
    if (!_started) {
      _started = true;
      _start = now_ms;
      _last_reading = now_ms;
      return false;
    }
    return (uint32_t)(now_ms - _last_reading) >= LOWBATT_PERIOD_MS;
  }

  // One reading. Returns true when the radio is to power off now.
  bool reading(uint32_t now_ms, uint16_t battery_mv, uint16_t threshold_mv, bool external_power) {
    _last_reading = now_ms;
    if (threshold_mv == 0 || battery_mv == 0 || external_power || battery_mv >= threshold_mv) {
      _low = 0;
      return false;
    }
    if (_low < LOWBATT_READINGS) _low++;
    return _low >= LOWBATT_READINGS && (uint32_t)(now_ms - _start) >= LOWBATT_GRACE_MS;
  }
};
