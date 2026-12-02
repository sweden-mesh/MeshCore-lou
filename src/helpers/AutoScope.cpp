#include "AutoScope.h"
#include <string.h>
#include <stdio.h>

const char* AutoScope::bareName(const char* name) {
  return *name == '#' ? name + 1 : name;
}

bool AutoScope::isValidName(const char* name, int len) {
  if (len < 1 || len > AUTOSCOPE_MAX_NAME) return false;
  for (int i = 0; i < len; i++) {
    if (!region_is_name_char((uint8_t) name[i])) return false;
  }
  return true;
}

AutoScopeStatus AutoScope::validateDeclaration(const RegionEntry* found, const char* name) {
  if (strlen(bareName(name)) > AUTOSCOPE_MAX_NAME) return AUTOSCOPE_TOO_LONG;
  if (found == NULL) return AUTOSCOPE_UNKNOWN;
  if (found->isWildcard()) return AUTOSCOPE_WILDCARD;
  if (found->name[0] == '$') return AUTOSCOPE_PRIVATE;
  if (found->flags & REGION_DENY_FLOOD) return AUTOSCOPE_NOT_FLOOD_ALLOWED;
  return AUTOSCOPE_OK;
}

const RegionEntry* AutoScope::effective(const RegionEntry* found) {
  if (found == NULL) return NULL;
  return validateDeclaration(found, found->name) == AUTOSCOPE_OK ? found : NULL;
}

const char* AutoScope::statusText(AutoScopeStatus s) {
  switch (s) {
    case AUTOSCOPE_OK:                return "ok";
    case AUTOSCOPE_UNKNOWN:           return "unknown region";
    case AUTOSCOPE_NOT_FLOOD_ALLOWED: return "region not flood-allowed";
    case AUTOSCOPE_PRIVATE:           return "private region";
    case AUTOSCOPE_WILDCARD:          return "wildcard";
    case AUTOSCOPE_TOO_LONG:          return "name too long";
  }
  return "?";
}

uint16_t AutoScope::fingerprint(const uint8_t key[16]) {
  uint16_t fp = key[0] | (key[1] << 8);
  return fp == 0 ? 1 : fp;
}

int AutoScope::advertNameRoom(bool has_loc, bool has_feat2) {
  return MAX_ADVERT_DATA_SIZE - 1 - (has_loc ? 8 : 0) - (has_feat2 ? 2 : 0);
}

// a declarable name as it travels: a region name, not private ('$'), never '*' (not a name char)
static bool isWireName(const char* name, int len) {
  return AutoScope::isValidName(name, len) && name[0] != '$';
}

int AutoScope::buildRequest(uint32_t tag, uint8_t dest[], int max_len) {
  if (max_len < AUTOSCOPE_REQ_LEN) return 0;
  dest[0] = AUTOSCOPE_CTL_REQ;
  memcpy(&dest[1], &tag, 4);
  return AUTOSCOPE_REQ_LEN;
}

bool AutoScope::parseRequest(const uint8_t src[], int len, uint32_t* tag) {
  if (len < AUTOSCOPE_REQ_LEN || (src[0] & 0xF0) != AUTOSCOPE_CTL_REQ) return false;
  memcpy(tag, &src[1], 4);
  return true;
}

int AutoScope::buildReply(uint32_t tag, const uint8_t key_prefix[], uint16_t fp, const char* name,
                          uint8_t dest[], int max_len) {
  if (name == NULL) return 0;
  name = bareName(name);
  int n = strlen(name);
  if (!isWireName(name, n) || AUTOSCOPE_RESP_MIN + n > max_len) return 0;
  int i = 0;
  dest[i++] = AUTOSCOPE_CTL_RESP;
  memcpy(&dest[i], &tag, 4); i += 4;
  memcpy(&dest[i], key_prefix, AUTOSCOPE_KEY_PREFIX); i += AUTOSCOPE_KEY_PREFIX;
  memcpy(&dest[i], &fp, 2); i += 2;
  dest[i++] = n;
  memcpy(&dest[i], name, n); i += n;
  return i;
}

