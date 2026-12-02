// Auto-scope (docs/auto_scope.md, helpers/AutoScope.h): the repeater declares the domain its
// companions should use, answers a companion's zero-hop request, sends the same answer unasked as
// a beacon, puts the domain's fingerprint in its advert and reports neighbours that declare
// another. The declaration and the beacon interval are /autoscope.
#include "MyMesh.h"

#ifdef WITH_AUTO_SCOPE

#define AUTOSCOPE_REPLY_ROOM  150   // the reply buffer, as CommonCLI's

// Same shape as the other features': the filesystem call differs per platform.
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

void Fork::autoScopeBegin() {
  _as_name[0] = 0;
  if (!_mesh._fs->exists(AUTOSCOPE_FILENAME)) return;
  File file = openRead(_mesh._fs, AUTOSCOPE_FILENAME);
  if (!file) return;
  uint8_t buf[AUTOSCOPE_FILE_MAX + 1];   // one more, so an over-long file is refused
  int len = file.read(buf, sizeof(buf));
  file.close();
  AutoScope::decodeFile(buf, len, _as_name, &_as_beacon_mins);   // a bad file leaves no declaration
}

// the declaration while it is in effect: looked up afresh, so a later denyf, remove or load counts
const RegionEntry* Fork::autoScopeDeclared() {
  return _as_name[0] ? AutoScope::effective(_mesh.region_map.findByName(_as_name)) : NULL;
}

uint16_t Fork::autoScopeFingerprint(const RegionEntry* r) {
  TransportKey key;
  if (r == NULL || _mesh.region_map.getTransportKeysFor(*r, &key, 1) < 1) return 0;   // 0: no FEAT2
  return AutoScope::fingerprint(key.key);
}

uint16_t Fork::advertFeat2() {
  return autoScopeFingerprint(autoScopeDeclared());
}

// our declaration as a reply: to a request (its tag) or as the beacon (tag 0). Zero-hop, after a
// widened random delay as for DISCOVER_RESP, so neighbours' replies rarely collide.
bool Fork::autoScopeReply(uint32_t tag) {
  const RegionEntry* decl = autoScopeDeclared();
  if (decl == NULL) return false;
  uint8_t data[AUTOSCOPE_RESP_MAX];
  int len = AutoScope::buildReply(tag, _mesh.self_id.pub_key, autoScopeFingerprint(decl), decl->name,
                                  data, sizeof(data));
  mesh::Packet* resp = len > 0 ? _mesh.createControlData(data, len) : NULL;
  if (resp == NULL) return false;
  _mesh.sendZeroHop(resp, _mesh.getRetransmitDelay(resp) * 4);
  return true;
}

bool Fork::onAutoScope(mesh::Packet* pkt) {
  if (pkt->payload_len < 1) return false;
  uint8_t type = pkt->payload[0] & 0xF0;
  if (type == AUTOSCOPE_CTL_REQ) {   // whatever its transport codes
    uint32_t tag;
    if (AutoScope::parseRequest(pkt->payload, pkt->payload_len, &tag)
        && AutoScope::shouldAnswer(autoScopeDeclared(), _mesh._prefs.disable_fwd, _as_answers,
                                   _mesh.getRTCClock()->getCurrentTime())) {
      autoScopeReply(tag);
    }
    return true;
  }
  if (type == AUTOSCOPE_CTL_RESP) {   // any neighbour's reply or beacon, whoever asked
    AutoScopeReply reply;
    if (AutoScope::parseReply(pkt->payload, pkt->payload_len, reply)) {
      _as_heard.put(reply, pkt->_snr, _mesh.getRTCClock()->getCurrentTime());
      if (reply.fp != 0 && reply.fp == advertFeat2() && _as_heard_same < 255) _as_heard_same++;
    }
    return true;
  }
  return false;
}

// the beacon: once per interval at a random point of its second half, skipped when
// AUTOSCOPE_BEACON_SUPPRESS neighbours already sent our domain in it; silent without a
// declaration in effect or with forwarding off
void Fork::autoScopeLoop() {
  if (_as_beacon_mins == 0 || _as_name[0] == 0) {
    _as_interval_end = _as_fire = 0;
    return;
  }
  if (_as_fire && _mesh.millisHasNowPassed(_as_fire)) {
    _as_fire = 0;
    if (!AutoScope::beaconSuppressed(_as_heard_same) && !_mesh._prefs.disable_fwd) autoScopeReply(0);
  }
  if (_as_interval_end == 0 || _mesh.millisHasNowPassed(_as_interval_end)) {
    uint32_t rnd;
    _mesh.getRNG()->random((uint8_t*) &rnd, sizeof(rnd));
    _as_fire = _mesh.futureMillis(AutoScope::beaconAtMillis(_as_beacon_mins, rnd));
    _as_interval_end = _mesh.futureMillis((uint32_t) _as_beacon_mins * 60000UL);
    _as_heard_same = 0;
  }
}

