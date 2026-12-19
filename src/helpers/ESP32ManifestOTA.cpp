#ifdef ESP_PLATFORM

#include "ESP32Board.h"
#include "NetworkLink.h"

// ---------------------------------------------------------------------------
// Manifest-driven pull OTA (observer / MQTT-bridge builds only)
//
// The observer already holds a live WiFi station connection (for the MQTT
// bridge) and embeds a root-CA bundle, so it can fetch its own firmware. The
// caller (CommonCLI) stops the MQTT bridge first to free heap/TLS, then calls
// this. We read the web-flasher manifest (config.json), find the `flash-update`
// (app-only) build for our own variant, refuse partition-change releases (OTA
// can't rewrite the partition table), skip if already up to date, then stream
// the .bin straight into the inactive OTA slot via HTTPUpdate.
// ---------------------------------------------------------------------------
#if defined(WITH_MQTT_BRIDGE)
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Update.h>
#include <ArduinoJson.h>
#include <mbedtls/sha256.h>
#include "OtaVerifyLogic.h"
#include <ForkFeatures.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_partition.h>
#include <esp_ota_ops.h>
#include <esp_image_format.h>
#include <esp_heap_caps.h>
#include <esp_attr.h>
#include <nvs.h>
#include "OtaChannel.h"
#include "OtaCheckPolicy.h"
#include "OtaUpdateMode.h"
#include "bridges/MQTTBridge.h"
#include <atomic>

static portMUX_TYPE ota_check_mux = portMUX_INITIALIZER_UNLOCKED;
static struct {
  OtaCheckPolicy::State state;
  ESP32Board* board;
  const char* version;
  uint8_t channel;
  char reply[160];
} ota_check;

static void ota_check_entry(void*) {
  char reply[160] = {};
  portENTER_CRITICAL(&ota_check_mux);
  ESP32Board* board = ota_check.board;
  const char* version = ota_check.version;
  const uint8_t channel = ota_check.channel;
  portEXIT_CRITICAL(&ota_check_mux);
  NetworkLink& network = activeNetworkLink();
  network.lockSwitching();
  board->otaFromManifestImpl(ota_resolve_base(channel), version, true, reply);
  network.unlockSwitching();
  const uint32_t now = millis();
  portENTER_CRITICAL(&ota_check_mux);
  memcpy(ota_check.reply, reply, sizeof(reply));
  OtaCheckPolicy::complete(ota_check.state, now, channel);
  portEXIT_CRITICAL(&ota_check_mux);
  vTaskDelete(nullptr);
}

// Internal RAM before each step that needs a large piece of it (a task stack, a TLS
// handshake's 16 KiB record buffer): a failure report must tell heap from network, and
// total free heap says little once it is fragmented.
// A TLS fetch's stack: the handshake (cert-bundle verify of GitHub's RSA chain) needs more
// than 8 KB; 24 KB is what lou-22 used for its update and never overflowed.
static const uint32_t kOtaTlsTaskStack = 24576;

static struct { uint32_t free_heap, largest; } ota_heap;

