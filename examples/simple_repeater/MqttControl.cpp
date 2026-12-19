#ifdef WITH_MQTT_COMMAND

#include "MqttControl.h"
#include <helpers/OtaAutoLogic.h>

#include <helpers/TxtDataHelpers.h>
#include <helpers/StagedFileArduino.h>

#define MQTTCTRL_CONFIG_FILE  "/mqttcontrol"

// The plane's topics are all under mcc/ and keyed by the node (docs/mqtt-control.md, "Topics").

// Same shape as AutoReply's: the filesystem call differs per platform, and each
// feature keeps its own copy rather than adding a shared header upstream edits.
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

// The node's own MQTT-originated commands run with the RTC time rather than 0.
// Zero is not a clock, it is a privilege signal: 'set prv.key', 'erase' and
// replacing 'cmd.pubkey' are gated on it, and serial and the web CLI both rely
// on physical or password authentication as their boundary. A remote caller has
// neither, so it must never present itself as local. The deny list in
// MqttControlLogic.h is the independent second guard on the same door.
MqttControl::MqttControl()
  : _fs(NULL), _enabled(false), _counter(0), _loaded_from(STAGED_NONE), _slot(0), _key_via(MQTTCTRL_KEY_VIA_USB),
    _alive_minutes(0), _boot(0), _mcc3_ready(false),
    _commands(MQTTCTRL_CMD_MAX, MQTTCTRL_CMD_WINDOW_SECS),
    _transmits(MQTTCTRL_TRIGGER_MAX, MQTTCTRL_TRIGGER_WINDOW),
    _mesh_mode(MQTTCTRL_MESH_AUTO), _relay_mode(MQTTCTRL_RELAY_ANY), _relay_guest(MQTTCTRL_RELAY_GUEST_DEFAULT),
    _announce_low(MQTTCTRL_ANNOUNCE_LOW_DEFAULT), _announce_critical(MQTTCTRL_ANNOUNCE_CRITICAL_DEFAULT)
{
  _pubkey[0] = 0;
  _ota_legacy[0] = 0;
  _ota_legacy[1] = OTA_AUTO_CHECK_HOURS_DEFAULT;
  _mcc3_key_for[0] = 0;
  memset(_node_key, 0, sizeof(_node_key));
  _rekey[0] = 0;
  _rekey_since = 0;
  _rekey_offered = false;
  _rekey_key_for[0] = 0;
  _rekey_done = false;
  memset(&_rekey_mcc3, 0, sizeof(_rekey_mcc3));
#ifdef WITH_MQTT_BRIDGE
  mqttCtrlQueueReset(&_queue);
#endif
}

void MqttControl::begin(FILESYSTEM* fs) {
  _fs = fs;
  load();
#ifndef NO_FORK_AT
  loadAt();
#endif
  // Alive messages and announces are ordered by (boot, sequence), so the boot counter moves
  // before any can go out; one from an earlier boot then reads as older whatever its
  // sequence. An announce's nonce is the pair, so it must never come twice.
  _boot++;
  save();
}

void MqttControl::saveTransmitBudgets(const MqttCtrlRelayBudget* relay, const Mcc3Guests* guests,
                                      SlidingBudget* const* replies, uint8_t reply_count) {
  static uint8_t buf[TRANSMIT_BUDGET_MAX];   // static: off the stack of a nRF52 loop
  const size_t len = transmitBudgetEncode(_commands, _transmits, _mesh_answers, relay, guests,
                                          replies, reply_count, buf, sizeof(buf));
  if (len == 0) return;
  File file = openWrite(_fs, TRANSMIT_BUDGET_FILE);
  if (file) {
    file.write(buf, len);
    file.close();
  }
}

bool MqttControl::loadTransmitBudgets(MqttCtrlRelayBudget* relay, Mcc3Guests* guests,
                                      SlidingBudget* const* replies, uint8_t reply_count) {
  if (_fs == NULL || !_fs->exists(TRANSMIT_BUDGET_FILE)) return false;
  static uint8_t buf[TRANSMIT_BUDGET_MAX];
  size_t len = 0;
  File file = openRead(_fs, TRANSMIT_BUDGET_FILE);
  if (file) {
    len = file.read(buf, sizeof(buf));
    file.close();
  }
  // Once: a later start that no command caused (a power cut) begins afresh, as before.
  _fs->remove(TRANSMIT_BUDGET_FILE);
  return len > 0 && transmitBudgetDecode(buf, len, &_commands, &_transmits, &_mesh_answers,
                                         relay, guests, replies, reply_count);
}

