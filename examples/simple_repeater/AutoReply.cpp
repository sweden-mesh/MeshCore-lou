#ifdef WITH_AUTO_REPLY

#include "AutoReply.h"
#include <helpers/TxtDataHelpers.h>

#define AUTOREPLY_CONFIG_FILE   "/autoreply"

#define MAX_PATH_HASHES_SHOWN   8    // keep the reply short, it is airtime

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

AutoReply::AutoReply()
  : _fs(NULL), _enabled(false), _hops(8), _direct_flood(true),
    _window_start(AUTOREPLY_WINDOW_START_DEF), _window_end(AUTOREPLY_WINDOW_END_DEF),
    _slots(AUTOREPLY_SLOTS_DEF), _mode(AUTOREPLY_MODE_FLOOD), _private(AUTOREPLY_PRIVATE_DEF),
    _slot(AUTOREPLY_SLOT_UNASSIGNED), _legacy(AUTOREPLY_LEGACY_DEF), _hint(AUTOREPLY_HINT_DEF),
    _national(AUTOREPLY_NATIONAL_DEF), _national_source(AUTOREPLY_NATIONAL_NONE), _regions(NULL),
    _private_limiter(AUTOREPLY_MAX_REPLIES, AUTOREPLY_WINDOW_SECS)
{
  _region[0] = 0;
  _national_name[0] = 0;
  _national_scope[0] = 0;
  _default_scope[0] = 0;
  _from_home = false;
  memset(_private_senders, 0, sizeof(_private_senders));
  _next_private = 0;
  memset(_hint_told, 0, sizeof(_hint_told));
  _next_hint = 0;
}

bool AutoReply::privateAllowed(const uint8_t* pubkey, const char* id, size_t id_len,
                               uint32_t timestamp) {
  uint32_t key_id = autoReplyRequestId(autoReplyKeyId(pubkey, PUB_KEY_SIZE), id, id_len);
  if (!autoReplySenderAllowed(_private_senders, AUTOREPLY_MAX_SENDERS, _next_private, key_id,
                              timestamp, AUTOREPLY_WINDOW_SECS)) {
    MESH_DEBUG_PRINTLN("AutoReply: private request from %02X%02X.. already answered in the last %d s",
                       (uint32_t)pubkey[0], (uint32_t)pubkey[1], (uint32_t)AUTOREPLY_WINDOW_SECS);
    return false;
  }
  if (!_private_limiter.allow(timestamp)) {
    MESH_DEBUG_PRINTLN("AutoReply: private requests rate limited, %d already answered in the last %d s",
                       (uint32_t)AUTOREPLY_MAX_REPLIES, (uint32_t)AUTOREPLY_WINDOW_SECS);
    return false;
  }
  return true;
}

void AutoReply::begin(FILESYSTEM* fs, RegionMap* regions) {
  _fs = fs;
  _regions = regions;
  load();
}

// A hashtag channel's key is the first 16 bytes of sha256 of its name, so a lane is
// re-keyed only when the name it should answer on has changed.
void AutoReply::deriveLane(AutoReplyLane& lane, const char* name) {
  if (strcmp(name, lane.name) == 0) return;
  StrHelper::strncpy(lane.name, name, sizeof(lane.name));
  if (!lane.ready()) return;

  memset(lane.channel.secret, 0, sizeof(lane.channel.secret));
  mesh::Utils::sha256(lane.channel.secret, 16, (const uint8_t *) name, strlen(name));
  mesh::Utils::sha256(lane.channel.hash, sizeof(lane.channel.hash), lane.channel.secret, 16);
  MESH_DEBUG_PRINTLN("AutoReply: channel '%s' (hash %02X)", name, (uint32_t)lane.channel.hash[0]);
}