bool Fork::autoScopeSave(const char* name, uint16_t mins) {
  if (*name == 0) {
    if (_mesh._fs->exists(AUTOSCOPE_FILENAME)) _mesh._fs->remove(AUTOSCOPE_FILENAME);
    _as_name[0] = 0;
    _as_beacon_mins = AUTOSCOPE_BEACON_MINS;
    return true;
  }
  uint8_t buf[AUTOSCOPE_FILE_MAX];
  int len = AutoScope::encodeFile(name, mins, buf, sizeof(buf));
  if (len == 0) return false;
  File file = openWrite(_mesh._fs, AUTOSCOPE_FILENAME);
  if (!file) return false;
  bool ok = file.write(buf, len) == (size_t) len;
  file.close();
  if (ok) {
    AutoScope::decodeFile(buf, len, _as_name, &_as_beacon_mins);
    _as_interval_end = _as_fire = 0;   // a new declaration or interval starts a new interval
  }
  return ok;
}

// 'region client-default [<name>|<null>|<check>]' and 'region beacon [<minutes>]', before the
// common CLI's own region verbs
bool Fork::handleAutoScopeCommand(char* command, char* reply) {
  if (memcmp(command, "region ", 7) != 0) return false;
  const char* sub = command + 7;
  if (memcmp(sub, "client-default", 14) == 0 && (sub[14] == 0 || sub[14] == ' ')) {
    const char* arg = sub[14] ? sub + 15 : "";
    if (*arg == 0) {
      if (_as_name[0] == 0) {
        strcpy(reply, " client-default is <null>");
      } else {
        AutoScopeStatus st = AutoScope::validateDeclaration(_mesh.region_map.findByName(_as_name), _as_name);
        if (st == AUTOSCOPE_OK) sprintf(reply, " client-default is %s", _as_name);
        else sprintf(reply, " client-default is %s (inactive: %s)", _as_name, AutoScope::statusText(st));
      }
      int len = strlen(reply);   // then any neighbours that declare otherwise
      if (len + 2 < AUTOSCOPE_REPLY_ROOM
          && AutoScope::formatMismatch(_as_heard, advertFeat2(), &reply[len + 2], AUTOSCOPE_REPLY_ROOM - len - 2,
                                    _mesh.getRTCClock()->getCurrentTime(), AUTOSCOPE_MISMATCH_SECS) > 0) {
        reply[len] = ';';
        reply[len + 1] = ' ';
      }
    } else if (strcmp(arg, AUTOSCOPE_CHECK_WORD) == 0) {
      uint8_t data[AUTOSCOPE_REQ_LEN];
      uint32_t tag;
      _mesh.getRNG()->random((uint8_t*) &tag, 4);
      mesh::Packet* pkt = NULL;
      if (_as_checks.allow(_mesh.getRTCClock()->getCurrentTime())) {
        int len = AutoScope::buildRequest(tag, data, sizeof(data));
        pkt = len > 0 ? _mesh.createControlData(data, len) : NULL;
      }
      if (pkt) _mesh.sendZeroHop(pkt);
      strcpy(reply, pkt ? "OK - check sent, see 'region client-default'" : "Err - one check per 2 minutes");
    } else if (strcmp(arg, "<null>") == 0) {
      strcpy(reply, autoScopeSave("", 0) ? " client-default is now <null>" : "Err - save failed");
    } else {
      AutoScopeStatus st = AutoScope::validateDeclaration(_mesh.region_map.findByName(arg), arg);   // exact name
      if (st != AUTOSCOPE_OK) {
        sprintf(reply, "Err - %s", AutoScope::statusText(st));
      } else if (!autoScopeSave(AutoScope::bareName(arg), _as_beacon_mins)) {
        strcpy(reply, "Err - save failed");
      } else {
        sprintf(reply, " client-default is now %s", AutoScope::bareName(arg));
        int room = AutoScope::advertNameRoom(_mesh._prefs.advert_loc_policy != ADVERT_LOC_NONE, true);
        if ((int) strlen(_mesh._prefs.node_name) > room) {   // the fingerprint takes 2 of the advert's bytes
          sprintf(&reply[strlen(reply)], " (warn: advert name cut to %d bytes)", room);
        }
      }
    }
    return true;
  }
  if (memcmp(sub, "beacon", 6) == 0 && (sub[6] == 0 || sub[6] == ' ')) {
    const char* arg = sub[6] ? sub + 7 : "";
    const char* p = arg;
    while (*p >= '0' && *p <= '9') p++;
    long mins = *arg && *p == 0 && p - arg <= 4 ? atol(arg) : -1;
    if (*arg && !AutoScope::validBeaconMins(mins)) {
      strcpy(reply, "Err - 0 (off) or 5-1440 minutes");
    } else if (*arg && (_as_name[0] == 0 || !autoScopeSave(_as_name, (uint16_t) mins))) {
      strcpy(reply, "Err - set 'region client-default' first");
    } else {
      sprintf(reply, " beacon every %u min (0: off)", (unsigned) _as_beacon_mins);
    }
    return true;
  }
  return false;
}

#endif