static void ota_heapNote(const char* before) {
  ota_heap.free_heap = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  ota_heap.largest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
  // The low-water mark since boot: in update mode, where one session runs at a time, the
  // mark before the image handshake less the free heap at boot is what the manifest's
  // handshakes and redirects took at their worst (docs/ota.md, "On the bench").
  Serial.printf("OTA: before %s, largest block %lu B of %lu B free, lowest %lu B\n", before,
                (unsigned long)ota_heap.largest, (unsigned long)ota_heap.free_heap,
                (unsigned long)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
}

static void ota_heapAppend(char* reply) {
  otaHeapAppend(reply, 160, ota_heap.free_heap, ota_heap.largest);
}

// The update-mode trigger: survives esp_restart(), garbage after a power cut, which
// otaUmTriggerTake() rejects.
static RTC_NOINIT_ATTR OtaUmTrigger ota_um_trigger;

bool ESP32Board::otaImagePending() {
  const esp_partition_t* running = esp_ota_get_running_partition();
  esp_ota_img_states_t state;
  return running && esp_ota_get_state_partition(running, &state) == ESP_OK &&
         state == ESP_OTA_IMG_PENDING_VERIFY;
}

void ESP32Board::otaRebootIntoUpdateMode(uint8_t channel) {
  ota_um_trigger = otaUmTriggerArm(ota_um_trigger, channel);
  Serial.printf("OTA: rebooting into update mode #%u\n", ota_um_trigger.counter);
  Serial.flush();
  esp_restart();
}

bool ESP32Board::otaUpdateModeTake(uint8_t* channel, uint8_t* counter) {
  return otaUmTriggerTake(&ota_um_trigger, esp_reset_reason() == ESP_RST_SW, channel, counter);
}

// The result outlives a power cut, unlike the trigger: NVS, one blob, read by the normal
// boot and cleared once its owner has read it (`get ota`).
#define OTA_UM_NVS_NAMESPACE "lou-ota"
#define OTA_UM_NVS_KEY       "um-result"

static void ota_um_saveResult(const OtaUmResult& r) {
  uint8_t buf[OTA_UM_RESULT_LEN];
  otaUmResultEncode(r, buf);
  nvs_handle_t h;
  if (nvs_open(OTA_UM_NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) return;
  if (nvs_set_blob(h, OTA_UM_NVS_KEY, buf, sizeof(buf)) == ESP_OK) nvs_commit(h);
  nvs_close(h);
}

bool ESP32Board::otaUpdateModeResult(OtaUmResult* out) {
  uint8_t buf[OTA_UM_RESULT_LEN];
  size_t len = sizeof(buf);
  nvs_handle_t h;
  if (nvs_open(OTA_UM_NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) return false;
  const bool read = nvs_get_blob(h, OTA_UM_NVS_KEY, buf, &len) == ESP_OK;
  nvs_close(h);
  return read && otaUmResultDecode(buf, len, out);
}

void ESP32Board::otaUpdateModeResultClear() {
  nvs_handle_t h;
  if (nvs_open(OTA_UM_NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) return;
  if (nvs_erase_key(h, OTA_UM_NVS_KEY) == ESP_OK) nvs_commit(h);
  nvs_close(h);
}

// How far the fetch got, and what it was offered: the deadline reads it from another task.
static struct {
  volatile uint8_t step;
  char tried[OTA_UM_TRIED_LEN];
} ota_progress;
static bool ota_update_mode = false;   // the fetch leaves the restart to otaUpdateModeRun()

struct OtaUmTask {
  ESP32Board* board;
  const char* ssid;
  const char* password;
  uint8_t tx_power;
  uint8_t power_save;
  const char* manifest_base;
  const char* current_ver;
  bool written;
  char reply[160];
  std::atomic<bool> done;
};

static void ota_um_entry(void* param) {
  OtaUmTask* t = static_cast<OtaUmTask*>(param);
  ota_progress.step = OTA_UM_STEP_NETWORK;
  NetworkLink& network = activeNetworkLink();
  network.setWifiTxPower(t->tx_power);
  if (network.isAutomatic()) {
    network.bootstrap(t->ssid, t->password, NETWORK_ETHERNET_BOOT_WAIT_MS);
  } else {
    network.begin(t->ssid, t->password);
  }
  while (!network.isConnected()) {   // a link that never comes is ended by the deadline
    network.maintain(millis(), t->power_save);
    delay(100);
  }
  network.lockSwitching();
  ota_progress.step = OTA_UM_STEP_MANIFEST;
  t->written = t->board->otaFromManifestImpl(t->manifest_base, t->current_ver, false, t->reply);
  t->done.store(true, std::memory_order_release);
  vTaskDelete(nullptr);
}

// Nothing else runs: no MQTT slot, no bridge, no mesh loop, so the task's 24 KiB stack and
// the TLS handshakes find the heap as it is at boot. The image is never marked valid here
// (the fork's proof runs in the loop, which update mode never reaches); a new one boots
// pending and proves itself as after any update. Every way out is a restart into the
// normal boot.
void ESP32Board::otaUpdateModeRun(uint8_t channel, uint8_t counter, const char* wifi_ssid,
                                  const char* wifi_password, uint8_t wifi_tx_power,
                                  uint8_t wifi_power_save, const char* current_ver) {
  const uint32_t started = millis();
  Serial.printf("OTA: update mode #%u, channel %s\n", counter, ota_channel_name(channel));
  inhibit_sleep = true;
  ota_update_mode = true;
  static OtaUmTask task;
  task.board = this;
  task.ssid = wifi_ssid;
  task.password = wifi_password;
  task.tx_power = wifi_tx_power;
  task.power_save = wifi_power_save;
  task.manifest_base = ota_resolve_base(channel);
  task.current_ver = current_ver;
  ota_progress.step = OTA_UM_STEP_START;
  ota_heapNote("the OTA task");
  uint8_t outcome;
  if (xTaskCreatePinnedToCore(ota_um_entry, "ota", 24576, &task, 5, nullptr, 1) != pdPASS) {
    strcpy(task.reply, "ERR: OTA task spawn failed");
    ota_heapAppend(task.reply);
    outcome = OTA_UM_FAILED;
  } else {
    while (!task.done.load(std::memory_order_acquire) && !otaUmDeadlinePassed(started, millis())) {
      delay(100);
    }
    if (task.done.load(std::memory_order_acquire)) {
      outcome = otaUmOutcomeOf(task.written, task.reply);
    } else {
      // The slot may hold part of an image; it was never made bootable.
      snprintf(task.reply, sizeof(task.reply), "ERR: deadline reached at %s",
               otaUmStepName(ota_progress.step));
      outcome = OTA_UM_DEADLINE;
    }
  }
  OtaUmResult result = {};
  result.outcome = outcome;
  result.step = ota_progress.step;
  result.counter = counter;
  result.largest_block = ota_heap.largest;
  result.free_heap = ota_heap.free_heap;
  result.elapsed_ms = millis() - started;
  strncpy(result.tried, ota_progress.tried, sizeof(result.tried) - 1);
  strncpy(result.detail, task.reply, sizeof(result.detail) - 1);
  ota_um_saveResult(result);
  Serial.printf("OTA: update mode #%u ends (%u) after %lu ms, lowest heap %lu B: %s\n", counter,
                outcome, (unsigned long)result.elapsed_ms,
                (unsigned long)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL), task.reply);
  Serial.flush();
  delay(200);
  esp_restart();
}

// Slots that hold a TLS session or keep trying for one.
static int ota_tls_sessions() {
  int n = 0;
  for (int i = 0; i < RUNTIME_MQTT_SLOTS; i++) {
    MQTTBridge::SlotStatusSnapshot slot;
    if (MQTTBridge::getSlotStatusSnapshot(i, &slot) && strcmp(slot.state, "inactive") != 0) n++;
  }
  return n;
}

bool ESP32Board::otaNeedsUpdateMode() {
  return otaDryRunNeedsUpdateMode(psramFound(), ota_tls_sessions());
}

void ESP32Board::otaCheck(uint8_t channel, const char* current_ver, char reply[]) {
  if (otaNeedsUpdateMode()) {
    snprintf(reply, 160, "ERR: no room for a third TLS session here (no PSRAM, %d MQTT sessions); "
             "ota update reads the manifest with them down", ota_tls_sessions());
    return;
  }
  char snapshot[160] = {};
  portENTER_CRITICAL(&ota_check_mux);
  const auto read = OtaCheckPolicy::read(ota_check.state, millis(), channel);
  if (read.reply == OtaCheckPolicy::Reply::Cached) {
    memcpy(snapshot, ota_check.reply, sizeof(snapshot));
  }
  if (read.start) {
    ota_check.board = this;
    ota_check.version = current_ver;
    ota_check.channel = channel;
  }
  portEXIT_CRITICAL(&ota_check_mux);

  // Core 0's idle task frees the finished worker's stack and TCB.
  if (read.start) ota_heapNote("the check task");
  if (read.start && xTaskCreatePinnedToCore(ota_check_entry, "ota-check", kOtaTlsTaskStack,
                                           nullptr, 1, nullptr, 0) != pdPASS) {
    strcpy(snapshot, "ERR: OTA task spawn failed");
    ota_heapAppend(snapshot);
    portENTER_CRITICAL(&ota_check_mux);
    memcpy(ota_check.reply, snapshot, sizeof(snapshot));
    OtaCheckPolicy::complete(ota_check.state, millis(), channel);
    portEXIT_CRITICAL(&ota_check_mux);
    strcpy(reply, snapshot);
    return;
  }
  switch (read.reply) {
    case OtaCheckPolicy::Reply::Cached:
      snprintf(reply, 160, "[%lus ago] %s", (unsigned long)(read.age_ms / 1000), snapshot);
      break;
    case OtaCheckPolicy::Reply::Started:
      strcpy(reply, "OTA check started; read again in a few seconds");
      break;
    case OtaCheckPolicy::Reply::Running:
      strcpy(reply, "OTA check running; read again in a few seconds");
      break;
    case OtaCheckPolicy::Reply::Busy:
      strcpy(reply, "ERR: OTA update busy; retry check later");
      break;
  }
}

// Embedded CA bundle (produced by board_build.embed_files). Weak so non-bundle
// builds still link; we check for presence at runtime.
extern const uint8_t rootca_crt_bundle_start[] asm("_binary_src_certs_x509_crt_bundle_bin_start") __attribute__((weak));
extern const uint8_t rootca_crt_bundle_end[] asm("_binary_src_certs_x509_crt_bundle_bin_end") __attribute__((weak));

// Extract the trailing build hash. For a filename we first drop a ".bin"
// suffix, then take the token after the last '-'. Works for both the manifest
// asset name ("...-v1.16.0-8b084d5.bin" -> "8b084d5") and the embedded
// FIRMWARE_VERSION ("v1.16.0-observer-8b084d5" -> "8b084d5").
static void ota_extractHash(const char* s, char* out, size_t out_sz) {
  if (!s) { if (out_sz) out[0] = 0; return; }
  size_t len = strlen(s);
  if (len > 4 && strcmp(s + len - 4, ".bin") == 0) len -= 4;
  size_t i = len;
  while (i > 0 && s[i - 1] != '-') i--;
  size_t n = len - i;
  if (n >= out_sz) n = out_sz - 1;
  memcpy(out, s + i, n);
  out[n] = 0;
}

// Split a version token "vMAJOR.MINOR.PATCH[.BUILD]" into its base
// ("vMAJOR.MINOR.PATCH") and build number (BUILD, or -1 if there's no 4th
// component). The base has exactly two dots; a third dot introduces the build.
static void ota_parseVersion(const char* ver, char* base_out, size_t base_sz, int* build_out) {
  *build_out = -1;
  if (base_sz) base_out[0] = 0;
  if (!ver) return;
  int dots = 0, third_dot = -1;
  for (int j = 0; ver[j]; j++) {
    if (ver[j] == '.' && ++dots == 3) { third_dot = j; break; }
  }
  if (third_dot >= 0) {
    size_t n = (size_t)third_dot;
    if (n >= base_sz) n = base_sz - 1;
    memcpy(base_out, ver, n);
    base_out[n] = 0;
    *build_out = atoi(ver + third_dot + 1);
  } else {
    strncpy(base_out, ver, base_sz - 1);
    base_out[base_sz - 1] = 0;
  }
}

// Read the compat tag of the image just written to `part`, bounded by the image's own
// length: bytes past it can be a stale, tagged image from an earlier flash.
static bool ota_readImageCompat(const esp_partition_t* part, OtaCompat* out) {
  const esp_partition_pos_t pos = { part->address, part->size };
  esp_image_metadata_t meta;
  if (esp_image_verify(ESP_IMAGE_VERIFY_SILENT, &pos, &meta) != ESP_OK) return false;
  static const size_t kChunk = 2048, kTail = 64;  // tail > tag + value, so a split tag is seen whole
  static uint8_t buf[kTail + kChunk];
  size_t have = 0;
  for (uint32_t off = 0; off < meta.image_len;) {
    size_t n = meta.image_len - off;
    if (n > kChunk) n = kChunk;
    if (esp_partition_read(part, off, buf + have, n) != ESP_OK) return false;
    have += n;
    off += n;
    const char* v = ota_compat_find(buf, have);
    if (v) return ota_compat_parse(v, out);
    if (have > kTail) {
      memmove(buf, buf + have - kTail, kTail);
      have = kTail;
    }
  }
  return false;
}

// Canonical signature of the FLASHED partition table — MUST match
// scripts/partition_signature.py: each entry "type:subtype:offset:size" in
// lowercase hex, sorted by offset, joined by ','. Lets `ota update` compare the
// target build's partition layout (carried in the manifest as partSig) against
// what's actually on this device, instead of a blanket per-variant flag.
static void ota_partitionSignature(char* out, size_t out_sz) {
  struct PE { uint8_t type, subtype; uint32_t off, size; } e[24];
  int n = 0;
  esp_partition_iterator_t it =
      esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, nullptr);
  while (it != nullptr && n < (int)(sizeof(e) / sizeof(e[0]))) {
    const esp_partition_t* p = esp_partition_get(it);
    e[n].type = (uint8_t)p->type;
    e[n].subtype = (uint8_t)p->subtype;
    e[n].off = p->address;
    e[n].size = p->size;
    n++;
    it = esp_partition_next(it);
  }
  esp_partition_iterator_release(it);  // safe on NULL (loop exhausted)
  // insertion sort by offset (matches the script's sort key)
  for (int i = 1; i < n; i++) {
    PE k = e[i];
    int j = i - 1;
    while (j >= 0 && e[j].off > k.off) { e[j + 1] = e[j]; j--; }
    e[j + 1] = k;
  }
  size_t pos = 0;
  if (out_sz) out[0] = 0;
  for (int i = 0; i < n && pos + 1 < out_sz; i++) {
    pos += snprintf(out + pos, out_sz - pos, "%s%x:%x:%x:%x",
                    i ? "," : "", e[i].type, e[i].subtype, (unsigned)e[i].off, (unsigned)e[i].size);
  }
}

// Parameters handed to the worker task; lives on otaFromManifest()'s stack,
// which stays valid because that function blocks until the worker signals done.
struct OtaTaskArgs {
  ESP32Board* self;
  const char* manifest_base;
  const char* current_ver;
  bool dry_run;
  char* reply;
  bool result;
  std::atomic<bool> done;
};

static void ota_task_entry(void* param) {
  OtaTaskArgs* a = static_cast<OtaTaskArgs*>(param);
  a->result = a->self->otaFromManifestImpl(a->manifest_base, a->current_ver, a->dry_run, a->reply);
  a->done.store(true, std::memory_order_release);
  vTaskDelete(nullptr);
}

bool ESP32Board::otaFromManifest(const char* manifest_base, const char* current_ver, bool dry_run, char reply[]) {
  portENTER_CRITICAL(&ota_check_mux);
  const bool allowed = OtaCheckPolicy::beginUpdate(ota_check.state);
  portEXIT_CRITICAL(&ota_check_mux);
  if (!allowed) {
    strcpy(reply, "ERR: OTA check/update running; retry update in a few seconds");
    return false;
  }
  // The TLS handshake (cert-bundle verify) + JSON parse / HTTPUpdate use far more
  // stack than the ~8 KB loop task offers — especially when reached via the deep
  // mesh-receive call chain (it overflows the loopTask canary). Run the work in a
  // dedicated task and block here until it finishes. The stack is freed when the
  // task exits; on a successful update the chip reboots inside it.
  // The check and the update both fetch over TLS (GitHub serves releases over HTTPS only,
  // ar-11), so both need the TLS stack: with 8 KB the check overflowed its canary in the
  // handshake on the bench (LOUTEST, 2026-12-19). A board too short of heap for it does not
  // run the check beside its sessions (L24-1): it goes into update mode.
  static const uint32_t kOtaCheckTaskStack = kOtaTlsTaskStack;
  static const uint32_t kOtaUpdateTaskStack = kOtaTlsTaskStack;
  NetworkLink& network = activeNetworkLink();
  network.lockSwitching();
  OtaTaskArgs args = { this, manifest_base, current_ver, dry_run, reply, false, {false} };
  TaskHandle_t handle = nullptr;
  const uint32_t stack_bytes = dry_run ? kOtaCheckTaskStack : kOtaUpdateTaskStack;
  ota_heapNote("the OTA task");
  BaseType_t ok = xTaskCreatePinnedToCore(ota_task_entry, "ota", stack_bytes, &args, 5, &handle, 1);
  if (ok != pdPASS) {
    network.unlockSwitching();
    portENTER_CRITICAL(&ota_check_mux);
    OtaCheckPolicy::endUpdate(ota_check.state);
    portEXIT_CRITICAL(&ota_check_mux);
    strcpy(reply, "ERR: OTA task spawn failed");
    ota_heapAppend(reply);
    return false;
  }
  while (!args.done.load(std::memory_order_acquire)) {
    delay(50);  // Arduino delay() yields to other tasks
  }
  network.unlockSwitching();
  portENTER_CRITICAL(&ota_check_mux);
  OtaCheckPolicy::endUpdate(ota_check.state);
  portEXIT_CRITICAL(&ota_check_mux);
  return args.result;
}

// The fork's note of what this image was, for the image it is about to become
// (examples/simple_repeater/ForkOta.cpp). Weak: only the repeater defines it.
extern "C" void forkOtaAccepted(const char* version) __attribute__((weak));

bool ESP32Board::otaFromManifestImpl(const char* manifest_base, const char* current_ver, bool dry_run, char reply[]) {
#if !defined(OTA_MANIFEST_BASE) || !defined(OTA_VARIANT)
  strcpy(reply, "ERR: OTA not configured (build via build.sh)");
  return false;
#else
#if defined(OTA_MANIFEST_BASE_POLL)
  const bool poll_channel = strcmp(manifest_base, ota_resolve_base(OTA_CH_POLL)) == 0;
  if (poll_channel && !ota_poll_available()) {
    strcpy(reply, "ERR: poll OTA unavailable for this firmware variant");
    return false;
  }
#endif
  if (!activeNetworkLink().isConnected()) {
    snprintf(reply, 160, "ERR: %s not connected",
             activeNetworkLink().mediumName());
    return false;
  }

  size_t bundle_len = 0;
  if (rootca_crt_bundle_start != nullptr && rootca_crt_bundle_end != nullptr &&
      rootca_crt_bundle_end > rootca_crt_bundle_start) {
    bundle_len = (size_t)(rootca_crt_bundle_end - rootca_crt_bundle_start);
  }
  if (!dry_run && bundle_len == 0) {
    strcpy(reply, "ERR: no embedded cert bundle");
    return false;
  }

  // --- Fetch this variant's slim manifest ----------------------------------
  // <OTA_MANIFEST_BASE>/<OTA_VARIANT>.json — a ~180 byte per-variant file, not the
  // full config.json.
  char murl[200];
  HTTPClient http;
  WiFiClientSecure mclient;  // only used for the HTTPS (update) path

  // The manifest is signed (sig by the release key, checked below), so the pipe's
  // integrity no longer matters -- but the channel is GitHub's releases from ar-11,
  // which serve over HTTPS only and redirect `latest/download` to the asset, so the
  // fetch is TLS either way. On a board without PSRAM with two TLS slots up, the
  // handshake runs out of heap, so there it is never tried beside them
  // (otaNeedsUpdateMode).
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  mclient.setCACertBundle(rootca_crt_bundle_start, bundle_len);
#else
  mclient.setCACertBundle(rootca_crt_bundle_start);
#endif
  mclient.setTimeout(15000);
  snprintf(murl, sizeof(murl), "%s/%s.json", manifest_base, OTA_VARIANT);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if (!http.begin(mclient, murl)) {
    strcpy(reply, "ERR: manifest connect failed");
    return false;
  }

  if (!dry_run) { Serial.print("OTA: checking manifest "); Serial.println(murl); }

  // Force HTTP/1.0: a CDN (e.g. Cloudflare) answers HTTP/1.1 with chunked encoding
  // and no Content-Length; the raw chunked stream corrupts the parse. HTTP/1.0
  // yields a Connection: close, unframed body.
  http.useHTTP10(true);
  http.setTimeout(20000);
  ota_heapNote("the manifest handshake");
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    snprintf(reply, 160, "ERR: manifest HTTP %d", code);
    ota_heapAppend(reply);
    http.end();
    return false;
  }

  WiFiClient* stream = http.getStreamPtr();
  stream->setTimeout(20000);  // readBytes honours this, so a slow TLS link != EOF

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, *stream);
  http.end();
  if (err) {
    snprintf(reply, 160, "ERR: manifest parse (%s)", err.c_str());
    return false;
  }

  // Copy fields out before the document is reused/cleared.
  char file_url[200] = {0}, avail_version[48] = {0}, avail_base[40] = {0}, avail_hash[24] = {0};
  strncpy(file_url, doc["file"] | "", sizeof(file_url) - 1);
  strncpy(avail_version, doc["version"] | "", sizeof(avail_version) - 1);
  strncpy(avail_base, doc["baseVersion"] | "", sizeof(avail_base) - 1);
  strncpy(avail_hash, doc["hash"] | "", sizeof(avail_hash) - 1);
  int avail_build = doc["build"] | -1;
  bool legacy_partition_change = doc["partitionChange"] | false;
  char manifest_partsig[256] = {0};
  strncpy(manifest_partsig, doc["partSig"] | "", sizeof(manifest_partsig) - 1);
  // The signed image (ar-11): the image's SHA-256 and the release key's signature
  // over "sha256|version|file". Checked before a byte is downloaded.
  char manifest_sha[OTA_SHA256_HEX_LEN + 1] = {0}, manifest_sig[OTA_SIG_HEX_LEN + 1] = {0};
  strncpy(manifest_sha, doc["sha256"] | "", sizeof(manifest_sha) - 1);
  strncpy(manifest_sig, doc["sig"] | "", sizeof(manifest_sig) - 1);
  // The combination it is for (lou-14): signed again, with the names, as sig2.
  char manifest_variant[96] = {0}, manifest_features[8] = {0}, manifest_sig2[OTA_SIG_HEX_LEN + 1] = {0};
  strncpy(manifest_variant, doc["variant"] | "", sizeof(manifest_variant) - 1);
  strncpy(manifest_features, doc["features"] | "", sizeof(manifest_features) - 1);
  strncpy(manifest_sig2, doc["sig2"] | "", sizeof(manifest_sig2) - 1);
  doc.clear();
  ota_progress.step = OTA_UM_STEP_CHECK;
  strncpy(ota_progress.tried, avail_version, sizeof(ota_progress.tried) - 1);

  if (!file_url[0]) {
    strcpy(reply, "ERR: manifest missing file");
    return false;
  }
#if defined(OTA_RELEASE_PUBKEY)
  if (!otaManifestSignatureOk(OTA_RELEASE_PUBKEY, manifest_sha, avail_version, file_url, manifest_sig)) {
    strcpy(reply, "ERR: manifest not signed by the release key - refused");
    return false;
  }
  switch (otaManifestCombination(OTA_RELEASE_PUBKEY, manifest_sha, avail_version, file_url,
                                 manifest_variant, manifest_features, manifest_sig2,
                                 OTA_VARIANT, FORK_FEATURE_TOKEN)) {
    case OTA_COMBO_OK:
      break;
    case OTA_COMBO_UNSIGNED:
      strcpy(reply, "ERR: manifest does not sign its combination (sig2) - refused");
      return false;
    default:
      snprintf(reply, 160, "ERR: manifest is for %s, this node is %s - refused",
               manifest_variant, OTA_VARIANT);
      return false;
  }
#else
  strcpy(reply, "ERR: no release key in this build - an unsigned image is never flashed");
  return false;
#endif

  // Partition compatibility: prefer the precise per-build signature — compare the
  // target build's partition layout (manifest partSig) to what's actually flashed
  // on THIS device. Refuse only on a real mismatch (OTA can't rewrite the table).
  // Fall back to the legacy bool for manifests that predate partSig.
  bool partition_change;
  if (manifest_partsig[0]) {
    char dev_partsig[256];
    ota_partitionSignature(dev_partsig, sizeof(dev_partsig));
    partition_change = (strcmp(dev_partsig, manifest_partsig) != 0);
  } else {
    partition_change = legacy_partition_change;
  }

  // --- Determine current-vs-available --------------------------------------
  // Our running version token (e.g. "v1.16.0.5"), past the MCU prefix when there is one.
  char own_version[40];
  otaVersionToken(current_ver, own_version, sizeof(own_version));
  char own_base[40];
  int own_build;
  ota_parseVersion(own_version, own_base, sizeof(own_base), &own_build);

  // Fallback identity by commit hash (handles pre-build-number / local images that
  // carry no 4th version component). Shared-prefix compare absorbs the 7- vs 8-char
  // git abbreviation difference.
  char cur_hash[24];
  ota_extractHash(current_ver, cur_hash, sizeof(cur_hash));
  // Our manifests carry no "hash" field: the image's own name ends in it.
  if (!avail_hash[0]) ota_extractHash(file_url, avail_hash, sizeof(avail_hash));
  size_t lh = strlen(avail_hash), lc = strlen(cur_hash);
  size_t m = (lh < lc) ? lh : lc;
  bool hash_equal = (m >= 7 && strncmp(avail_hash, cur_hash, m) == 0);

  // Newer or not (OtaVerifyLogic.h, operator ruling 2026-10-08): the ar-N revision
  // decides first and never rolls back, then the build number, then the hash.
  (void)own_base; (void)avail_base;
  // The full strings: the revision sits after the version token.
  OtaVerdict verdict = otaUpdateVerdict(current_ver, avail_version, own_build, avail_build, hash_equal);
  int behind = (own_build >= 0 && avail_build >= 0) ? avail_build - own_build : 0;
  bool up_to_date = (verdict != OTA_NEWER);
  bool older = (verdict == OTA_OLDER);

  // Display strings carry the short commit hash in the same form as the asset
  // filename, e.g. "v1.16.0.2 (5acfdd7)" (or just the hash if there's no version).
  char avail_disp[72], own_disp[72];
  if (avail_version[0]) snprintf(avail_disp, sizeof(avail_disp), "%s (%s)", avail_version, avail_hash);
  else                  snprintf(avail_disp, sizeof(avail_disp), "%s", avail_hash);
  if (own_version[0])   snprintf(own_disp, sizeof(own_disp), "%s (%s)", own_version, cur_hash);
  else                  snprintf(own_disp, sizeof(own_disp), "%s", cur_hash);
  const char* pc_note = partition_change ? " [partition change: cable flash]" : "";

  // --- Report (dry run / `ota check`) --------------------------------------
  // Returns true iff an OTA-applicable update is available (not up-to-date and not
  // a partition-change build). `ota check` ignores the return and just shows the
  // reply; `ota update` uses it to decide whether to actually schedule the flash.
  if (dry_run) {
    int own_ar = otaRevisionOf(current_ver), avail_ar = otaRevisionOf(avail_version);
    if (older) {
      snprintf(reply, 160, "up to date: the channel offers an older build (%s)", avail_disp);
    } else if (up_to_date) {
      snprintf(reply, 160, "up to date: %s", avail_disp);
    } else if (own_ar >= 0 && avail_ar >= 0 && avail_ar > own_ar) {
      snprintf(reply, 160, "update available: %s -> %s (rev %d -> %d)%s", own_disp, avail_disp, own_ar, avail_ar, pc_note);
    } else if (behind > 0) {
      snprintf(reply, 160, "update available: %s -> %s (%d behind)%s", own_disp, avail_disp, behind, pc_note);
    } else {
      snprintf(reply, 160, "update available: %s -> %s%s", own_disp, avail_disp, pc_note);
    }
    return (!up_to_date && !partition_change);
  }

  // --- Gates (real `ota update`) -------------------------------------------
  if (partition_change) {
    snprintf(reply, 160, "ERR: %s needs cable flash (partition change)", avail_disp);
    return false;
  }
  if (up_to_date) {
    if (older) snprintf(reply, 160, "OK: the channel offers an older build (%s); not taken", avail_disp);
    else       snprintf(reply, 160, "OK: already up to date: %s", avail_disp);
    return false;
  }

  // --- Stream the .bin (the manifest's full URL) into the inactive OTA slot -
  ota_progress.step = OTA_UM_STEP_DOWNLOAD;
  Serial.printf("OTA: update %s -> %s\n", own_disp, avail_disp);
  Serial.print("OTA: downloading "); Serial.println(file_url);
  inhibit_sleep = true;  // keep awake through the flash

  WiFiClientSecure uclient;
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  uclient.setCACertBundle(rootca_crt_bundle_start, bundle_len);
#else
  uclient.setCACertBundle(rootca_crt_bundle_start);
#endif
  uclient.setTimeout(20000);

  // The image is streamed through SHA-256 into the inactive slot by hand rather than
  // through HTTPUpdate, which checks the transfer and not the content: the hash the
  // signed manifest names must match what was written before the slot is made
  // bootable, and a mismatch aborts the slot untouched (Update.abort()).
  HTTPClient ota_http;
  ota_http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);   // GitHub's releases/latest/download redirects
  ota_http.setTimeout(30000);   // a cold CDN/GitHub fetch of the .bin can take longer than 20 s
  if (!ota_http.begin(uclient, file_url)) {
    inhibit_sleep = false;
    strcpy(reply, "ERR: image connect failed");
    return false;
  }
  ota_heapNote("the image handshake");
  int img_code = ota_http.GET();
  if (img_code != HTTP_CODE_OK) {
    ota_http.end(); inhibit_sleep = false;
    snprintf(reply, 160, "ERR: image HTTP %d", img_code);
    ota_heapAppend(reply);
    return false;
  }
  int total = ota_http.getSize();
  if (total <= 0) {
    ota_http.end(); inhibit_sleep = false;
    strcpy(reply, "ERR: image has no length");
    return false;
  }
  if (!Update.begin((size_t)total, U_FLASH)) {
    ota_http.end(); inhibit_sleep = false;
    snprintf(reply, 160, "ERR: no room for %d bytes: %s", total, Update.errorString());
    return false;
  }
  mbedtls_sha256_context sha;
  mbedtls_sha256_init(&sha);
  mbedtls_sha256_starts(&sha, 0);
  WiFiClient* img = ota_http.getStreamPtr();
  static uint8_t chunk[1024];
  int written = 0, decile = -1;
  bool io_ok = true;
  while (ota_http.connected() && written < total) {
    size_t avail = img->available();
    if (avail == 0) { delay(1); continue; }
    int n = img->readBytes(chunk, avail > sizeof(chunk) ? sizeof(chunk) : avail);
    if (n <= 0) { io_ok = false; break; }
    mbedtls_sha256_update(&sha, chunk, (size_t)n);
    if (Update.write(chunk, (size_t)n) != (size_t)n) { io_ok = false; break; }
    written += n;
    int d = (int)((int64_t)written * 10 / total);
    if (d != decile) { decile = d; Serial.printf("OTA: %d%%\n", d * 10); }
  }
  ota_http.end();
  uint8_t digest[32];
  mbedtls_sha256_finish(&sha, digest);
  mbedtls_sha256_free(&sha);
  if (!io_ok || written != total) {
    Update.abort(); inhibit_sleep = false;
    snprintf(reply, 160, "ERR: image short: %d of %d bytes", written, total);
    Serial.print("OTA: FAILED - "); Serial.println(reply);
    return false;
  }
  if (!otaImageHashOk(digest, manifest_sha)) {
    Update.abort(); inhibit_sleep = false;
    strcpy(reply, "ERR: image hash does not match the signed manifest - slot discarded");
    Serial.print("OTA: FAILED - "); Serial.println(reply);
    return false;
  }
  ota_progress.step = OTA_UM_STEP_FINISH;
  if (!Update.end(true)) {
    inhibit_sleep = false;
    snprintf(reply, 160, "ERR: OTA finish failed: %s", Update.errorString());
    Serial.print("OTA: FAILED - "); Serial.println(reply);
    return false;
  }
  if (forkOtaAccepted) forkOtaAccepted(avail_version);
  Serial.println("OTA: verified and written, rebooting...");
  snprintf(reply, 160, "OK: %s written and verified, rebooting", avail_disp);
  if (!ota_update_mode) {
    delay(200);
    ESP.restart();
  }
  return true;
#endif  // OTA_MANIFEST_BASE && OTA_VARIANT
}
#else
void ESP32Board::otaCheck(uint8_t channel, const char* current_ver, char reply[]) {
  strcpy(reply, "ERR: not supported");
}
bool ESP32Board::otaFromManifest(const char* manifest_base, const char* current_ver, bool dry_run, char reply[]) {
  strcpy(reply, "ERR: not supported");
  return false;
}
bool ESP32Board::otaNeedsUpdateMode() { return false; }
bool ESP32Board::otaImagePending() { return false; }
void ESP32Board::otaRebootIntoUpdateMode(uint8_t) { esp_restart(); }
bool ESP32Board::otaUpdateModeTake(uint8_t*, uint8_t*) { return false; }
void ESP32Board::otaUpdateModeRun(uint8_t, uint8_t, const char*, const char*, uint8_t, uint8_t,
                                  const char*) { esp_restart(); }
bool ESP32Board::otaUpdateModeResult(OtaUmResult*) { return false; }
void ESP32Board::otaUpdateModeResultClear() { }
#endif  // WITH_MQTT_BRIDGE

#endif  // ESP_PLATFORM