void MqttControl::load() {
  // Staged (L23-1): the newest whole copy of /mqttcontrol, its .tmp or its .bak.
  uint8_t buf[MQTTCTRL_CONFIG_LEN];
  size_t len = stagedLoad(_fs, MQTTCTRL_CONFIG_FILE, buf, sizeof(buf), &_loaded_from);
  if (len == 0) return;

  // The byte layout, every version of it, is mqttCtrlConfigDecode's (MqttControlLogic.h).
  MqttCtrlStoredConfig c;
  toStored(&c);
  if (!mqttCtrlConfigDecode(buf, len, MQTTCTRL_SLOTS, &c)) return;
  _enabled = c.enabled;
  _counter = c.counter;
  _slot = c.slot;
  memcpy(_pubkey, c.pubkey, sizeof(_pubkey));
  memcpy(_ota_legacy, c.ota_legacy, sizeof(_ota_legacy));
  _mesh_mode = c.mesh_mode;
  _key_via = c.key_via;
  _alive_minutes = c.alive_minutes;
  _boot = c.boot;
  _relay_mode = c.relay_mode;
  _relay_guest = c.relay_guest;
  _announce_low = c.announce_low;
  _announce_critical = c.announce_critical;
  // One save older than the last: a command accepted in the lost save must not run again.
  if (_loaded_from == STAGED_BACKUP) _counter = stagedRestoredCounter(_counter);
}

#ifndef NO_FORK_AT
#define AT_FILE "/at"

void MqttControl::loadAt() {
  atReset(&_at);
  uint8_t buf[AT_FILE_MAX];   // boot only, from setup: the stack is not deep there
  const size_t len = stagedLoad(_fs, AT_FILE, buf, sizeof(buf));
  if (len > 0) atDecode(buf, len, &_at);
}

void MqttControl::saveAt() {
  static uint8_t buf[AT_FILE_MAX];   // static: saved inside the receive path (L23-5)
  if (_at.count == 0) {
    stagedErase(_fs, AT_FILE);
    return;
  }
  const size_t len = atEncode(&_at, buf, sizeof(buf));
  if (len > 0) stagedSave(_fs, AT_FILE, buf, len);
}

bool MqttControl::loopAt(uint32_t now, bool clock_never_set, MqttCommandRunner* runner) {
  if (_at.count == 0) return false;
  AtDue due = AT_WAIT;
  const int i = atNextDue(&_at, now, millis(), !mqttCtrlClockUnset(now, clock_never_set), &due);
  if (i < 0) return false;
  // Runs once: removed, and the removal written, before it runs. A cut after this line loses the
  // command rather than running it twice, as the counter is saved before any command runs.
  static AtEntry e;
  e = _at.held[i];
  atRemoveAt(&_at, (uint8_t)i);
  saveAt();
  if (due == AT_DROP) {
    atRecord(&_at, e.id, now, "dropped: over 1 h late after a restart");
    return false;
  }
  static char reply[MQTTCTRL_MAX_REPLY];
  reply[0] = 0;
  // Judged again: a later image may deny what an earlier one held.
  if (atInnerRefused(e.command, e.len) || !mqttCtrlCommandAllowed(e.command, e.len, FORK_AUTO_REPLY)) {
    strcpy(reply, "Err - refused when it was due");
  } else if (runner != NULL) {
    runner->runCommand(mqttCtrlSenderStamp(now), e.command, reply);
  }
  atRecord(&_at, e.id, now, reply[0] ? reply : "OK");
  return true;
}
#endif

void MqttControl::toStored(MqttCtrlStoredConfig* c) const {
  c->enabled = _enabled;
  c->counter = _counter;
  c->slot = _slot;
  memcpy(c->pubkey, _pubkey, sizeof(c->pubkey));
  memcpy(c->ota_legacy, _ota_legacy, sizeof(c->ota_legacy));
  c->mesh_mode = _mesh_mode;
  c->key_via = _key_via;
  c->alive_minutes = _alive_minutes;
  c->boot = _boot;
  c->relay_mode = _relay_mode;
  c->relay_guest = _relay_guest;
  c->announce_low = _announce_low;
  c->announce_critical = _announce_critical;
}