// 'autoreply.region' is ours, but the default scope belongs to the region table and the IATA
// code behind the legacy channel to the observer config; either can change at any time, so
// the channels are re-derived on every use.
void AutoReply::refreshChannels(const char* iata, const char* default_scope) {
  autoReplyDefaultScope(default_scope, _default_scope, sizeof(_default_scope));
  char region_name[AUTOREPLY_MAX_CHANNEL];
  char legacy_name[AUTOREPLY_MAX_CHANNEL];
  autoReplyChannelNames(region(), iata, _legacy, region_name, legacy_name, sizeof(region_name));
  _national_source = autoReplyNationalFor(_national, _national_name, *_regions, region(),
                                          _national_scope, sizeof(_national_scope));
  char national_name[AUTOREPLY_MAX_CHANNEL];
  autoReplyNationalChannel(_national_scope, region_name, legacy_name, national_name,
                           sizeof(national_name));
  deriveLane(_lanes[0], region_name);
  deriveLane(_lanes[1], legacy_name);
  deriveLane(_lanes[2], national_name);
}

// "#test-se-jkp (region home) + legacy #test-jkg + national #test-se (region tree)", or
// whichever of the three the node has, for the replies that say where the node answers.
// A region that names no channel (too long for one) is said so, not hidden.
void AutoReply::describeChannels(char* out, size_t size) const {
  size_t n = 0;
  out[0] = 0;
  if (_lanes[0].ready()) {
    n = snprintf(out, size, "%s (%s)", _lanes[0].name,
                 _region[0] ? "autoreply.region" : regionSource());
  }
  if (_lanes[1].ready() && n < size) {
    n += snprintf(out + n, size - n, "%slegacy %s", n ? " + " : "", _lanes[1].name);
  }
  if (_lanes[2].ready() && n < size) {
    n += snprintf(out + n, size - n, "%snational %s (%s)", n ? " + " : "", _lanes[2].name,
                  autoReplyNationalSourceName(_national_source));
  }
  if (n > 0) return;
  if (region()[0]) {
    snprintf(out, size, "no channel - %s names none", region());
  } else {
    snprintf(out, size, "no channel - set region home");
  }
}

void AutoReply::describeAfterScopeChange(const char* iata, const char* default_scope,
                                         char* out, size_t size) {
  refreshChannels(iata, default_scope);
  describeChannels(out, size);
}

void AutoReply::load() {
  if (!_fs->exists(AUTOREPLY_CONFIG_FILE)) return;

  File file = openRead(_fs, AUTOREPLY_CONFIG_FILE);
  if (!file) return;
  uint8_t buf[AUTOREPLY_CONFIG_MAX_BYTES];
  size_t len = file.read(buf, sizeof(buf));
  file.close();

  // The byte layout, every version of it, is autoReplyConfigDecode's -- kept in the
  // logic header so the host suite can test it, which this file cannot be.
  AutoReplyStoredConfig c;
  toStored(&c);
  if (!autoReplyConfigDecode(buf, len, &c)) return;
  fromStored(c);
}

void AutoReply::save() {
  // Static, off the stack (L23-5): a save can run inside the mesh receive path (a console
  // command over an admin login), and the nRF52 loop task has 4096 bytes. Loop task only.
  static AutoReplyStoredConfig c;
  toStored(&c);
  static uint8_t buf[AUTOREPLY_CONFIG_MAX_BYTES];
  size_t len = autoReplyConfigEncode(&c, buf, sizeof(buf));
  if (len == 0) return;

  File file = openWrite(_fs, AUTOREPLY_CONFIG_FILE);
  if (file) {
    file.write(buf, len);
    file.close();
  }
}

void AutoReply::toStored(AutoReplyStoredConfig* c) const {
  autoReplyConfigDefaults(c);
  c->enabled = _enabled;
  c->hops = _hops;
  c->direct_flood = _direct_flood;
  memcpy(c->region, _region, sizeof(c->region));
  c->mode = _mode;
  c->priv = _private;
  c->slot = _slot;
  c->window_start = _window_start;
  c->window_end = _window_end;
  c->slots = _slots;
  c->legacy = _legacy;
  c->national = _national;
  memcpy(c->national_name, _national_name, sizeof(c->national_name));
  c->hint = _hint;
}

