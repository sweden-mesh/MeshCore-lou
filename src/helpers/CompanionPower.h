#pragma once
#include <stdint.h>
#include <string.h>
#include <stdio.h>

// Power saving in a lou companion (lou-22): one switch per feature, three profiles that set
// them, and what is in force right now. Pure, so the host suite pins every rule
// (test/test_companion_power); the code that drives the hardware reads `powerInForce()`.
//
// The owner's rulings of 2026-12-04:
//   recommended  ESP32: processor scaling, Bluetooth modem sleep, Bluetooth link tuning,
//                automatic light sleep. nRF52: radio RX sleep at the level that hears every
//                sender (16-symbol preamble).
//   extreme      recommended, and radio RX sleep at the 32-symbol level on every board, sleep
//                while no phone is connected, the GPS duty cycle, the receive amplifier off.
//   A radio whose owner never chose starts in recommended where the chip family passed the
//   bench (POWER_BENCHED_*), and off everywhere else.
// Everything is stored as one word (prefs key `lou_pwr`); a set that matches no profile reads
// as custom.

enum PowerFamily : uint8_t { POWER_FAMILY_OTHER = 0, POWER_FAMILY_ESP32 = 1, POWER_FAMILY_NRF52 = 2 };
enum PowerProfile : uint8_t { POWER_OFF = 0, POWER_RECOMMENDED = 1, POWER_EXTREME = 2, POWER_CUSTOM = 3 };

// The switches, as bits of the stored word.
#define POWER_SW_CPU        0x0001   // ESP32: processor between 10 and 80 MHz
#define POWER_SW_BLE_SLEEP  0x0002   // ESP32: Bluetooth modem sleep
#define POWER_SW_BLE_TUNE   0x0004   // ESP32: slow link while idle, fast while the app syncs
#define POWER_SW_LIGHT      0x0008   // ESP32: automatic light sleep
#define POWER_SW_IDLE       0x0010   // sleep while no phone is connected
#define POWER_SW_GPS        0x0020   // GPS powered for a fix, then off
#define POWER_SW_LNA_OFF    0x0040   // external receive amplifier off
#define POWER_RX_MASK       0x0300   // radio RX sleep: 0 off, 1 the 16-symbol level, 2 the 32-symbol level
#define POWER_RX_SHIFT      8
#define POWER_RX_OFF        0
#define POWER_RX_CAUTIOUS   1
#define POWER_RX_DEEP       2
#define POWER_LNA_RESTORE   0x0400   // not a switch: lna.off found the amplifier on and owes it back
#define POWER_CHOSEN        0x8000   // the owner (or an app) set something: the starting state no longer applies
#define POWER_SWITCH_BITS   (POWER_SW_CPU | POWER_SW_BLE_SLEEP | POWER_SW_BLE_TUNE | POWER_SW_LIGHT | \
                             POWER_SW_IDLE | POWER_SW_GPS | POWER_SW_LNA_OFF)

// Families that passed the bench (L22-C6): none yet. A build turns them on with -D.
#ifndef POWER_BENCHED_ESP32
  #define POWER_BENCHED_ESP32 0
#endif
#ifndef POWER_BENCHED_NRF52
  #define POWER_BENCHED_NRF52 0
#endif

static inline uint8_t powerRxLevel(uint16_t word) { return (uint8_t)((word & POWER_RX_MASK) >> POWER_RX_SHIFT); }
static inline uint16_t powerWithRx(uint16_t word, uint8_t level) {
  return (uint16_t)((word & ~POWER_RX_MASK) | ((uint16_t)(level > POWER_RX_DEEP ? POWER_RX_DEEP : level) << POWER_RX_SHIFT));
}

// The switches a family has at all: an nRF52 has no ESP32 power management, and what a family
// lacks is never set and never makes a profile read as custom.
static inline uint16_t powerFamilyMask(PowerFamily family) {
  uint16_t common = POWER_SW_IDLE | POWER_SW_GPS | POWER_SW_LNA_OFF | POWER_RX_MASK;
  if (family == POWER_FAMILY_ESP32) return common | POWER_SW_CPU | POWER_SW_BLE_SLEEP | POWER_SW_BLE_TUNE | POWER_SW_LIGHT;
  return common;
}