void MqttControl::save() {
  // Static, off the stack (L23-5): the counter is saved inside the mesh receive path, before
  // the command runs, and the nRF52 loop task has 4096 bytes. Loop task only.
  static MqttCtrlStoredConfig c;
  toStored(&c);
  static uint8_t buf[MQTTCTRL_CONFIG_LEN];
  size_t len = mqttCtrlConfigEncode(&c, buf, sizeof(buf));
  stagedSave(_fs, MQTTCTRL_CONFIG_FILE, buf, len);
}

#ifdef WITH_MQTT_BRIDGE

void MqttControl::stage(const char* topic, const uint8_t* payload, size_t len) {
  // Runs on the client's esp-mqtt event task, which has a fraction of the stack the
  // bridge task has and none of the loop task's right to touch flash. Copy, queue,
  // and get out; MQTTBridge.cpp:1630-1636 says the same about publishing. A full
  // queue drops the newer and counts it, and a guest's forward leaves the last place free.
  if (!_enabled) return;
  const bool guest = mcc3PayloadKind((const char *)payload, len) == MCC3_KIND_GUEST_FWD;
  mqttCtrlQueuePush(&_queue, topic, payload, len, guest ? 1 : 0);
}

MqttCtrlResult MqttControl::drain(const mesh::Identity& owner, uint32_t now,
                                  MqttCommandRunner* runner, char* reply, size_t reply_size,
                                  MqttCtrlOutcome* out) {
  if (reply != NULL && reply_size > 0) reply[0] = 0;
  if (out != NULL) {
    out->authentic = false; out->mcc3 = false; out->counter = 0; out->command[0] = 0;
  }
  const MqttCtrlStaged* staged = mqttCtrlQueueFront(&_queue);
  if (staged == NULL) return MQTTCTRL_OK;

  MqttCtrlResult result = MQTTCTRL_OK;
  MqttCtrlEnvelope env;
  Mcc3Command mcc3;

  do {
    if (mcc3IsCommandTopic(staged->topic)) {
      // mcc3: the AEAD under K_cmd, then the owner's signature inside it; the topic is
      // this node's own, the only mcc/ topic it subscribes to.
      if (!_mcc3_ready) { result = MQTTCTRL_ERR_NO_OWNER_KEY; break; }
      result = mcc3OpenCommand(&_mcc3, _node_key, staged->payload, staged->payload_len,
                               [](void* ctx, const uint8_t sig[MCC3_SIG_LEN], const uint8_t* msg, size_t len) {
                                 return ((const mesh::Identity*)ctx)->verify(sig, msg, (int)len);
                               }, (void*)&owner, &mcc3);
      // Not the key's: a key that waits (`rekey`) is tried, and takes over if it signed this.
      const Mcc3Keys* waiting = result != MQTTCTRL_OK ? rekeyKeys(millis()) : NULL;
      mesh::Identity next;
      if (waiting != NULL && mesh::Utils::fromHex(next.pub_key, PUB_KEY_SIZE, _rekey)) {
        MqttCtrlResult again = mcc3OpenCommand(waiting, _node_key, staged->payload, staged->payload_len,
                                 [](void* ctx, const uint8_t sig[MCC3_SIG_LEN], const uint8_t* msg, size_t len) {
                                   return ((const mesh::Identity*)ctx)->verify(sig, msg, (int)len);
                                 }, (void*)&next, &mcc3);
        if (again == MQTTCTRL_OK) {
          rekeyTakeOver();
          result = MQTTCTRL_OK;
        }
      }
      if (result != MQTTCTRL_OK) break;
      memset(&env, 0, sizeof(env));
      env.counter = mcc3.counter;
      env.expiry = mcc3.expiry;
      env.command = mcc3.command;
      env.command_len = mcc3.command_len;
      if (out != NULL) {
        out->mcc3 = true;
        memcpy(out->rid, mcc3.rid, MCC3_RID_LEN);
      }
    } else {
      // Nothing else is subscribed to; whatever a broker delivers here anyway is no command.
      result = MQTTCTRL_ERR_BAD_VERSION;
      break;
    }
    result = execute(env, false, now, false, runner, reply, out);
  } while (false);

  mqttCtrlQueuePop(&_queue);
  return result;
}