void AutoReply::fromStored(const AutoReplyStoredConfig& c) {
  _enabled = c.enabled;
  _hops = c.hops;
  _direct_flood = c.direct_flood;
  memcpy(_region, c.region, sizeof(_region));
  _region[sizeof(_region) - 1] = 0;
  _mode = c.mode;
  _private = c.priv;
  _slot = c.slot;
  _window_start = c.window_start;
  _window_end = c.window_end;
  _slots = c.slots;
  _legacy = c.legacy;
  _national = c.national;
  memcpy(_national_name, c.national_name, sizeof(_national_name));
  _national_name[sizeof(_national_name) - 1] = 0;
  _hint = c.hint;
}

int AutoReply::searchChannelsByHash(const char* iata, const char* default_scope,
                                    const uint8_t* hash, mesh::GroupChannel channels[],
                                    int max_matches) {
  refreshChannels(iata, default_scope);
  if (!_enabled) return 0;
  const uint8_t hashes[3] = {
    _lanes[0].channel.hash[0], _lanes[1].channel.hash[0], _lanes[2].channel.hash[0]
  };
  const bool ready[3] = { _lanes[0].ready(), _lanes[1].ready(), _lanes[2].ready() };
  int idx[3];
  int n = autoReplyMatchingChannels(hashes, ready, 3, hash[0], idx, min(max_matches, 3));
  for (int i = 0; i < n; i++) {
    MESH_DEBUG_PRINTLN("AutoReply: channel '%s' matched", _lanes[idx[i]].name);
    channels[i] = _lanes[idx[i]].channel;
  }
  return n;
}