bool AutoScope::parseReply(const uint8_t src[], int len, AutoScopeReply& out) {
  if (len < AUTOSCOPE_RESP_MIN || (src[0] & 0xF0) != AUTOSCOPE_CTL_RESP) return false;
  int i = 1;
  int n = src[AUTOSCOPE_RESP_MIN - 1];
  if (len < AUTOSCOPE_RESP_MIN + n || !isWireName((const char*) &src[AUTOSCOPE_RESP_MIN], n)) return false;
  memcpy(&out.tag, &src[i], 4); i += 4;
  memcpy(out.key_prefix, &src[i], AUTOSCOPE_KEY_PREFIX); i += AUTOSCOPE_KEY_PREFIX;
  memcpy(&out.fp, &src[i], 2); i += 2;
  i++;  // len
  memcpy(out.name, &src[i], n);
  out.name[n] = 0;
  return true;
}

int AutoScope::encodeFile(const char* name, uint16_t beacon_mins, uint8_t dest[], int max_len) {
  if (name == NULL || !validBeaconMins(beacon_mins)) return 0;
  name = bareName(name);
  int len = strlen(name);
  if (!isValidName(name, len) || 4 + len > max_len) return 0;
  dest[0] = AUTOSCOPE_FILE_VERSION;
  dest[1] = len;
  memcpy(&dest[2], name, len);
  dest[2 + len] = beacon_mins & 0xFF;
  dest[3 + len] = beacon_mins >> 8;
  return 4 + len;
}

bool AutoScope::decodeFile(const uint8_t src[], int len, char name[AUTOSCOPE_MAX_NAME + 1],
                           uint16_t* beacon_mins) {
  name[0] = 0;
  *beacon_mins = AUTOSCOPE_BEACON_MINS;
  if (len < 2 || (src[0] != 1 && src[0] != AUTOSCOPE_FILE_VERSION)) return false;
  int n = src[1];
  int extra = src[0] == 1 ? 0 : 2;
  if (len != 2 + n + extra || !isValidName((const char*) &src[2], n)) return false;
  if (extra) {
    uint16_t mins = src[2 + n] | (src[3 + n] << 8);
    if (!validBeaconMins(mins)) return false;
    *beacon_mins = mins;
  }
  memcpy(name, &src[2], n);
  name[n] = 0;
  return true;
}

const AutoScopeHeard* AutoScopeTable::find(const uint8_t key_prefix[]) const {
  for (int i = 0; i < _count; i++) {
    if (memcmp(_entries[i].key_prefix, key_prefix, AUTOSCOPE_KEY_PREFIX) == 0) return &_entries[i];
  }
  return NULL;
}

void AutoScopeTable::put(const AutoScopeReply& reply, int8_t snr, uint32_t now) {
  AutoScopeHeard* e = (AutoScopeHeard*) find(reply.key_prefix);
  if (e == NULL) {
    if (_count < AUTOSCOPE_TABLE_SIZE) {
      e = &_entries[_count++];
    } else {
      e = &_entries[0];   // full: the one heard longest ago gives way
      for (int i = 1; i < _count; i++) {
        if (_entries[i].heard_at < e->heard_at) e = &_entries[i];
      }
    }
    memcpy(e->key_prefix, reply.key_prefix, AUTOSCOPE_KEY_PREFIX);
  }
  e->fp = reply.fp;
  e->snr = snr;
  e->heard_at = now;
  strcpy(e->name, reply.name);
}

static bool isFresh(const AutoScopeHeard& e, uint32_t now, uint32_t max_age) {
  return max_age == 0 || (now >= e.heard_at && now - e.heard_at <= max_age);
}

