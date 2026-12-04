#pragma once
#include <stdint.h>

// The pace of a companion's Bluetooth link (lou-22, the `ble.tune` power switch): slow while
// nothing is said, fast while the app syncs. Pure, so the host suite pins it
// (test/test_ble_link_pace); helpers/esp32/SerialBLEInterface asks the phone for what this decides.
//
// From IoTThinks' PowerSaving 18 (SerialBLEInterface.cpp, the BLE power tuning by jhuebert,
// IoTThinks/MeshCore pull request 30; MIT), with its numbers:
//   fast  15 ms between link events, none skipped: an app sync is quick;
//   idle  60 ms, one event may be skipped: the radio's Bluetooth sleeps most of the time.
// The link starts fast when it is secured. It goes idle after 2 s without a frame from the app,
// and fast again when the app sends 3 frames with less than 2 s between them: an app that polls
// once in a while stays idle, a sync does not. Only frames from the app count; what the radio
// pushes to the app is driven by the mesh and would keep a busy link fast for ever.

#define BLE_PACE_FAST_MS        15
#define BLE_PACE_IDLE_MS        60
#define BLE_PACE_IDLE_LATENCY   1
#define BLE_PACE_QUIET_MS       2000   // without a frame from the app: go idle
#define BLE_PACE_BURST_GAP_MS   2000   // frames further apart than this are no burst
#define BLE_PACE_BURST_FRAMES   3
#define BLE_PACE_ADV_MS         200    // advertising while no phone is connected (stock: 20 to 40 ms)
#define BLE_PACE_ADV_IDLE_MS    1000   // ... and while nobody has been connected for a while (the idle switch)

// What the phone is asked for. Intervals in units of 1.25 ms, the timeout in units of 10 ms.
struct BleConnAsk {
  uint16_t min_interval;
  uint16_t max_interval;
  uint8_t latency;
  uint16_t timeout;
};

static inline uint16_t blePaceUnits(uint16_t ms, uint16_t unit_us) {
  uint32_t units = ((uint32_t)ms * 1000 + unit_us / 2) / unit_us;
  return (uint16_t)(units < 6 ? 6 : units);   // Bluetooth's minimum is 7.5 ms
}

// A window, not one value: Apple's accessory rules want max >= min + 15 ms, and a request that
// breaks them is dropped, which leaves the phone's own timing. The supervision timeout is more
// than twice the longest silence the request allows, plus a quarter, kept between 4 and 6 s
// (Apple's ceiling).
static inline uint16_t blePaceTimeout(uint16_t max_interval, uint8_t latency) {
  uint32_t period_ms = (uint32_t)max_interval * 5 / 4;
  uint32_t timeout = period_ms * 2 * (1 + latency) / 10;
  timeout += timeout / 4;
  if (timeout < 400) timeout = 400;
  if (timeout > 600) timeout = 600;
  return (uint16_t)timeout;
}
static inline BleConnAsk blePaceAsk(bool fast) {
  BleConnAsk ask;
  ask.min_interval = blePaceUnits(fast ? BLE_PACE_FAST_MS : BLE_PACE_IDLE_MS, 1250);
  ask.max_interval = (uint16_t)(ask.min_interval + 12);   // 12 units = 15 ms
  ask.latency = fast ? 0 : BLE_PACE_IDLE_LATENCY;
  ask.timeout = blePaceTimeout(ask.max_interval, ask.latency);
  return ask;
}

class BleLinkPace {
  bool _linked = false;
  bool _fast = false;
  uint8_t _burst = 0;
  uint32_t _last_frame = 0;
public:
  bool linked() const { return _linked; }
  bool fast() const { return _fast; }

  // Each returns true when the pace changed and the phone has to be asked again.

  // The link is secured (paired and encrypted): start fast, for the app's first sync.
  bool onSecured(uint32_t now_ms) {
    _linked = true;
    _fast = true;
    _burst = 0;
    _last_frame = now_ms;
    return true;
  }

  void onDisconnected() {
    _linked = false;
    _fast = false;
    _burst = 0;
  }

  // The app sent a frame.
  bool onFrameFromApp(uint32_t now_ms) {
    if (!_linked) return false;
    bool in_burst = (uint32_t)(now_ms - _last_frame) <= BLE_PACE_BURST_GAP_MS;
    _last_frame = now_ms;
    if (_fast) return false;
    _burst = in_burst ? (uint8_t)(_burst + 1) : 1;
    if (_burst < BLE_PACE_BURST_FRAMES) return false;
    _fast = true;
    _burst = 0;
    return true;
  }

  // Called often.
  bool poll(uint32_t now_ms) {
    if (!_linked || !_fast) return false;
    if ((uint32_t)(now_ms - _last_frame) <= BLE_PACE_QUIET_MS) return false;
    _fast = false;
    _burst = 0;
    return true;
  }
};