bool AutoReply::handleCommand(const char* iata, RegionMap& regions, const char* command,
                              char* reply) {
  const char* default_scope = noteNodeRegion(regions);
  refreshChannels(iata, default_scope);

  char where[AUTOREPLY_MAX_WHERE];
  describeChannels(where, sizeof(where));

  if (memcmp(command, "set autoreply ", 14) == 0) {
    if (!forkParseOnOff(&command[14], &_enabled)) {
      strcpy(reply, "Err - use: set autoreply on|off");
      return true;
    }
    save();
    if (_enabled && !anyChannel()) {
      strcpy(reply, "OK - on, but no channel: set region home <county> (or autoreply.region)");
    } else {
      sprintf(reply, "OK - %s", _enabled ? where : "off");
    }
    return true;
  }

  if (autoReplyCommandIs(command, "set autoreply.channel")) {
    strcpy(reply, "Err - the channel is #test-<region>: set autoreply.region <name>");
    return true;
  }

  if (memcmp(command, "set autoreply.legacy ", 21) == 0) {
    if (!forkParseOnOff(&command[21], &_legacy)) {
      strcpy(reply, "Err - use: set autoreply.legacy on|off");
      return true;
    }
    save();
    refreshChannels(iata, default_scope);
    describeChannels(where, sizeof(where));
    sprintf(reply, "OK - %s", where);
    return true;
  }

  if (strcmp(command, "get autoreply.legacy") == 0) {
    sprintf(reply, "> %s", autoReplyLegacyState(_legacy, iata != NULL));
    return true;
  }

  if (memcmp(command, "set autoreply.hint ", 19) == 0) {
    if (!forkParseOnOff(&command[19], &_hint)) {
      strcpy(reply, "Err - use: set autoreply.hint on|off");
      return true;
    }
    save();
    sprintf(reply, "OK - %s", autoReplyHintState(_hint, _lanes[1].ready(), _lanes[0].ready()));
    return true;
  }

  if (strcmp(command, "get autoreply.hint") == 0) {
    sprintf(reply, "> %s", autoReplyHintState(_hint, _lanes[1].ready(), _lanes[0].ready()));
    return true;
  }

  if (memcmp(command, "set autoreply.national ", 23) == 0) {
    // auto finds the country in the region table, off ends the lane, and a name must be a
    // region of this node's, since national replies flood in it.
    char name[AUTOREPLY_REGION_NAME_MAX + 1];
    uint8_t setting = _national;
    int verdict = autoReplyNationalVerdict(&command[23], &setting, name, sizeof(name),
        [&regions](const char* n) { return autoReplyFindRegion(regions, n) != NULL; });
    if (verdict == AUTOREPLY_REGION_BAD_NAME) {
      strcpy(reply, "Err - use: set autoreply.national auto|off|<region>");
      return true;
    }
    if (verdict == AUTOREPLY_REGION_NOT_IN_TABLE) {
      sprintf(reply, "Err - %s is not in the region table: region put %s first", name, name);
      return true;
    }
    _national = setting;
    StrHelper::strncpy(_national_name, name, sizeof(_national_name));
    save();
    refreshChannels(iata, default_scope);
    describeChannels(where, sizeof(where));
    sprintf(reply, "OK - %s", where);
    return true;
  }

  if (strcmp(command, "get autoreply.national") == 0) {
    // The setting, then what it comes to: the lane, or why there is none.
    const char* setting = _national == AUTOREPLY_NATIONAL_OFF ? "off"
                        : _national == AUTOREPLY_NATIONAL_NAMED ? _national_name : "auto";
    if (_lanes[2].ready()) {
      sprintf(reply, "> %s: %s (%s)", setting, _lanes[2].name,
              autoReplyNationalSourceName(_national_source));
    } else if (_national == AUTOREPLY_NATIONAL_OFF) {
      strcpy(reply, "> off");
    } else if (_national_scope[0]) {
      sprintf(reply, "> %s: none - %s names a channel already answered", setting, _national_scope);
    } else {
      sprintf(reply, "> %s: none - no parent or first label of %s in the region table", setting,
              region()[0] ? region() : "(no region)");
    }
    return true;
  }

  if (memcmp(command, "set autoreply.hops ", 19) == 0) {
    int hops = atoi(&command[19]);
    if (hops < 0 || hops > 63) {
      strcpy(reply, "Err - must be 0..63");
    } else {
      _hops = (uint8_t)hops;
      save();
      strcpy(reply, "OK");
    }
    return true;
  }

  if (memcmp(command, "set autoreply.direct.flood ", 27) == 0) {
    if (!forkParseOnOff(&command[27], &_direct_flood)) {
      strcpy(reply, "Err - use: set autoreply.direct.flood on|off");
      return true;
    }
    save();
    strcpy(reply, "OK");
    return true;
  }

  if (memcmp(command, "set autoreply.window ", 21) == 0) {
    long start_s = 0, end_s = 0;
    if (sscanf(&command[21], "%ld %ld", &start_s, &end_s) != 2
        || !autoReplyWindowValid(start_s, end_s, _slots)) {
      sprintf(reply, "Err - use: set autoreply.window <start> <end> in seconds, "
                     "end<=%d and at least %d s per slot",
              AUTOREPLY_WINDOW_MAX, AUTOREPLY_SLOT_MIN_SECS);
    } else {
      _window_start = (uint16_t) start_s;
      _window_end = (uint16_t) end_s;
      save();
      strcpy(reply, "OK");
    }
    return true;
  }

  if (strcmp(command, "get autoreply.window") == 0) {
    sprintf(reply, "> %d %d", (uint32_t) _window_start, (uint32_t) _window_end);
    return true;
  }

  if (memcmp(command, "set autoreply.slots ", 20) == 0) {
    long slots = atol(&command[20]);
    if (!autoReplySlotsValid(slots, _window_start, _window_end)) {
      sprintf(reply, "Err - must be %d..%d and leave at least %d s per slot",
              AUTOREPLY_SLOTS_MIN, AUTOREPLY_SLOTS_MAX, AUTOREPLY_SLOT_MIN_SECS);
    } else {
      _slots = (uint8_t) slots;
      save();
      strcpy(reply, "OK");
    }
    return true;
  }

  if (strcmp(command, "get autoreply.slots") == 0) {
    sprintf(reply, "> %d", (uint32_t) _slots);
    return true;
  }

  if (memcmp(command, "set autoreply.slot ", 19) == 0) {
    long slot = atol(&command[19]);
    if (!autoReplySlotValid(slot)) {
      sprintf(reply, "Err - must be %d..%d (%d = unassigned)",
              AUTOREPLY_SLOT_UNASSIGNED, AUTOREPLY_SLOT_MAX, AUTOREPLY_SLOT_UNASSIGNED);
    } else {
      _slot = (uint8_t) slot;
      save();
      strcpy(reply, "OK");
    }
    return true;
  }

  if (strcmp(command, "get autoreply.slot") == 0) {
    if (_slot == AUTOREPLY_SLOT_UNASSIGNED) {
      strcpy(reply, "> 0 (unassigned; the slot comes from this node's own key)");
    } else {
      sprintf(reply, "> %d", (uint32_t) _slot);
    }
    return true;
  }

  if (memcmp(command, "set autoreply.delay", 19) == 0
      || strcmp(command, "get autoreply.delay") == 0) {
    // Retired in favour of the window and the slot. Answering with an error rather
    // than silently ignoring it means a provisioning note that still carries the old
    // command fails loudly on the first node instead of quietly doing nothing on all
    // of them.
    strcpy(reply, "Err - autoreply.delay is gone; use autoreply.window and autoreply.slots");
    return true;
  }

  if (memcmp(command, "set autoreply.region ", 21) == 0) {
    // Empty clears it: the channel follows the default scope again. A name must already
    // be a region of this node's, since it is also the scope every reply floods in.
    char name[AUTOREPLY_REGION_NAME_MAX + 1];
    int verdict = autoReplyRegionVerdict(&command[21], name, sizeof(name),
        [&regions](const char* n) { return autoReplyFindRegion(regions, n) != NULL; });
    if (verdict == AUTOREPLY_REGION_BAD_NAME) {
      sprintf(reply, "Err - a region is %d-%d of a-z 0-9, groups joined by single '-' (se-jkp-mul)",
              AUTOREPLY_REGION_NAME_MIN, AUTOREPLY_REGION_NAME_MAX);
      return true;
    }
    if (verdict == AUTOREPLY_REGION_NOT_IN_TABLE) {
      sprintf(reply, "Err - %s is not in the region table: region put %s first", name, name);
      return true;
    }
    StrHelper::strncpy(_region, name, sizeof(_region));
    save();
    refreshChannels(iata, default_scope);
    describeChannels(where, sizeof(where));
    sprintf(reply, "OK - %s", where);
    return true;
  }

  if (strcmp(command, "get autoreply.region") == 0) {
    if (_region[0]) {
      sprintf(reply, "> %s", _region);
    } else if (_default_scope[0]) {
      sprintf(reply, "> (none: %s %s)", regionSource(), _default_scope);
    } else {
      strcpy(reply, "> (none: no region home or default either, request scope)");
    }
    return true;
  }

  if (memcmp(command, "set autoreply.mode ", 19) == 0) {
    if (!autoReplyParseModeName(&command[19], &_mode)) {
      strcpy(reply, "Err - use: set autoreply.mode flood|private|direct");
      return true;
    }
    save();
    strcpy(reply, "OK");
    return true;
  }

  if (memcmp(command, "set autoreply.private ", 22) == 0) {
    if (!forkParseOnOff(&command[22], &_private)) {
      strcpy(reply, "Err - use: set autoreply.private on|off");
      return true;
    }
    save();
    strcpy(reply, "OK");
    return true;
  }

  if (strcmp(command, "get autoreply.private") == 0) {
    sprintf(reply, "> %s", _private ? "on" : "off");
    return true;
  }

  if (strcmp(command, "get autoreply.mode") == 0) {
    sprintf(reply, "> %s", autoReplyModeName(_mode));
    return true;
  }

  if (strcmp(command, "get autoreply.direct.flood") == 0) {
    sprintf(reply, "> %s", _direct_flood ? "on" : "off");
    return true;
  }

  if (strcmp(command, "get autoreply.channel") == 0) {
    sprintf(reply, "> %s", where);
    return true;
  }

  if (strcmp(command, "get autoreply.hops") == 0) {
    sprintf(reply, "> %d", _hops);
    return true;
  }

  if (strcmp(command, "get autoreply") == 0) {
    // The hint is on by default and the line has no room to spare, so only "no hint" is
    // said, when it is off on a node that has the legacy channel; `get autoreply.hint` says
    // the rest.
    // The scope, legacy and the channels on one line, so a site check sees them all. The
    // scope is the region only when the table has it; otherwise replies take the
    // request's, and the line says so. Where the region came from is in the channels, last:
    // they are what can be long, and the usual three (#test-se-jkp, #test-jkg, #test-se)
    // fit in 160 characters. The national lane floods in its own region, which it names.
    // The default scope is in the table by definition; only 'autoreply.region' can name a
    // region since removed from it.
    bool in_table = !_region[0] || autoReplyFindRegion(regions, _region)
                    || regions.findByNamePrefix(_region);
    char scope[AUTOREPLY_MAX_REGION + 24];
    if (!region()[0]) {
      strcpy(scope, "request");
    } else if (in_table) {
      strcpy(scope, region());
    } else {
      sprintf(scope, "request (%s not in table)", region());
    }
    snprintf(reply, 160, "> %s, mode %s, private %s, direct %s, %d hops, scope %s, "
                         "legacy %s%s: %s",
             _enabled ? "on" : "off", autoReplyModeName(_mode), _private ? "on" : "off",
             _direct_flood ? "flood" : "0-hop", _hops, scope,
             autoReplyLegacyState(_legacy, iata != NULL),
             _lanes[1].ready() && !_hint ? ", no hint" : "", where);
    return true;
  }

  return false;   // not one of ours
}