// What a profile switches on for a family (without POWER_CHOSEN). POWER_CUSTOM has no set: 0.
static inline uint16_t powerProfileWord(PowerProfile profile, PowerFamily family) {
  uint16_t word = 0;
  if (profile == POWER_RECOMMENDED || profile == POWER_EXTREME) {
    if (family == POWER_FAMILY_ESP32) word |= POWER_SW_CPU | POWER_SW_BLE_SLEEP | POWER_SW_BLE_TUNE | POWER_SW_LIGHT;
    if (family == POWER_FAMILY_NRF52) word = powerWithRx(word, POWER_RX_CAUTIOUS);
  }
  if (profile == POWER_EXTREME) {
    word |= POWER_SW_IDLE | POWER_SW_GPS | POWER_SW_LNA_OFF;
    word = powerWithRx(word, POWER_RX_DEEP);
  }
  return (uint16_t)(word & powerFamilyMask(family));
}

// The profile a radio starts in while its owner has chosen nothing.
static inline PowerProfile powerStartingProfile(PowerFamily family) {
  if (family == POWER_FAMILY_ESP32 && POWER_BENCHED_ESP32) return POWER_RECOMMENDED;
  if (family == POWER_FAMILY_NRF52 && POWER_BENCHED_NRF52) return POWER_RECOMMENDED;
  return POWER_OFF;
}

// The switches that count: the stored ones once the owner chose, else the starting profile's.
static inline uint16_t powerSwitches(uint16_t stored, PowerFamily family) {
  if (stored & POWER_CHOSEN) return (uint16_t)(stored & powerFamilyMask(family));
  return powerProfileWord(powerStartingProfile(family), family);
}

// Which profile the switches are, or custom.
static inline PowerProfile powerProfileOf(uint16_t stored, PowerFamily family) {
  uint16_t now = powerSwitches(stored, family);
  if (now == powerProfileWord(POWER_OFF, family)) return POWER_OFF;
  if (now == powerProfileWord(POWER_RECOMMENDED, family)) return POWER_RECOMMENDED;
  if (now == powerProfileWord(POWER_EXTREME, family)) return POWER_EXTREME;
  return POWER_CUSTOM;
}

// What the hardware is driven by right now. Wi-Fi draws far more than everything here saves and
// cannot sleep: while it is on, nothing is in force. A companion that repeats for others must
// hear everything: no RX sleep. A PC on the USB port holds light sleep and the idle sleep off
// (light sleep cuts the USB link), and so does a GPS that is taking a fix.
struct PowerConditions {
  bool wifi_active;
  bool repeating;
  bool usb_host;
  bool gps_fixing;   // the GPS is powered and read over a serial port, which light sleep would starve
};
static inline uint16_t powerInForce(uint16_t stored, PowerFamily family, const PowerConditions& now) {
  if (now.wifi_active) return 0;
  uint16_t word = powerSwitches(stored, family);
  if (now.repeating) word = powerWithRx(word, POWER_RX_OFF);
  if (now.usb_host || now.gps_fixing) word &= (uint16_t)~(POWER_SW_LIGHT | POWER_SW_IDLE);
  return word;
}
static inline bool powerSuspended(uint16_t stored, PowerFamily family, const PowerConditions& now) {
  return now.wifi_active && powerSwitches(stored, family) != 0;
}

// --- radio RX sleep: what the switch's level asks of the radio ----------------------------------
// The radio sleeps between listening windows timed to catch a sender's preamble
// (radiolib/RXPowerSaving). "on" assumes a 16-symbol preamble and so hears every sender; "deep"
// assumes the 32 symbols that senders from MeshCore 1.16 use and does not hear older ones. Both
// at the catch level PowerSaving 18 calls balanced.
struct PowerRxPlan {
  bool enabled;
  uint8_t level;
  uint8_t preamble;
};
#define POWER_RX_CATCH_LEVEL 6
static inline PowerRxPlan powerRxPlan(uint8_t rx_level) {
  PowerRxPlan plan;
  plan.enabled = rx_level != POWER_RX_OFF;
  plan.level = POWER_RX_CATCH_LEVEL;
  plan.preamble = rx_level >= POWER_RX_DEEP ? 32 : 16;
  return plan;
}

// --- the GPS duty cycle and the receive amplifier ----------------------------------------------
// Both ride on what MeshCore 1.19 already has (`gps period`, `set radio.fem.rxgain`), and both
// give the owner's own setting back when the switch goes off.

// The GPS is powered for a fix, then off for this long. The owner's own period is kept when it
// is longer; a GPS the owner runs continuously (0) is given the switch's period while it is on.
#define POWER_GPS_PERIOD_SECS 1800
static inline uint32_t powerGpsPeriod(uint32_t owners_secs, bool gps_switch_in_force) {
  if (!gps_switch_in_force) return owners_secs;
  return owners_secs > POWER_GPS_PERIOD_SECS ? owners_secs : POWER_GPS_PERIOD_SECS;
}

