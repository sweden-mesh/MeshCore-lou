#pragma once
#include <Arduino.h>
#include <helpers/CompanionPower.h>

// Drives the ESP32's power management from the companion's power switches (lou-22): what to ask
// for is decided in helpers/CompanionPower.h (pure, host-tested); this file only asks.
// From IoTThinks' PowerSaving 18 (src/helpers/PowerSaving.{h,cpp}, by Kevin Le, MIT).
//
// The chip's power management must be compiled into the Arduino core (CONFIG_PM_ENABLE). The
// stock core has it off: `supported()` is then false and the processor and sleep are left alone.
class CompanionPowerEsp32 {
  bool _started = false;
  bool _supported = true;
  uint16_t _base_mhz = 0;
  PowerEsp32Plan _applied;
  unsigned long _usb_seen = 0;
  bool _usb_ever = false;
  bool _usb_lock_held = false;
  void* _usb_lock = nullptr;

  void apply(const PowerEsp32Plan& plan);
  void holdLightSleepOff(bool hold);
public:
  // A PC is on the chip's own USB port, or was within the last five seconds.
  bool usbHost();
  // Call from loop(). [gps_fixing]: the GPS is powered and being read. [nobody]: no app has been
  // connected for a while (IdleSleep). [nothing_waiting]: the mesh and the app link have nothing
  // to do this turn.
  void loop(uint16_t stored, bool wifi_active, bool repeating, bool gps_fixing, bool nobody, bool nothing_waiting);
  // The chip may be in light sleep between loop turns: the caller then looks at the radio's IRQ
  // line by level every turn (RadioLibWrapper::noteIrqLine), because a sleeping chip does not see
  // its edge.
  bool lightSleeping() const { return _supported && _started && _applied.light_sleep; }
  // Nobody is connected and the idle switch is in force.
  bool idleNow() const { return _idle_now; }
  // False once the core refused: this build cannot scale the processor or sleep.
  bool supported() const { return _supported; }
  // The switches in force after the last loop().
  uint16_t inForce() const { return _in_force; }
private:
  uint16_t _in_force = 0;
  bool _idle_now = false;
};