MqttCtrlResult MqttControl::takeForward(Mcc3Forward* out) {
  const MqttCtrlStaged* staged = mqttCtrlQueueFront(&_queue);
  MqttCtrlResult result = mcc3OpenForward(mcc3Keys(), staged->payload, staged->payload_len, out);
  mqttCtrlQueuePop(&_queue);
  return result;
}

MqttCtrlResult MqttControl::takeGuestForward(const mesh::LocalIdentity& self, Mcc3Forward* out,
                                             uint8_t guest_key[PUB_KEY_SIZE], uint8_t key[MCC3_KEY_LEN]) {
  const MqttCtrlStaged* staged = mqttCtrlQueueFront(&_queue);
  MqttCtrlResult result = MQTTCTRL_ERR_BAD_FIELDS;
  if (mcc3GuestForwardKey(staged->payload, staged->payload_len, guest_key)) {
    uint8_t shared[PUB_KEY_SIZE];
    char self_hex[PUB_KEY_SIZE * 2 + 1];
    self.calcSharedSecret(shared, guest_key);
    mesh::Utils::toHex(self_hex, self.pub_key, PUB_KEY_SIZE);
    mcc3DeriveGuestKey(shared, self_hex, key);
    memset(shared, 0, sizeof(shared));
    result = mcc3OpenGuestForward(key, staged->payload, staged->payload_len, out);
  }
  mqttCtrlQueuePop(&_queue);
  return result;
}
#endif

// Everything after the key has vouched for a command, on either road.
MqttCtrlResult MqttControl::execute(const MqttCtrlEnvelope& env, bool mesh,
                                    uint32_t now, bool clock_never_set,
                                    MqttCommandRunner* runner, char* reply,
                                    MqttCtrlOutcome* out) {
  // Past this line the sender held the command key, so the outcome is safe to
  // publish however it turns out -- and the counter and command it signed are
  // what let the requester tell which question the answer belongs to.
  if (out != NULL) {
    out->authentic = true;
    out->counter = env.counter;
    size_t n = env.command_len < MQTTCTRL_MAX_COMMAND ? env.command_len : MQTTCTRL_MAX_COMMAND;
    memcpy(out->command, env.command, n);
    out->command[n] = 0;
  }

  MqttCtrlResult result = mesh ? mqttCtrlAuthoriseMesh(&env, _counter, now, FORK_AUTO_REPLY, FORK_UPLINK,
                                                       clock_never_set)
                               : mqttCtrlAuthorise(&env, _counter, now, FORK_AUTO_REPLY);
  if (result != MQTTCTRL_OK) return result;

  // The limiters are stateful and spend budget when asked, so they come after
  // every stateless check: otherwise anyone could drain the budget with garbage
  // that was going to be refused anyway.
  bool transmit = mqttCtrlIsTransmitCommand(env.command, env.command_len);

  // One limiter is asked, never both: a limiter spends when asked, and the two
  // budgets are disjoint. A transmit costs a transmit; a parameter change costs a
  // command.
  const bool general_ok = mqttCtrlSpendsCommandBudget(transmit) ? _commands.allow(now) : true;
  const bool transmit_ok = mqttCtrlSpendsTransmitBudget(transmit) ? _transmits.allow(now) : true;
  result = mqttCtrlRateResult(transmit, general_ok, transmit_ok);
  if (result != MQTTCTRL_OK) return result;
  const bool advert = mqttCtrlIsAdvert(env.command, env.command_len);
  if (advert) {
    const uint32_t wait = mqttCtrlAdvertWait(_advert_sent, _advert_ms, millis());
    if (wait != 0) {
      sprintf(reply, "Err - one remote advert per 30 minutes: the next in %u min",
              (unsigned)((wait + 59999) / 60000));
      return MQTTCTRL_ERR_RATE_LIMITED;
    }
  }

  // Persisted before the command runs, never after. A counter written afterwards
  // is reopened by whatever crashes mid-command, and a silently repeated
  // 'trigger test' spends airtime nobody asked for. The cost is that a crashed
  // command is not retried, which is the right way round.
  _counter = env.counter;
  save();

  char command[MQTTCTRL_MAX_COMMAND + 1];
  memcpy(command, env.command, env.command_len);
  command[env.command_len] = 0;
#ifndef NO_FORK_AT
  // `at` never reaches the console: it holds, lists or cancels here (AtLogic.h). Its inner
  // command was judged by the allow and deny rules in the authorise step above.
  uint32_t at_number = 0;
  size_t at_inner = 0;
  switch (atParse(command, env.command_len, &at_number, &at_inner)) {
    case AT_LIST:
      atDescribe(&_at, reply, MQTTCTRL_MAX_REPLY);
      return MQTTCTRL_OK;
    case AT_CANCEL:
      if (atCancel(&_at, at_number)) {
        saveAt();
        sprintf(reply, "OK - %lu cancelled", (unsigned long)at_number);
      } else {
        strcpy(reply, "Err - at: nothing held with that counter");
      }
      return MQTTCTRL_OK;
    case AT_HOLD: {
      const size_t inner_len = env.command_len - at_inner;
      const AtHoldCheck check = atCheckHold(&_at, now, !mqttCtrlClockUnset(now, clock_never_set),
                                            at_number, inner_len);
      if (check != AT_HOLD_OK) {
        strcpy(reply, atHoldCheckText(check));
        return MQTTCTRL_OK;
      }
      atAdd(&_at, env.counter, at_number, now, millis(), command + at_inner, inner_len);
      saveAt();
      sprintf(reply, "OK - held as %lu, runs at %lu", (unsigned long)env.counter, (unsigned long)at_number);
      return MQTTCTRL_OK;
    }
    default:
      break;
  }
#endif
  // `rekey` never reaches the console: only a command the key in use signed gets here.
  if (mqttCtrlIsRekey(command, env.command_len)) {
    char hex[PUB_KEY_SIZE * 2 + 1];
    if (!mqttCtrlRekeyParse(command, env.command_len, hex)) {
      strcpy(reply, "Err - use: rekey <the new PUBLIC key, 43 base64url characters>");
    } else if (strcasecmp(hex, _pubkey) == 0) {
      strcpy(reply, "Err - that is the key in use");
    } else {
      strcpy(_rekey, hex);
      _rekey_since = millis();
      _rekey_offered = true;
      _rekey_key_for[0] = 0;
      strcpy(reply, "OK - the new key waits 60 min: send a command signed by it");
    }
    return MQTTCTRL_OK;
  }
  if (advert) {
    _advert_sent = true;
    _advert_ms = millis();
  }
  if (runner != NULL) {
    runner->runCommand(mqttCtrlSenderStamp(now), command, reply);
  }
  return MQTTCTRL_OK;
}