// The amplifier is switched with the board's own command, which also stores the setting. So the
// switch remembers, in the stored word, that it found the amplifier on (POWER_LNA_RESTORE) and
// switches it back on when it is no longer in force.
enum PowerLnaAct : uint8_t { POWER_LNA_LEAVE = 0, POWER_LNA_TURN_OFF = 1, POWER_LNA_TURN_ON = 2 };
// [amplifier_on]: what the board says now. [stored] is updated; the caller saves it when the
// return value is not POWER_LNA_LEAVE.
static inline PowerLnaAct powerLnaStep(bool lna_off_in_force, bool amplifier_on, uint16_t* stored) {
  if (lna_off_in_force) {
    if (!amplifier_on) return POWER_LNA_LEAVE;
    *stored |= POWER_LNA_RESTORE;
    return POWER_LNA_TURN_OFF;
  }
  if (!(*stored & POWER_LNA_RESTORE)) return POWER_LNA_LEAVE;
  *stored &= (uint16_t)~POWER_LNA_RESTORE;
  return amplifier_on ? POWER_LNA_LEAVE : POWER_LNA_TURN_ON;
}

// --- ESP32: what the chip's power management is asked for --------------------------------------
// From IoTThinks' PowerSaving 18 (PowerSaving.cpp, by Kevin Le): the processor scales between
// 10 and 80 MHz (Bluetooth needs 80 at its peaks), and automatic light sleep is used only on
// boards whose USB is the chip's own (hardware CDC): on a board with a UART bridge it loses
// serial input. [base_mhz] is what the board ran at before anything was asked.
struct PowerEsp32Plan {
  uint16_t max_mhz;
  uint16_t min_mhz;
  bool light_sleep;
  bool bt_modem_sleep;
  bool yield_when_idle;   // the loop must block for the idle task, or neither scaling nor sleep happens
  uint16_t rest_ms;       // how long the loop rests when it has nothing to do
  bool uart_wakeup;       // light sleep on a board with a USB bridge: a serial byte must wake it
};
#define POWER_REST_MS       10
#define POWER_REST_IDLE_MS  50
#define POWER_ESP32_MAX_MHZ 80
#define POWER_ESP32_MIN_MHZ 10
// [idle_now]: nobody has been connected for a while (helpers/IdleSleep.h). Then, with the idle
// switch in force, a board with a USB bridge may sleep too: all it can lose is the first bytes of
// a PC's first frame, and the byte wakes it.
static inline PowerEsp32Plan powerEsp32Plan(uint16_t in_force, bool hw_usb_cdc, uint16_t base_mhz, bool idle_now = false) {
  PowerEsp32Plan plan;
  bool cpu = (in_force & POWER_SW_CPU) != 0;
  plan.max_mhz = cpu && base_mhz > POWER_ESP32_MAX_MHZ ? POWER_ESP32_MAX_MHZ : base_mhz;
  plan.min_mhz = cpu && base_mhz > POWER_ESP32_MIN_MHZ ? POWER_ESP32_MIN_MHZ : base_mhz;
  bool idle_sleep = idle_now && (in_force & POWER_SW_IDLE) != 0;
  plan.light_sleep = ((in_force & POWER_SW_LIGHT) != 0 && hw_usb_cdc) || idle_sleep;
  plan.uart_wakeup = plan.light_sleep && !hw_usb_cdc;
  plan.rest_ms = idle_sleep ? POWER_REST_IDLE_MS : POWER_REST_MS;
  plan.bt_modem_sleep = (in_force & POWER_SW_BLE_SLEEP) != 0;
  plan.yield_when_idle = cpu || plan.light_sleep;
  return plan;
}
static inline bool powerEsp32PlanSame(const PowerEsp32Plan& a, const PowerEsp32Plan& b) {
  return a.max_mhz == b.max_mhz && a.min_mhz == b.min_mhz && a.light_sleep == b.light_sleep &&
         a.bt_modem_sleep == b.bt_modem_sleep && a.uart_wakeup == b.uart_wakeup;
}

// --- the console's words -------------------------------------------------------------------

static inline const char* powerProfileName(PowerProfile p) {
  switch (p) {
    case POWER_OFF: return "off";
    case POWER_RECOMMENDED: return "recommended";
    case POWER_EXTREME: return "extreme";
    default: return "custom";
  }
}