int AutoReply::buildReply(const mesh::Packet* req, const mesh::GroupChannel& channel,
                          const uint8_t* data, size_t len,
                          const char* node_name, float rssi, uint32_t timestamp, uint8_t* dest,
                          AutoReplyTarget* target) {
  AutoReplyLane* lane = NULL;
  for (AutoReplyLane& l : _lanes) {
    if (l.ready() && memcmp(l.channel.secret, channel.secret, sizeof(channel.secret)) == 0) lane = &l;
  }
  if (!_enabled || lane == NULL) return 0;
  if (len < 6) {                                      // timestamp + flags + at least one char
    MESH_DEBUG_PRINTLN("AutoReply: ignored, message too short (len=%d)", (uint32_t)len);
    return 0;
  }
  if ((data[4] >> 2) != TXT_TYPE_PLAIN) {             // only plain chat text
    MESH_DEBUG_PRINTLN("AutoReply: ignored, not plain text (txt_type=%d)", (uint32_t)(data[4] >> 2));
    return 0;
  }

  uint8_t hop_count = req->getPathHashCount();
  if (!autoReplyHopsAllowed(hop_count, _hops)) {
    MESH_DEBUG_PRINTLN("AutoReply: ignored, %d hops away (max %d)", (uint32_t)hop_count,
                       (uint32_t)_hops);
    return 0;
  }

  char text[AUTOREPLY_MAX_TEXT];
  size_t text_len = min(len - 5, sizeof(text) - 1);
  memcpy(text, &data[5], text_len);
  text[text_len] = 0;

  AutoReplyRequest request = autoReplyParseRequest(text, AUTOREPLY_KEYWORD);
  if (!request.is_trigger) {
    MESH_DEBUG_PRINTLN("AutoReply: not the keyword - got '%s', want '%s'", request.message,
                       AUTOREPLY_KEYWORD);
    return 0;
  }

  // A request that asks for silence is answered by the observer uplink alone: the
  // reception is reported over MQTT whatever happens here, and nothing goes on
  // the air. It spends no reply budget, since there is no reply.
  uint8_t mode = autoReplyResolveMode(request.mode, _mode, request.pubkey_hex != NULL);
  if (mode == AUTOREPLY_MODE_SILENT) {
    MESH_DEBUG_PRINTLN("AutoReply: '%.*s' asked for no reply", (int)request.sender_len,
                       request.sender);
    return 0;
  }

  // Per-sender first, so someone retrying cannot spend everyone else's share of
  // the global budget. Only real triggers are charged against either limit.
  uint32_t sender_id = autoReplyRequestId(
      autoReplySenderId(request.sender, request.sender_len), request.id, request.id_len);
  if (!autoReplySenderAllowed(lane->budgets.senders, AUTOREPLY_MAX_SENDERS,
                              lane->budgets.next_sender, sender_id, timestamp,
                              AUTOREPLY_WINDOW_SECS)) {
    MESH_DEBUG_PRINTLN("AutoReply: '%.*s' was already answered in the last %d s",
                       (int)request.sender_len, request.sender, (uint32_t)AUTOREPLY_WINDOW_SECS);
    return 0;
  }
  if (!lane->budgets.limiter.allow(timestamp)) {
    MESH_DEBUG_PRINTLN("AutoReply: rate limited on %s, %d replies already sent in the last %d s",
                       lane->name, (uint32_t)AUTOREPLY_MAX_REPLIES, (uint32_t)AUTOREPLY_WINDOW_SECS);
    return 0;
  }

  int reply_len = buildReport(req, node_name, rssi, timestamp, request.sender,
                              request.sender_len, request.id, request.id_len, dest);

  // On the legacy channel the same reply names the region's channel, once a day per
  // sender (by name alone: a fresh id is not a fresh person), by the monotonic clock.
  if (autoReplyAddHint((char *) &dest[5], AUTOREPLY_MAX_TEXT, _hint, lane == &_lanes[1],
                       _lanes[0].name, _hint_told, AUTOREPLY_HINT_SENDERS, _next_hint,
                       autoReplySenderId(request.sender, request.sender_len),
                       (uint32_t)(millis() / 1000))) {
    reply_len = 5 + strlen((const char *) &dest[5]);
  }

  // A private mode was resolved only if the request carried a key, so the decode
  // cannot fail on length; the key's characters were checked when it was parsed.
  target->mode = mode;
  target->scope = lane == &_lanes[2] ? _national_scope : region();
  if (mode != AUTOREPLY_MODE_FLOOD) {
    mesh::Utils::fromHex(target->pubkey, PUB_KEY_SIZE, request.pubkey_hex);
  }

  MESH_DEBUG_PRINTLN("AutoReply: replying '%s' (%s)", (const char *) &dest[5],
                     autoReplyModeName(mode));
  return reply_len;
}

