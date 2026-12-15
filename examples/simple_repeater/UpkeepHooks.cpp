// Upkeep (docs/upkeep.md, helpers/UpkeepLogic.h): the battery cut-off, the radio watchdog of
// the images without Wi-Fi, the spread of the node's own flood advert and the per-sender
// advert limit. In every image; the settings are the file /upkeep.
#include "MyMesh.h"

#ifndef NO_FORK_UPKEEP
#include <helpers/UpkeepLogic.h>
#if defined(ESP_PLATFORM)
size_t getArduinoLoopTaskStackSize(void);   // arduino-esp32 main.cpp
#endif

#define UPKEEP_CONFIG_FILE  "/upkeep"
#define UPKEEP_STAMP_FILE   "/advstamp"

// Same shape as AutoReply's and MqttControl's: the filesystem call differs per platform.
static File openRead(FILESYSTEM* fs, const char* filename) {
  #if defined(RP2040_PLATFORM)
    return fs->open(filename, "r");
  #else
    return fs->open(filename);
  #endif
}

static File openWrite(FILESYSTEM* fs, const char* filename) {
  #if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
    fs->remove(filename);
    return fs->open(filename, FILE_O_WRITE);
  #elif defined(RP2040_PLATFORM)
    return fs->open(filename, "w");
  #else
    return fs->open(filename, "w", true);
  #endif
}

void Fork::upkeepBegin() {
  upkeepConfigDefaults(&_upkeep);
  if (_mesh._fs->exists(UPKEEP_STAMP_FILE)) {
    File file = openRead(_mesh._fs, UPKEEP_STAMP_FILE);
    if (file) {
      if (file.read((uint8_t *)&_stamp_saved, 4) != 4) _stamp_saved = 0;
      file.close();
    }
  }
  if (!_mesh._fs->exists(UPKEEP_CONFIG_FILE)) return;
  File file = openRead(_mesh._fs, UPKEEP_CONFIG_FILE);
  if (!file) return;
  uint8_t buf[UPKEEP_CONFIG_BYTES];
  size_t len = file.read(buf, sizeof(buf));
  file.close();
  upkeepConfigDecode(buf, len, &_upkeep);
}

void Fork::upkeepSave() {
  uint8_t buf[UPKEEP_CONFIG_BYTES];
  size_t len = upkeepConfigEncode(&_upkeep, buf, sizeof(buf));
  File file = openWrite(_mesh._fs, UPKEEP_CONFIG_FILE);
  if (file) {
    file.write(buf, len);
    file.close();
  }
}

void Fork::loopUpkeep() {
  const uint32_t now = _mesh._ms->getMillis();

  if ((int32_t)(now - _cutoff_next) >= 0) {
    _cutoff_next = now + UPKEEP_CUTOFF_PERIOD_MS;
    _cutoff_mv = board.getBattMilliVolts();
    if (upkeepCutoffReading(&_cutoff, _upkeep.cutoff, _cutoff_mv, _upkeep.stop_mv, _upkeep.resume_mv)) {
      _cutoff_since = now;
      MESH_DEBUG_PRINTLN("upkeep: battery %u mV, forwarding %s", (uint32_t)_cutoff_mv,
                         _cutoff.cut ? "stopped" : "again");
    }
  }

  // The timer upstream sets after each flood advert, pushed back once each time it is set.
  if (_mesh.next_flood_advert != 0 && _mesh.next_flood_advert != _advert_spread_for) {
    _mesh.next_flood_advert += upkeepSpreadMs(_upkeep.spread_min, _mesh._prefs.flood_advert_interval,
                                              _mesh.getRNG()->nextInt(0, 0x7FFFFFFF));
    _advert_spread_for = _mesh.next_flood_advert;
  }

#ifndef WITH_MQTT_BRIDGE
  const uint32_t heard = radio_driver.getPacketsRecv() + radio_driver.getPacketsRecvErrors();
  if (!_watch_started) {
    upkeepWatchStart(&_watch, now, heard);
    _watch_started = true;
  }
  const uint8_t action = upkeepWatchStep(&_watch, now, heard, _upkeep.watchdog_min);
  if (action == UPKEEP_WATCH_RESET) {
    MESH_DEBUG_PRINTLN("upkeep: nothing heard for %u min, radio reset",
                       (uint32_t)((now - _watch.heard_ms) / 60000));
    radio_driver.resetAGC();
  } else if (action == UPKEEP_WATCH_RESTART) {
    MESH_DEBUG_PRINTLN("upkeep: nothing heard for %u min after a radio reset, restarting",
                       (uint32_t)((now - _watch.heard_ms) / 60000));
    board.reboot();
  }
#endif
}

