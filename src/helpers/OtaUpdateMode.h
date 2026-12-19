#pragma once

// OTA update mode (lou-23rc2, docs/ota.md): `ota update` reboots the node into a boot that
// starts only the network link and the download, so no TLS fetch ever shares the heap with
// the MQTT sessions. The decisions, the one-shot trigger kept in RTC memory and the result
// kept in NVS are here; ESP32ManifestOTA.cpp does the I/O. Host-tested in test_ota_auto
// (test_ota_update_mode.cpp).

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// A board without PSRAM running two TLS sessions has no room for a third handshake (40-50 KB,
// one 16 KiB record buffer) nor, once fragmented, for the 24 KiB task stack: in the field
// "OTA task spawn failed" and "manifest HTTP -1" (Heltec V3, WSL3). There the manifest is
// read only in update mode.
static inline bool otaDryRunNeedsUpdateMode(bool has_psram, int tls_sessions) {
  return !has_psram && tls_sessions >= 2;
}

// Any reboot from an image still pending verification rolls it back (ESP-IDF marks it
// aborted), so update mode starts only from a proven image, or one with no state at all
// (flashed by cable). Marking it valid first would defeat the proof rule.
static inline const char* otaUpdateModeRefusal(bool image_pending) {
  return image_pending ? "ERR: this image is not proven yet and a reboot now would roll it "
                         "back; ota update once it is marked valid"
                       : NULL;
}

// ---- The trigger: one RTC_NOINIT record, read and cleared first thing at boot --------------
// It survives esp_restart() but not a power cut, after which the record is garbage and fails
// its check: a power cut always boots normally. A spent trigger keeps its counter, so the next
// request while power holds is numbered after it.
#define OTA_UM_TRIGGER_MAGIC 0x55504421u   // "UPD!"
#define OTA_UM_TRIGGER_SPENT 0x55504400u
#define OTA_UM_CHANNEL_MAX   7

struct OtaUmTrigger {
  uint32_t magic;
  uint8_t channel;
  uint8_t counter;
  uint16_t check;
};

static inline uint16_t otaUmTriggerCheck(uint32_t magic, uint8_t channel, uint8_t counter) {
  return (uint16_t)~(((uint16_t)counter << 8 | channel) ^ (uint16_t)(magic >> 16) ^ (uint16_t)magic);
}

static inline bool otaUmTriggerChecks(const OtaUmTrigger& t) {
  return (t.magic == OTA_UM_TRIGGER_MAGIC || t.magic == OTA_UM_TRIGGER_SPENT) &&
         t.channel <= OTA_UM_CHANNEL_MAX && t.counter != 0 &&
         t.check == otaUmTriggerCheck(t.magic, t.channel, t.counter);
}

// The record to write just before the restart.
static inline OtaUmTrigger otaUmTriggerArm(const OtaUmTrigger& prev, uint8_t channel) {
  OtaUmTrigger t;
  t.magic = OTA_UM_TRIGGER_MAGIC;
  t.channel = channel <= OTA_UM_CHANNEL_MAX ? channel : 0;
  t.counter = otaUmTriggerChecks(prev) && prev.counter != 0xFF ? (uint8_t)(prev.counter + 1) : 1;
  t.check = otaUmTriggerCheck(t.magic, t.channel, t.counter);
  return t;
}

// At boot: true when this boot is update mode, with the channel and the request's number.
// Only a software restart counts (a panic or watchdog after the trigger was written boots
// normally). The record is spent in every case, so a crash in update mode cannot loop.
static inline bool otaUmTriggerTake(OtaUmTrigger* t, bool software_reset, uint8_t* channel,
                                    uint8_t* counter) {
  if (t == NULL) return false;
  const bool armed = t->magic == OTA_UM_TRIGGER_MAGIC && otaUmTriggerChecks(*t);
  if (otaUmTriggerChecks(*t)) {
    t->magic = OTA_UM_TRIGGER_SPENT;
    t->check = otaUmTriggerCheck(t->magic, t->channel, t->counter);
  } else {
    memset(t, 0, sizeof(*t));
  }
  if (!armed || !software_reset) return false;
  if (channel) *channel = t->channel;
  if (counter) *counter = t->counter;
  return true;
}

// ", largest block 16372 B of 41200 B free", appended when it fits whole.
static inline void otaHeapAppend(char* reply, size_t size, uint32_t free_heap, uint32_t largest) {
  if (reply == NULL || size == 0) return;
  char note[56];
  int n = snprintf(note, sizeof(note), ", largest block %lu B of %lu B free",
                   (unsigned long)largest, (unsigned long)free_heap);
  size_t have = strnlen(reply, size);
  if (have + (size_t)n < size) memcpy(reply + have, note, (size_t)n + 1);
}