// The report itself: what this node heard, for whoever asked. One body for every
// path a request can take, so a private answer says exactly what a channel one
// would, and the two measurements compare.
int AutoReply::buildReport(const mesh::Packet* req, const char* node_name, float rssi,
                           uint32_t timestamp, const char* who_name, size_t who_len,
                           const char* id, size_t id_len, uint8_t* dest) {
  uint8_t hop_count = req->getPathHashCount();

  // the repeaters this request came through (flood routing appends each hop)
  char path_hex[MAX_PATH_HASHES_SHOWN * 9 + 4];
  uint8_t hash_size = req->getPathHashSize();
  uint8_t shown = min(hop_count, (uint8_t)MAX_PATH_HASHES_SHOWN);
  if (shown == 0) {
    strcpy(path_hex, "direct");
  } else {
    char* wp = path_hex;
    for (uint8_t i = 0; i < shown; i++) {
      if (i > 0) *wp++ = ',';
      mesh::Utils::toHex(wp, &req->path[i * hash_size], hash_size);
      wp += hash_size * 2;
    }
    if (shown < hop_count) { strcpy(wp, ".."); wp += 2; }
    *wp = 0;
  }

  // reply uses the same payload layout as the request
  memcpy(dest, &timestamp, 4);
  dest[4] = (TXT_TYPE_PLAIN << 2);

  // bounded, as the name and the path can both be long
  char who[AUTOREPLY_MAX_SENDER + 4];
  if (who_len > 0) {
    int n = min((int)who_len, AUTOREPLY_MAX_SENDER);
    snprintf(who, sizeof(who), "[%.*s] ", n, who_name);
  } else {
    who[0] = 0;
  }

  // The correlation id, echoed so a requester can tie a reply to the request that
  // provoked it. With reply delays measured in minutes, arrival time can no longer
  // do that job.
  char tag[AUTOREPLY_ID_LEN + 3];
  if (id != NULL) {
    snprintf(tag, sizeof(tag), "#%.*s ", (int)id_len, id);
  } else {
    tag[0] = 0;
  }

  // Field order is a decision, not a default: snprintf truncates from the right,
  // and AUTOREPLY_MAX_TEXT is 112 against a name, a bracketed requester and a path
  // that can each be long. The id sits ahead of the measurements so a crowded
  // reply loses path hashes -- which already truncate gracefully with ".." -- before
  // it loses the thing that says which request this answers.
  char* out = (char *) &dest[5];
  snprintf(out, AUTOREPLY_MAX_TEXT, "%s: %s%sSNR %s RSSI %d %dh %s", node_name, who, tag,
           StrHelper::ftoa(req->getSNR()), (int)rssi, (uint32_t)hop_count, path_hex);
  return 5 + strlen(out);
}