mesh::Packet* Fork::stampAdvert(mesh::Packet* pkt) {
  if (pkt == NULL) return NULL;
  uint8_t* ts = &pkt->payload[PUB_KEY_SIZE];
  uint32_t clock;
  memcpy(&clock, ts, 4);
  const uint32_t stamp = upkeepAdvertStamp(clock, _stamp_saved, _stamp_last);
  _stamp_last = stamp;
  uint8_t* sig = ts + 4;
  uint8_t* app_data = sig + SIGNATURE_SIZE;
  int app_len = pkt->payload_len - PUB_KEY_SIZE - 4 - SIGNATURE_SIZE;
  bool tagged = false;
#ifdef FORK_MESH_CLOCK
  // The owner's mesh clock (helpers/MeshClockLogic.h): a set clock tells the owner's nodes.
  uint8_t cmd_key[PUB_KEY_SIZE];
  if (_upkeep.clock_mesh && meshClockOffers(stamp) && commandKey(cmd_key)) {
    uint8_t tagged_data[MAX_ADVERT_DATA_SIZE];
    size_t n = meshClockAddTag(app_data, app_len, meshClockTagOf(cmd_key, _mesh.self_id.pub_key, stamp),
                               tagged_data, sizeof(tagged_data));
    if (n > 0) {
      memcpy(app_data, tagged_data, n);
      app_len = (int)n;
      pkt->payload_len = PUB_KEY_SIZE + 4 + SIGNATURE_SIZE + n;
      tagged = true;
    }
  }
#endif
  if (stamp != clock || tagged) {
    // The signature covers key, timestamp and app data (Mesh::createAdvert): sign again.
    uint8_t message[PUB_KEY_SIZE + 4 + MAX_ADVERT_DATA_SIZE];
    memcpy(message, pkt->payload, PUB_KEY_SIZE);
    memcpy(&message[PUB_KEY_SIZE], &stamp, 4);
    memcpy(&message[PUB_KEY_SIZE + 4], app_data, app_len);
    memcpy(ts, &stamp, 4);
    _mesh.self_id.sign(sig, message, PUB_KEY_SIZE + 4 + app_len);
  }
  if (upkeepAdvertStampSave(stamp, _stamp_saved)) {
    _stamp_saved = stamp;
    File file = openWrite(_mesh._fs, UPKEEP_STAMP_FILE);
    if (file) {
      file.write((const uint8_t *)&_stamp_saved, 4);
      file.close();
    }
  }
  return pkt;
}

#ifdef FORK_MESH_CLOCK
bool Fork::commandKey(uint8_t key[PUB_KEY_SIZE]) {
  const char* hex = _mqtt_control.pubkey();
  return strlen(hex) == PUB_KEY_SIZE * 2 && mesh::Utils::fromHex(key, PUB_KEY_SIZE, hex);
}

uint16_t Fork::meshClockTagOf(const uint8_t* command_key, const uint8_t* node_key, uint32_t timestamp) {
  uint8_t msg[MESH_CLOCK_TAG_INPUT], hash[2];
  mesh::Utils::sha256(hash, sizeof(hash), msg, (int)meshClockTagInput(command_key, node_key, timestamp, msg));
  return (uint16_t)(hash[0] | (hash[1] << 8));
}