void MqttControl::rekeyTakeOver() {
  strcpy(_pubkey, _rekey);
  _key_via = MQTTCTRL_KEY_VIA_REKEY;
  _mcc3 = _rekey_mcc3;
  strcpy(_mcc3_key_for, _rekey);
  _mcc3_ready = true;
  _rekey[0] = 0;
  _rekey_key_for[0] = 0;
  _rekey_offered = false;
  memset(&_rekey_mcc3, 0, sizeof(_rekey_mcc3));
  _rekey_done = true;
  save();
}

MqttCtrlResult MqttControl::meshCommand(const Mcc3Command& cmd, uint32_t now, bool clock_never_set,
                                        bool open, MqttCommandRunner* runner, char* reply,
                                        bool* answer) {
  reply[0] = 0;
  *answer = false;
  if (_mesh_answered_any && !mqttCtrlCounterAccepted(_mesh_answered, cmd.counter)) return MQTTCTRL_ERR_REPLAY;
  if (!_mesh_answers.allows(now)) return MQTTCTRL_ERR_RATE_LIMITED;
  *answer = true;
  _mesh_answered = cmd.counter;
  _mesh_answered_any = true;
  if (!open) return MQTTCTRL_ERR_MESH_CLOSED;
  MqttCtrlEnvelope env;
  memset(&env, 0, sizeof(env));
  env.counter = cmd.counter;
  env.expiry = cmd.expiry;
  env.command = cmd.command;
  env.command_len = cmd.command_len;
  return execute(env, true, now, clock_never_set, runner, reply, NULL);
}