// A private test request: the same report, to whoever's key asked for it. The
// requester is named in the brackets by the leading bytes of that key, since a
// key is what the packet carries and nobody can type somebody else's. Gated by
// its own switch and charged to its own budget; a request refused by either gets
// nothing back.
int AutoReply::buildPrivateReply(const mesh::Packet* req, const mesh::Identity& sender,
                                 const uint8_t* body, size_t len, const char* node_name,
                                 float rssi, uint32_t timestamp, uint8_t* dest) {
  if (!_enabled || !anyChannel() || !_private) return 0;

  char text[AUTOREPLY_MAX_TEXT];
  size_t text_len = min(len, sizeof(text) - 1);
  memcpy(text, body, text_len);
  text[text_len] = 0;

  const char* id;
  size_t id_len;
  if (!autoReplyParsePrivateTest(text, AUTOREPLY_KEYWORD, &id, &id_len)) {
    MESH_DEBUG_PRINTLN("AutoReply: private request is not the keyword - got '%s'", text);
    return 0;
  }
  if (!privateAllowed(sender.pub_key, id, id_len, timestamp)) return 0;

  char who[AUTOREPLY_PRIVATE_WHO * 2 + 1];
  mesh::Utils::toHex(who, sender.pub_key, AUTOREPLY_PRIVATE_WHO);
  int reply_len = buildReport(req, node_name, rssi, timestamp, who, strlen(who), id, id_len,
                              dest);
  MESH_DEBUG_PRINTLN("AutoReply: private reply '%s'", (const char *) &dest[5]);
  return reply_len;
}

#endif