// An advert heard, its signature checked (Mesh::onAdvertRecv): one of the owner's nodes with a
// set clock gives this node its time. An Observer image keeps to its time server once it has one.
void Fork::onAdvert(const mesh::Identity& id, uint32_t timestamp, const uint8_t* app_data, size_t len) {
  if (!_upkeep.clock_mesh || len < 3 || (app_data[0] & ADV_FEAT1_MASK) == 0 || id.matches(_mesh.self_id)) return;
  const uint32_t clock = _mesh.getRTCClock()->getCurrentTime();
  const uint32_t take = meshClockTake(clock, timestamp, rtcBuildDayEpoch(__DATE__));
  if (take == 0 || (FORK_UPLINK && clock >= MESH_CLOCK_FLOOR)) return;
  uint8_t cmd_key[PUB_KEY_SIZE];
  if (!commandKey(cmd_key)) return;
  const size_t at = 1 + ((app_data[0] & ADV_LATLON_MASK) ? 8 : 0);
  if (at + 2 > len) return;
  const uint16_t tag = (uint16_t)(app_data[at] | (app_data[at + 1] << 8));
  if (tag != meshClockTagOf(cmd_key, id.pub_key, timestamp)) return;
  _mesh.getRTCClock()->setCurrentTime(take);
  _clock_taken++;
  memcpy(_clock_from, id.pub_key, sizeof(_clock_from));
  MESH_DEBUG_PRINTLN("upkeep: clock %u -> %u from the owner's %02X%02X%02X%02X", clock, take,
                     (uint32_t)id.pub_key[0], (uint32_t)id.pub_key[1], (uint32_t)id.pub_key[2], (uint32_t)id.pub_key[3]);
}
#endif

#ifdef FORK_RETX
// Every packet heard, before Mesh reads it: its airtime is the channel's load, and a copy of a
// flood this node holds to retransmit counts towards retx.dups (helpers/UpkeepLogic.h).
void Fork::onHeard(const mesh::Packet* pkt) {
  const uint32_t now = _mesh._ms->getMillis();
  const uint32_t window_ms = (uint32_t)_upkeep.retx_window * 1000UL;
  upkeepLoadAdd(&_load, now, window_ms, _mesh._radio->getEstAirtimeFor(pkt->getRawLength()));
  if (_upkeep.retx_dups == 0 || !pkt->isRouteFlood()) return;
  for (int i = 0; i < _mesh._mgr->getOutboundTotal(); i++) {
    mesh::Packet* held = _mesh._mgr->getOutboundByIdx(i);
    const uint8_t n = held->getPathHashCount(), sz = held->getPathHashSize();
    if (!held->isRouteFlood() || n == 0 || !_mesh.self_id.isHashMatch(&held->path[(n - 1) * sz], sz) ||
        held->getPayloadType() != pkt->getPayloadType() || held->payload_len != pkt->payload_len ||
        memcmp(held->payload, pkt->payload, pkt->payload_len) != 0) continue;
    uint8_t hash[MAX_HASH_SIZE];
    pkt->calculatePacketHash(hash);
    if (upkeepPendingCopy(&_pending, hash, _upkeep.retx_dups)) {
      _mesh._mgr->free(_mesh._mgr->removeOutboundByIdx(i));
      MESH_DEBUG_PRINTLN("upkeep: a flood heard %u times, not retransmitted", (uint32_t)_upkeep.retx_dups);
    }
    return;
  }
}

uint32_t Fork::stretchDelay(uint32_t delay_ms) {
  if (_upkeep.retx_stretch == 0) return delay_ms;
  const uint32_t load = upkeepLoadPermille(&_load, _mesh._ms->getMillis(), (uint32_t)_upkeep.retx_window * 1000UL);
  return upkeepStretchDelay(delay_ms, _upkeep.retx_stretch, load);
}
#endif

bool Fork::allowForward(const mesh::Packet* packet) {
  if (_cutoff.cut) return false;
#ifdef FORK_FILTER
  if (filterDropsForward(packet)) return false;
#endif
  if (packet->isRouteFlood() && packet->getPayloadType() == PAYLOAD_TYPE_ADVERT &&
      packet->payload_len >= UPKEEP_ADVERT_KEY_LEN) {
    return upkeepAdvertAllowed(&_adverts, packet->payload, _mesh._ms->getMillis() / 1000,
                               _upkeep.advert_limit);
  }
  return true;
}

