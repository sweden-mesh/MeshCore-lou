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

// ", largest block 16372 B of 41200 B free", appended when it fits whole.
static inline void otaHeapAppend(char* reply, size_t size, uint32_t free_heap, uint32_t largest) {
  if (reply == NULL || size == 0) return;
  char note[56];
  int n = snprintf(note, sizeof(note), ", largest block %lu B of %lu B free",
                   (unsigned long)largest, (unsigned long)free_heap);
  size_t have = strnlen(reply, size);
  if (have + (size_t)n < size) memcpy(reply + have, note, (size_t)n + 1);
}