const AutoScopeHeard* AutoScope::chooseDomain(const AutoScopeTable& heard, uint16_t current_fp,
                                              uint32_t now, uint32_t max_age) {
  const AutoScopeHeard* best = NULL;
  int best_votes = 0, best_snr = 0;
  for (int i = 0; i < heard.count(); i++) {
    const AutoScopeHeard& e = heard.get(i);
    if (!isFresh(e, now, max_age)) continue;
    bool seen = false;   // count each fingerprint once, at its first fresh entry
    for (int j = 0; j < i && !seen; j++) seen = heard.get(j).fp == e.fp && isFresh(heard.get(j), now, max_age);
    if (seen) continue;
    int votes = 0, snr = 0;
    for (int j = i; j < heard.count(); j++) {
      const AutoScopeHeard& o = heard.get(j);
      if (o.fp == e.fp && isFresh(o, now, max_age)) { votes++; snr += o.snr; }
    }
    bool better;
    if (best == NULL || votes != best_votes) better = best == NULL || votes > best_votes;
    else if (best->fp == current_fp) better = false;
    else if (e.fp == current_fp) better = true;
    else if (snr != best_snr) better = snr > best_snr;
    else better = e.fp < best->fp;
    if (better) { best = &e; best_votes = votes; best_snr = snr; }
  }
  return best;
}

const AutoScopeHeard* AutoScope::toAdopt(bool learning, const AutoScopeTable& heard, uint16_t current_fp,
                                         uint32_t now, uint16_t blocked_fp) {
  if (!learning) return NULL;
  const AutoScopeHeard* e = chooseDomain(heard, current_fp, now, AUTOSCOPE_VOTE_SECS);
  return e != NULL && e->fp != current_fp && (blocked_fp == 0 || e->fp != blocked_fp) ? e : NULL;
}

bool AutoScope::learningActive(bool name_set, uint8_t state) {
  return state == AUTOSCOPE_DEFS_LEARNED || (state == AUTOSCOPE_DEFS_PINNED && !name_set);
}

bool AutoScope::silent(uint32_t now, uint32_t last_heard) {
  return now - last_heard >= AUTOSCOPE_SILENCE_SECS;   // unsigned: a wrapped clock counts as silence
}

bool AutoScope::missDrop(int misses, uint32_t now, uint32_t last_relay) {
  return misses >= AUTOSCOPE_MISS_LIMIT && last_relay != 0 && now >= last_relay
      && now - last_relay <= AUTOSCOPE_RELAY_RECENT_SECS;
}

bool AutoScope::validBeaconMins(long mins) {
  return mins == 0 || (mins >= AUTOSCOPE_BEACON_MIN_MINS && mins <= AUTOSCOPE_BEACON_MAX_MINS);
}

uint32_t AutoScope::beaconAtMillis(uint16_t mins, uint32_t rnd) {
  uint32_t half = (uint32_t) mins * 30000UL;   // mins/2 in milliseconds
  return half + rnd % (half + 1);
}

bool AutoScope::beaconSuppressed(int heard_same) {
  return heard_same >= AUTOSCOPE_BEACON_SUPPRESS;
}

int AutoScope::formatMismatch(const AutoScopeTable& heard, uint16_t own_fp, char dest[], int max_len,
                              uint32_t now, uint32_t max_age) {
  int len = 0;
  if (max_len > 0) dest[0] = 0;
  for (int i = 0; i < heard.count(); i++) {
    const AutoScopeHeard& e = heard.get(i);
    if (e.fp == own_fp || !isFresh(e, now, max_age)) continue;
    bool seen = false;   // one group per fingerprint, at its first fresh entry
    for (int j = 0; j < i && !seen; j++) seen = heard.get(j).fp == e.fp && isFresh(heard.get(j), now, max_age);
    if (seen) continue;
    int n = 0;
    for (int j = i; j < heard.count(); j++) {
      if (heard.get(j).fp == e.fp && isFresh(heard.get(j), now, max_age)) n++;
    }
    char part[AUTOSCOPE_MAX_NAME + 32];
    int plen = snprintf(part, sizeof(part), "%s%d neighbour%s declare%s %s", len > 0 ? ", " : "",
                        n, n == 1 ? "" : "s", n == 1 ? "s" : "", e.name);
    if (len + plen >= max_len) continue;   // does not fit
    memcpy(&dest[len], part, plen + 1);
    len += plen;
  }
  return len;
}