bool Fork::handleUpkeepCommand(char* command, char* reply) {
  const uint32_t now = _mesh._ms->getMillis();
  uint32_t v;

  if (strcmp(command, "get stack") == 0) {
    // Commands run on the loop task, so the current task is the one measured.
#if defined(ESP_PLATFORM)
    upkeepStackAnswer(reply, 160, (uint32_t)uxTaskGetStackHighWaterMark(NULL),       // bytes on ESP-IDF
                      (uint32_t)getArduinoLoopTaskStackSize());
#elif defined(NRF52_PLATFORM)
    upkeepStackAnswer(reply, 160, (uint32_t)uxTaskGetStackHighWaterMark(NULL) * 4,   // words here
                      4096);   // the Adafruit core's LOOP_STACK_SZ, 256*4 words, fixed in main.cpp
#else
    upkeepStackAnswer(reply, 160, 0, 0);
#endif
    return true;
  }
  if (strcmp(command, "get cutoff") == 0) {
    int n = sprintf(reply, "> %s, stop %u mV, resume %u mV", _upkeep.cutoff ? "on" : "off",
                    _upkeep.stop_mv, _upkeep.resume_mv);
    if (_cutoff.cut) {
      n += sprintf(&reply[n], ", forwarding stopped %u min ago", (unsigned)((now - _cutoff_since) / 60000));
    }
    if (_cutoff_mv != 0) sprintf(&reply[n], ", battery %u mV", _cutoff_mv);
    else sprintf(&reply[n], ", no battery reading");
    return true;
  }
  if (strcmp(command, "get cutoff.stop") == 0 || strcmp(command, "get cutoff.resume") == 0) {
    sprintf(reply, "> %u", command[11] == 's' ? _upkeep.stop_mv : _upkeep.resume_mv);
    return true;
  }
  if (strcmp(command, "set cutoff on") == 0 || strcmp(command, "set cutoff off") == 0) {
    _upkeep.cutoff = command[12] == 'n';
    upkeepSave();
    _cutoff_next = now;
    strcpy(reply, "OK");
    return true;
  }
  if (memcmp(command, "set cutoff.stop ", 16) == 0 || memcmp(command, "set cutoff.resume ", 18) == 0) {
    const bool stop = command[11] == 's';
    if (!upkeepParseNumber(&command[stop ? 16 : 18], UPKEEP_MV_MIN, UPKEEP_MV_MAX, &v) ||
        !upkeepThresholdsOk(stop ? v : _upkeep.stop_mv, stop ? _upkeep.resume_mv : v)) {
      sprintf(reply, "Err - use: set cutoff.%s <%d-%d>, mV, stop below resume", stop ? "stop" : "resume",
              UPKEEP_MV_MIN, UPKEEP_MV_MAX);
      return true;
    }
    if (stop) _upkeep.stop_mv = (uint16_t)v;
    else _upkeep.resume_mv = (uint16_t)v;
    upkeepSave();
    _cutoff_next = now;
    strcpy(reply, "OK");
    return true;
  }
  if (memcmp(command, "set cutoff", 10) == 0) {
    strcpy(reply, "Err - use: set cutoff on|off, set cutoff.stop <mV>, set cutoff.resume <mV>");
    return true;
  }

#ifndef WITH_MQTT_BRIDGE
  if (strcmp(command, "get watchdog") == 0) {
    if (_upkeep.watchdog_min == 0) {
      sprintf(reply, "> off, %u radio resets", _watch.resets);
    } else {
      sprintf(reply, "> %u min at least, limit now %u min, nothing heard for %u min, %u radio resets",
              _upkeep.watchdog_min, (unsigned)(upkeepWatchLimit(&_watch, _upkeep.watchdog_min) / 60000),
              (unsigned)((now - _watch.heard_ms) / 60000), _watch.resets);
    }
    return true;
  }
  if (memcmp(command, "set watchdog", 12) == 0) {
    if (command[12] != ' ' || !upkeepParseNumber(&command[13], 0, UPKEEP_WATCH_MIN_MAX, &v)) {
      sprintf(reply, "Err - use: set watchdog <0-%d>, minutes at least, 0 = off", UPKEEP_WATCH_MIN_MAX);
      return true;
    }
    _upkeep.watchdog_min = (uint16_t)v;
    upkeepSave();
    strcpy(reply, "OK");
    return true;
  }
#endif

#ifdef FORK_MESH_CLOCK
  if (strcmp(command, "get clock.mesh") == 0) {
    int n = sprintf(reply, "> %s, %u times", _upkeep.clock_mesh ? "on" : "off", (unsigned)_clock_taken);
    if (_clock_taken) sprintf(&reply[n], ", last from %02X%02X%02X%02X", _clock_from[0], _clock_from[1],
                              _clock_from[2], _clock_from[3]);
    return true;
  }
  if (strcmp(command, "set clock.mesh on") == 0 || strcmp(command, "set clock.mesh off") == 0) {
    _upkeep.clock_mesh = command[16] == 'n';
    upkeepSave();
    strcpy(reply, "OK");
    return true;
  }
  if (memcmp(command, "set clock.mesh", 14) == 0) {
    strcpy(reply, "Err - use: set clock.mesh on|off");
    return true;
  }
#endif
#ifdef FORK_RETX
  if (strcmp(command, "get retx") == 0) {
    sprintf(reply, "> dups %u, stretch %u.%u, window %u s, channel %u per mille busy, %u dropped",
            _upkeep.retx_dups, _upkeep.retx_stretch / 10, _upkeep.retx_stretch % 10, _upkeep.retx_window,
            (unsigned)upkeepLoadPermille(&_load, now, (uint32_t)_upkeep.retx_window * 1000UL),
            (unsigned)_pending.dropped);
    return true;
  }
  if (strcmp(command, "get retx.dups") == 0 || strcmp(command, "get retx.stretch") == 0 ||
      strcmp(command, "get retx.window") == 0) {
    sprintf(reply, "> %u", command[9] == 'd' ? _upkeep.retx_dups : command[9] == 's' ? _upkeep.retx_stretch
                                                                                  : _upkeep.retx_window);
    return true;
  }
  if (memcmp(command, "set retx.dups ", 14) == 0) {
    if (!upkeepParseNumber(&command[14], 0, UPKEEP_RETX_DUPS_MAX, &v)) {
      sprintf(reply, "Err - use: set retx.dups <0-%d>, copies heard, 0 = off", UPKEEP_RETX_DUPS_MAX);
      return true;
    }
    _upkeep.retx_dups = (uint8_t)v;
    upkeepSave();
    strcpy(reply, "OK");
    return true;
  }
  if (memcmp(command, "set retx.stretch ", 17) == 0) {
    if (!upkeepParseNumber(&command[17], 0, UPKEEP_RETX_STRETCH_MAX, &v)) {
      sprintf(reply, "Err - use: set retx.stretch <0-%d>, tenths, 0 = off", UPKEEP_RETX_STRETCH_MAX);
      return true;
    }
    _upkeep.retx_stretch = (uint8_t)v;
    upkeepSave();
    strcpy(reply, "OK");
    return true;
  }
  if (memcmp(command, "set retx.window ", 16) == 0) {
    if (!upkeepParseNumber(&command[16], UPKEEP_RETX_WINDOW_MIN, UPKEEP_RETX_WINDOW_MAX, &v)) {
      sprintf(reply, "Err - use: set retx.window <%d-%d>, seconds", UPKEEP_RETX_WINDOW_MIN, UPKEEP_RETX_WINDOW_MAX);
      return true;
    }
    _upkeep.retx_window = (uint16_t)v;
    upkeepSave();
    strcpy(reply, "OK");
    return true;
  }
#endif
  if (strcmp(command, "get advert.spread") == 0) {
    sprintf(reply, "> %u", _upkeep.spread_min);
    return true;
  }
  if (memcmp(command, "set advert.spread", 17) == 0) {
    if (command[17] != ' ' || !upkeepParseNumber(&command[18], 0, UPKEEP_SPREAD_MAX, &v)) {
      sprintf(reply, "Err - use: set advert.spread <0-%d>, minutes", UPKEEP_SPREAD_MAX);
      return true;
    }
    _upkeep.spread_min = (uint16_t)v;
    upkeepSave();
    strcpy(reply, "OK");
    return true;
  }
  if (strcmp(command, "get advert.limit") == 0) {
    if (_upkeep.advert_limit == 0) strcpy(reply, "> off");
    else sprintf(reply, "> %u per sender in 12 h, %u dropped", _upkeep.advert_limit, (unsigned)_adverts.dropped);
    return true;
  }
  if (memcmp(command, "set advert.limit", 16) == 0) {
    if (command[16] != ' ' || !upkeepParseNumber(&command[17], 0, 255, &v)) {
      strcpy(reply, "Err - use: set advert.limit <0-255>, flood adverts per sender in 12 h, 0 = off");
      return true;
    }
    _upkeep.advert_limit = (uint8_t)v;
    upkeepSave();
    strcpy(reply, "OK");
    return true;
  }
  return false;
}

#endif