struct PowerSwitchName { const char* name; uint16_t bit; };
static const PowerSwitchName POWER_SWITCH_NAMES[] = {
  { "cpu", POWER_SW_CPU }, { "ble.sleep", POWER_SW_BLE_SLEEP }, { "ble.tune", POWER_SW_BLE_TUNE },
  { "light", POWER_SW_LIGHT }, { "idle", POWER_SW_IDLE }, { "gps", POWER_SW_GPS }, { "lna.off", POWER_SW_LNA_OFF },
};
static const int POWER_SWITCH_COUNT = (int)(sizeof(POWER_SWITCH_NAMES) / sizeof(POWER_SWITCH_NAMES[0]));

// "profile=recommended cpu=1 ble.sleep=1 ble.tune=1 light=1 idle=0 gps=0 lna.off=0 rx=off":
// only the switches the family has. Returns the length written (always NUL-terminated).
static inline int powerFormat(uint16_t stored, PowerFamily family, char* out, size_t max_len) {
  if (max_len == 0) return 0;
  uint16_t now = powerSwitches(stored, family), mask = powerFamilyMask(family);
  int n = snprintf(out, max_len, "profile=%s", powerProfileName(powerProfileOf(stored, family)));
  for (int i = 0; i < POWER_SWITCH_COUNT && n > 0 && (size_t)n < max_len; i++) {
    if (!(mask & POWER_SWITCH_NAMES[i].bit)) continue;
    n += snprintf(out + n, max_len - n, " %s=%d", POWER_SWITCH_NAMES[i].name, (now & POWER_SWITCH_NAMES[i].bit) ? 1 : 0);
  }
  if (n > 0 && (size_t)n < max_len) {
    static const char* const rx[] = { "off", "on", "deep" };
    n += snprintf(out + n, max_len - n, " rx=%s", rx[powerRxLevel(now)]);
  }
  if (n < 0) { out[0] = 0; return 0; }
  return (size_t)n < max_len ? n : (int)max_len - 1;
}

// `power off|recommended|extreme`: the profile's switches, marked as chosen. False for any other word.
static inline bool powerSetProfile(const char* word, PowerFamily family, uint16_t* stored) {
  PowerProfile p;
  if (strcmp(word, "off") == 0) p = POWER_OFF;
  else if (strcmp(word, "recommended") == 0) p = POWER_RECOMMENDED;
  else if (strcmp(word, "extreme") == 0) p = POWER_EXTREME;
  else return false;
  *stored = (uint16_t)(powerProfileWord(p, family) | POWER_CHOSEN | (*stored & POWER_LNA_RESTORE));
  return true;
}

// `set power.<switch> on|off`, `set power.rx off|on|deep`: [name] is what follows "power.",
// [value] the word after it. Starts from the switches that count now, so the first single change
// on an untouched radio keeps the rest of its starting profile. Returns 0 done, 1 unknown switch,
// 2 bad value, 3 the family has no such switch.
static inline int powerSetSwitch(const char* name, const char* value, PowerFamily family, uint16_t* stored) {
  uint16_t word = powerSwitches(*stored, family), mask = powerFamilyMask(family);
  if (strcmp(name, "rx") == 0) {
    uint8_t level;
    if (strcmp(value, "off") == 0) level = POWER_RX_OFF;
    else if (strcmp(value, "on") == 0) level = POWER_RX_CAUTIOUS;
    else if (strcmp(value, "deep") == 0) level = POWER_RX_DEEP;
    else return 2;
    *stored = (uint16_t)(powerWithRx(word, level) | POWER_CHOSEN | (*stored & POWER_LNA_RESTORE));
    return 0;
  }
  for (int i = 0; i < POWER_SWITCH_COUNT; i++) {
    if (strcmp(name, POWER_SWITCH_NAMES[i].name) != 0) continue;
    if (!(mask & POWER_SWITCH_NAMES[i].bit)) return 3;
    bool on;
    if (strcmp(value, "on") == 0) on = true;
    else if (strcmp(value, "off") == 0) on = false;
    else return 2;
    word = on ? (uint16_t)(word | POWER_SWITCH_NAMES[i].bit) : (uint16_t)(word & ~POWER_SWITCH_NAMES[i].bit);
    *stored = (uint16_t)(word | POWER_CHOSEN | (*stored & POWER_LNA_RESTORE));
    return 0;
  }
  return 1;
}