bool MqttControl::handleCommand(MqttCtrlKeyCaller caller, const char* password,
                                const char* guest_password, int slot_count,
                                const char* command, char* reply) {
  // The key that authorises every signed command. A local caller sets, clears and reads
  // it; a remote admin may give a keyless node its first key and read its fingerprint;
  // the plane reaches neither, and its deny list refuses both as the second, independent
  // guard. The public half only, and the name says so: a private seed is also 64 hex
  // characters, and nothing here could tell the two apart.
  bool set_key = memcmp(command, "set cmd.pubkey", 14) == 0
                 && (command[14] == 0 || command[14] == ' ');
  if (set_key || strcmp(command, "get cmd.pubkey") == 0) {
    if (caller == MQTTCTRL_KEY_REMOTE) {
      strcpy(reply, "Err - serial only");
      return true;
    }
    if (!set_key) {
      if (_pubkey[0] == 0) {
        strcpy(reply, "> (not set)");
      } else if (caller == MQTTCTRL_KEY_LOCAL) {
        sprintf(reply, "> %s, set via %s", _pubkey, mqttCtrlKeyViaName(_key_via));
      } else {
        char fingerprint[MQTTCTRL_KEY_FINGERPRINT_LEN + 1];
        mqttCtrlKeyFingerprint(_pubkey, fingerprint);
        sprintf(reply, "> %s..., set via %s", fingerprint, mqttCtrlKeyViaName(_key_via));
      }
      return true;
    }
    const char* refusal = mqttCtrlKeySetRefusal(caller, _pubkey[0] != 0, password, guest_password);
    if (refusal != NULL) {
      strcpy(reply, refusal);
      return true;
    }
    const char* key = command[14] ? &command[15] : "";
    if (key[0] == 0 && caller == MQTTCTRL_KEY_LOCAL) {
      _pubkey[0] = 0;
      _key_via = MQTTCTRL_KEY_VIA_USB;
      save();
      strcpy(reply, "OK - key cleared");
    } else if (mqttOwnerKeyValid(key)) {
      strcpy(_pubkey, key);
      _key_via = caller == MQTTCTRL_KEY_LOCAL ? MQTTCTRL_KEY_VIA_USB : MQTTCTRL_KEY_VIA_ADMIN;
      save();
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Err - use: set cmd.pubkey <64 hex characters, the PUBLIC key>");
    }
    return true;
  }

#ifdef WITH_MQTT_BRIDGE
  // Read once at boot, when the bridge registers its subscriptions; a live change
  // would have to move them between clients from another core, for a setting that
  // changes about once in a node's life.
  if (memcmp(command, "set cmd.slot ", 13) == 0) {
    uint8_t slot = 0;
    if (!mqttCtrlParseSlot(&command[13], slot_count, &slot)) {
      sprintf(reply, "Err - use: set cmd.slot 0-%d", slot_count);
      return true;
    }
    _slot = slot;
    save();
    strcpy(reply, "OK - reboot to apply");
    return true;
  }

  if (strcmp(command, "get cmd.slot") == 0) {
    if (_slot == 0) strcpy(reply, "> 0 (none)");
    else sprintf(reply, "> %d", _slot);
    return true;
  }

  if (memcmp(command, "set alive.interval ", 19) == 0) {
    uint16_t minutes;
    if (!mqttCtrlAliveParseMinutes(&command[19], &minutes)) {
      sprintf(reply, "Err - use: set alive.interval %d-%d (minutes)", MQTTCTRL_ALIVE_MIN_MINUTES,
              MQTTCTRL_ALIVE_MAX_MINUTES);
      return true;
    }
    _alive_minutes = minutes;
    save();
    strcpy(reply, "OK");
    return true;
  }

  if (strcmp(command, "get alive.interval") == 0) {
    sprintf(reply, "> %d min", aliveMinutes());
    return true;
  }
#endif

  if (memcmp(command, "set cmd ", 8) == 0) {
    bool on = false;
    const char* answer;
    if (mqttCtrlSetAnswer(&command[8], FORK_UPLINK, &on, &answer)) {
      _enabled = on;
      save();
    }
    strcpy(reply, answer);
    return true;
  }

  if (strcmp(command, "get cmd") == 0) {
    sprintf(reply, "> %s, counter %d", _enabled ? "on" : "off", (uint32_t)_counter);
    return true;
  }

  return false;
}

#endif
