#pragma once

#include <ctype.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>

#include "ForkText.h"
#include "SlidingBudget.h"

// Pure, dependency-free decisions behind the repeater's auto-reply. Factored out
// of examples/simple_repeater/AutoReply.cpp so the channel derivation, the
// per-sender cooldown and the trigger matching can be unit-tested on the host
// (see test/test_autoreply) rather than only over the air. The firmware keeps the
// state and does the I/O; every rule it applies is one of these functions.

// The channel is not configurable: it is this prefix plus the node's region code.
#ifndef AUTOREPLY_CHANNEL_PREFIX
  #define AUTOREPLY_CHANNEL_PREFIX  "#test-"
#endif

// Build the auto-reply channel name for a region: '#test-' plus the node's IATA
// code, folded to lower case because clients only accept lower-case channel
// names. Returns false, leaving 'out' empty, when the node has no region set:
// 'XXX' is the placeholder the MQTT topic router also treats as unconfigured, and
// without a region there is no per-region channel to answer on. Deriving the name
// rather than accepting one is what keeps every repeater off the mesh-wide
// '#test', where a reply from each of them would be spam.
static inline bool autoReplyDeriveChannel(const char* iata, char* out, size_t out_size) {
  if (out == NULL || out_size == 0) return false;
  out[0] = 0;
  if (!forkAlnumOfLength(iata, 3) || strcasecmp(iata, "XXX") == 0) return false;

  size_t prefix_len = strlen(AUTOREPLY_CHANNEL_PREFIX);
  if (prefix_len + strlen(iata) >= out_size) return false;

  memcpy(out, AUTOREPLY_CHANNEL_PREFIX, prefix_len);
  size_t i = 0;
  for (; iata[i]; i++) out[prefix_len + i] = tolower(iata[i]);
  out[prefix_len + i] = 0;
  return true;
}

// The bounds of an `autoreply.region` name. 25 is what a companion can add as a
// channel: '#test-' plus 25 plus the terminator fills its 32-byte channel name, so a
// longer region would name a channel no app could join.
#define AUTOREPLY_REGION_NAME_MIN  3
#define AUTOREPLY_REGION_NAME_MAX  25

// Fold an `autoreply.region` name to lower case into `out` and check its shape:
// groups of a-z0-9 joined by single hyphens ('se-jkp-mul'; not '-x', 'x-' or 'a--b'),
// 3-25 characters. A hashtag key is the hash of the exact name, so 'SE-JKP' would be
// another channel; folding here makes the stored name the one every client types,
// and the strict shape turns a typo into an error rather than a silent new channel.
// `min_len` is lower only for a national region, which may be a two-letter country.
static inline bool autoReplyRegionName(const char* in, char* out, size_t out_size,
                                       size_t min_len = AUTOREPLY_REGION_NAME_MIN) {
  if (out == NULL || out_size == 0) return false;
  out[0] = 0;
  if (in == NULL) return false;
  size_t len = strlen(in);
  if (len < min_len || len > AUTOREPLY_REGION_NAME_MAX || len >= out_size) {
    return false;
  }
  for (size_t i = 0; i < len; i++) {
    char c = (char)tolower((unsigned char)in[i]);
    bool ok = c == '-' ? i > 0 && i < len - 1 && in[i - 1] != '-'
                       : (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
    if (!ok) {
      out[0] = 0;
      return false;
    }
    out[i] = c;
  }
  out[len] = 0;
  return true;
}

// The channel an `autoreply.region` names: '#test-' plus the region. False, leaving
// `out` empty, for no region or one that is not a valid name -- a node whose region
// was stored by an older release, before the shape was enforced, answers on no
// region channel rather than on a channel nobody could add.
static inline bool autoReplyRegionChannel(const char* region, char* out, size_t out_size,
                                          size_t min_len = AUTOREPLY_REGION_NAME_MIN) {
  if (out == NULL || out_size == 0) return false;
  out[0] = 0;
  char name[AUTOREPLY_REGION_NAME_MAX + 1];
  if (!autoReplyRegionName(region, name, sizeof(name), min_len)) return false;
  size_t prefix_len = strlen(AUTOREPLY_CHANNEL_PREFIX);
  if (prefix_len + strlen(name) >= out_size) return false;
  memcpy(out, AUTOREPLY_CHANNEL_PREFIX, prefix_len);
  strcpy(&out[prefix_len], name);
  return true;
}

// What `set autoreply.region <arg>` does. `known` answers whether a folded name is in
// the node's region table: the name is also the scope every reply floods in, and a
// scope the node does not have would quietly fall back to the request's.
enum {
  AUTOREPLY_REGION_SET,          // `name` holds the folded name to store
  AUTOREPLY_REGION_CLEARED,      // an empty argument: no region channel, request scope
  AUTOREPLY_REGION_BAD_NAME,
  AUTOREPLY_REGION_NOT_IN_TABLE  // `name` holds the folded name, for the error
};

template <typename Known>
static inline int autoReplyRegionVerdict(const char* arg, char* name, size_t name_size,
                                         Known known) {
  if (arg == NULL || arg[0] == 0) {
    if (name != NULL && name_size > 0) name[0] = 0;
    return AUTOREPLY_REGION_CLEARED;
  }
  if (!autoReplyRegionName(arg, name, name_size)) return AUTOREPLY_REGION_BAD_NAME;
  return known(name) ? AUTOREPLY_REGION_SET : AUTOREPLY_REGION_NOT_IN_TABLE;
}

// The region table's entry for an `autoreply.region` name, whatever case the table
// spells it in: the name is stored folded, but `region put SE-JKP` keeps the capitals,
// and the scope must still be found. A '#' in front of a table name is ignored, as the
// table's own lookups do. `Map` is anything with getCount() and getByIdx(i)->name --
// RegionMap on the node, a small fake in the host suite. NULL when there is none.
template <typename Map>
static inline auto autoReplyFindRegion(const Map& map, const char* name)
    -> decltype(map.getByIdx(0)) {
  if (name == NULL || name[0] == 0) return NULL;
  for (int i = 0; i < map.getCount(); i++) {
    const char* n = map.getByIdx(i)->name;
    if (n[0] == '#') n++;
    if (strcasecmp(n, name) == 0) return map.getByIdx(i);
  }
  return NULL;
}

// The node's default scope as auto-reply reads it: the name `region default` set, without
// the '#' a table name may carry, or empty for none and for the wildcard -- a node that
// floods unscoped has no region of its own to answer for. The name keeps the table's
// spelling: it is also the scope a reply floods in, and repeaters forward only the exact
// name; the channel is folded from it separately (autoReplyRegionChannel).
static inline void autoReplyDefaultScope(const char* name, char* out, size_t out_size) {
  if (out == NULL || out_size == 0) return;
  out[0] = 0;
  if (name == NULL) return;
  if (name[0] == '#') name++;
  if (strcmp(name, "*") == 0 || strlen(name) >= out_size) return;
  strcpy(out, name);
}

// The region a node answers for when `autoreply.region` is not set: its `region home`, which
// the setup wizards set to the county, otherwise its default scope. A default of two letters
// is a country (`se`) or `eu`: repeaters flood their adverts in it so the whole country hears
// them, and a test channel that wide is no one's, so it names none. NULL when there is none.
static inline const char* autoReplyNodeRegion(const char* home, const char* default_scope) {
  if (home != NULL && home[0] == '#') home++;
  if (home != NULL && home[0] && strcmp(home, "*") != 0) return home;
  if (default_scope == NULL) return NULL;
  const char* name = default_scope[0] == '#' ? default_scope + 1 : default_scope;
  return strlen(name) > 2 ? default_scope : NULL;
}

// The region behind the test channel and the reply's scope: `autoreply.region` when it is
// set, otherwise the node's own region (autoReplyNodeRegion, through autoReplyDefaultScope).
// Empty when neither is set.
static inline const char* autoReplyEffectiveRegion(const char* own, const char* default_scope) {
  if (own != NULL && own[0]) return own;
  return default_scope != NULL ? default_scope : "";
}

// The two channels a node answers on, each empty when it answers nothing there:
// '#test-<region>', and while `legacy` is on '#test-<iata>' beside it, so probes and people
// still on the IATA channel keep their answers through the move to region channels
// (operator 2026-11-14). A request arrives on one channel and is answered on that one: a
// probe draws one reply per node, and only a probe sent on both channels draws two. A
// region spelled like the IATA code is one channel, and is answered once.
static inline void autoReplyChannelNames(const char* region, const char* iata, bool legacy,
                                         char* region_out, char* legacy_out, size_t out_size) {
  autoReplyRegionChannel(region, region_out, out_size);
  if (!legacy || !autoReplyDeriveChannel(iata, legacy_out, out_size)
      || strcmp(legacy_out, region_out) == 0) {
    legacy_out[0] = 0;
  }
}

// ---- the national lane --------------------------------------------------------
//
// A third channel beside the region's and the legacy one: '#test-<national>', where the
// national region is found in the node's own region table, so a mesh in another country
// gets its own ('no-osl' -> '#test-no') and no country code is written here. The rule:
//
//  1. the topmost parent of the home region whose name the home region starts with --
//     'se' for 'se-jkp' and 'se0680', and not 'eu' in a '* > eu > se > se-jkp' tree;
//  2. otherwise the home region's first label ('se' for 'se-jkp'), when a region of that
//     name is in the table -- a flat table, where every region hangs under '*';
//  3. otherwise none.
//
// The result is always shorter than the home region, so a node whose home is the country
// itself has no second lane: it already answers on that channel. It is a table name, since
// it is also the scope a national reply floods in.

// `set autoreply.national auto|off|<region>`, as stored.
enum {
  AUTOREPLY_NATIONAL_AUTO = 0,
  AUTOREPLY_NATIONAL_OFF,
  AUTOREPLY_NATIONAL_NAMED,
};

// Where the national region came from, for the replies that show it.
enum {
  AUTOREPLY_NATIONAL_NONE = 0,
  AUTOREPLY_NATIONAL_FROM_TREE,
  AUTOREPLY_NATIONAL_FROM_LABEL,
  AUTOREPLY_NATIONAL_FROM_SETTING,
};

// A country code is two letters, one fewer than a region channel may have.
#define AUTOREPLY_NATIONAL_NAME_MIN 2

static inline const char* autoReplyNationalSourceName(int source) {
  switch (source) {
    case AUTOREPLY_NATIONAL_FROM_TREE:    return "region tree";
    case AUTOREPLY_NATIONAL_FROM_LABEL:   return "first label";
    case AUTOREPLY_NATIONAL_FROM_SETTING: return "autoreply.national";
    default:                              return "none";
  }
}

// The table entry with this id, or NULL. `Map` as for autoReplyFindRegion, whose entries
// also carry `id` and `parent`.
template <typename Map>
static inline auto autoReplyRegionById(const Map& map, uint16_t id) -> decltype(map.getByIdx(0)) {
  for (int i = 0; i < map.getCount(); i++) {
    if (map.getByIdx(i)->id == id) return map.getByIdx(i);
  }
  return NULL;
}

// The national region for `home` by the rule above, copied into `out` as the table spells
// it, without a leading '#'. Returns the AUTOREPLY_NATIONAL_FROM_* it came from, or NONE.
template <typename Map>
static inline int autoReplyNationalRegion(const Map& map, const char* home, char* out,
                                          size_t out_size) {
  if (out == NULL || out_size == 0) return AUTOREPLY_NATIONAL_NONE;
  out[0] = 0;
  if (home == NULL) return AUTOREPLY_NATIONAL_NONE;
  if (home[0] == '#') home++;
  const size_t home_len = strlen(home);
  if (home_len == 0) return AUTOREPLY_NATIONAL_NONE;

  const char* found = NULL;
  int source = AUTOREPLY_NATIONAL_NONE;
  // Bounded by the table's size, so a damaged table whose parents loop still ends.
  auto e = autoReplyFindRegion(map, home);
  for (int steps = 0; e != NULL && e->parent != 0 && steps < map.getCount(); steps++) {
    e = autoReplyRegionById(map, e->parent);
    if (e == NULL) break;
    const char* n = e->name[0] == '#' ? e->name + 1 : e->name;
    size_t len = strlen(n);
    if (len > 0 && len < home_len && strncasecmp(home, n, len) == 0) {
      found = n;                         // walking up, so the last match is the topmost
      source = AUTOREPLY_NATIONAL_FROM_TREE;
    }
  }
  if (found == NULL) {
    const char* dash = strchr(home, '-');
    for (int i = 0; dash != NULL && dash > home && i < map.getCount(); i++) {
      const char* n = map.getByIdx(i)->name;
      if (n[0] == '#') n++;
      if (strlen(n) == (size_t)(dash - home) && strncasecmp(n, home, dash - home) == 0) {
        found = n;
        source = AUTOREPLY_NATIONAL_FROM_LABEL;
        break;
      }
    }
  }
  if (found == NULL || strlen(found) >= out_size) return AUTOREPLY_NATIONAL_NONE;
  strcpy(out, found);
  return source;
}

// The national region under the node's setting: none when off, the stored name when one
// was set, and the rule above for auto.
template <typename Map>
static inline int autoReplyNationalFor(uint8_t setting, const char* named, const Map& map,
                                       const char* home, char* out, size_t out_size) {
  if (out == NULL || out_size == 0) return AUTOREPLY_NATIONAL_NONE;
  out[0] = 0;
  if (setting == AUTOREPLY_NATIONAL_OFF) return AUTOREPLY_NATIONAL_NONE;
  if (setting == AUTOREPLY_NATIONAL_NAMED) {
    if (named == NULL || named[0] == 0 || strlen(named) >= out_size) {
      return AUTOREPLY_NATIONAL_NONE;
    }
    strcpy(out, named);
    return AUTOREPLY_NATIONAL_FROM_SETTING;
  }
  return autoReplyNationalRegion(map, home, out, out_size);
}

// '#test-<national>', empty when there is no national region, or when it is a channel the
// node already answers on (the region's or the legacy one): one channel, answered once.
static inline void autoReplyNationalChannel(const char* national, const char* region_channel,
                                            const char* legacy_channel, char* out,
                                            size_t out_size) {
  if (!autoReplyRegionChannel(national, out, out_size, AUTOREPLY_NATIONAL_NAME_MIN)) return;
  if (strcmp(out, region_channel) == 0 || strcmp(out, legacy_channel) == 0) out[0] = 0;
}

// What `set autoreply.national <arg>` does. `auto` and `off` set `setting` alone; anything
// else is a region name, folded into `name`, which must be in the table because it is also
// the scope a national reply floods in. Returns an AUTOREPLY_REGION_* verdict; CLEARED is
// never one, since an empty argument names nothing and is BAD_NAME.
template <typename Known>
static inline int autoReplyNationalVerdict(const char* arg, uint8_t* setting, char* name,
                                           size_t name_size, Known known) {
  if (name != NULL && name_size > 0) name[0] = 0;
  if (arg == NULL) return AUTOREPLY_REGION_BAD_NAME;
  if (strcasecmp(arg, "auto") == 0 || strcasecmp(arg, "off") == 0) {
    *setting = tolower((unsigned char)arg[0]) == 'a' ? AUTOREPLY_NATIONAL_AUTO
                                                     : AUTOREPLY_NATIONAL_OFF;
    return AUTOREPLY_REGION_SET;
  }
  if (!autoReplyRegionName(arg, name, name_size, AUTOREPLY_NATIONAL_NAME_MIN)) {
    return AUTOREPLY_REGION_BAD_NAME;
  }
  if (!known(name)) return AUTOREPLY_REGION_NOT_IN_TABLE;
  *setting = AUTOREPLY_NATIONAL_NAMED;
  return AUTOREPLY_REGION_SET;
}

// The legacy switch as the CLI shows it. A build without the Observer bridge has no
// region code, so there is no '#test-<iata>' to answer on: the switch is still kept,
// so a node flashed back to an Observer build finds it as it left it, but here it does
// nothing, and the reply says so rather than reading "on".
static inline const char* autoReplyLegacyState(bool legacy, bool have_iata) {
  if (!legacy) return "off";
  return have_iata ? "on" : "on, inert: no MQTT";
}

// The channels whose one-byte hash is `hash`, as indices into `hashes`, up to `max`; a
// channel whose name is empty answers nothing and is skipped. A one-byte hash collides
// one time in 256 -- `#test-vst` and `#test-se-u` are both 0x0B -- and the mesh tries every
// candidate's key until one decrypts, so every match must be offered, not the first.
static inline int autoReplyMatchingChannels(const uint8_t* hashes, const bool* ready, int n,
                                            uint8_t hash, int* out, int max) {
  int found = 0;
  for (int i = 0; i < n && found < max; i++) {
    if (ready[i] && hashes[i] == hash) out[found++] = i;
  }
  return found;
}

// A sender that was recently answered. The firmware holds a fixed ring of these,
// so one person retrying cannot spend everyone else's share of the global limit.
struct AutoReplySender {
  uint32_t id;
  uint32_t last_reply;
};

// FNV-1a over the case-folded name, so 'Louie' and 'louie' are one sender. The
// name prefix of a group text is the only sender identity the packet carries.
static inline uint32_t autoReplySenderId(const char* name, size_t len) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < len; i++) {
    h ^= (uint8_t)tolower(name[i]);
    h *= 16777619u;
  }
  return h;
}

// how many replies this repeater will send in total, per AUTOREPLY_WINDOW_SECS
#define AUTOREPLY_MAX_REPLIES 10
// how long one sender must wait before being answered again
#define AUTOREPLY_WINDOW_SECS 300
// Senders remembered for the per-sender cooldown; the oldest entry is evicted.
//
// This used to be sized above AUTOREPLY_MAX_REPLIES "so a sender can never be evicted
// while still cooling down", and that stopped being true on 2026-09-20: a sender
// cycling correlation ids now occupies one entry per id and can churn the whole table,
// which costs everyone else their cooldown. What it cannot do is raise the number of
// replies that leave -- the per-node budget over its window is what bounds a flood, and
// AStreamOfFreshIdsIsBoundedByTheNodesOwnBudget is the test that says so.
#define AUTOREPLY_MAX_SENDERS 16

// The cooldown keys on who asked *and what they asked*. A `test <id>` carrying an id
// the sender has not used before is a new question, not a repeat of the last one, so it
// is answered inside the 300 s window; a bare `test` and a repeat of the same id are
// unchanged, which is what keeps the nightly probe -- always bare -- behaving exactly as
// it did. Operator decision 2026-09-20.
//
// The cooldown is also a flood guard, and this deliberately opens it, so what bounds a
// sender cycling ids is the per-node reply budget over its window -- and that budget had
// to stop being a fixed window first (SlidingBudget.h), or ten replies just before a
// boundary and ten just after would have been twenty in two seconds.
static inline uint32_t autoReplyRequestId(uint32_t sender_id, const char* id, size_t id_len) {
  if (id == NULL) return sender_id;   // a zero-length id falls out of the loop below
  uint32_t h = sender_id;
  for (size_t i = 0; i < id_len; i++) {
    h ^= (uint8_t)tolower((unsigned char)id[i]);
    h *= 16777619u;
  }
  return h;
}

// The same hash over a public key, for a private request: the packet names its
// sender by key, which nobody else can type, so the cooldown is charged to the key
// and not to a display name. Bytes are hashed as they are -- folding is for text.
static inline uint32_t autoReplyKeyId(const uint8_t* key, size_t len) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < len; i++) {
    h ^= key[i];
    h *= 16777619u;
  }
  return h;
}

// Charge a reply to 'id' against the per-sender cooldown. Returns false while that
// sender is still inside its window; otherwise records the reply and returns true.
// A sender not in the ring takes the next slot, evicting the oldest entry.
static inline bool autoReplySenderAllowed(AutoReplySender* senders, uint8_t count,
                                          uint8_t& next_slot, uint32_t id, uint32_t now,
                                          uint32_t window_secs) {
  if (senders == NULL || count == 0) return true;

  for (uint8_t i = 0; i < count; i++) {
    if (senders[i].id == id) {
      // A clock stepped back (NTP or GPS correcting one set ahead) is no reason to refuse.
      if (now >= senders[i].last_reply && now - senders[i].last_reply < window_secs) return false;
      senders[i].last_reply = now;
      return true;
    }
  }

  senders[next_slot % count].id = id;
  senders[next_slot % count].last_reply = now;
  next_slot = (next_slot + 1) % count;
  return true;
}

// The budgets one channel's requests spend: the per-sender cooldown ring and the
// channel's share of replies. Each channel has its own, so a test sent on both the
// region's channel and the legacy one is two requests, and neither spends the other's.
struct AutoReplyBudgets {
  SlidingBudget limiter;
  AutoReplySender senders[AUTOREPLY_MAX_SENDERS];
  uint8_t next_sender;

  AutoReplyBudgets() : limiter(AUTOREPLY_MAX_REPLIES, AUTOREPLY_WINDOW_SECS), next_sender(0) {
    memset(senders, 0, sizeof(senders));
  }
};

// ---- the legacy channel's hint (lou-22) --------------------------------------
//
// A request on '#test-<iata>' is answered as before, and the same reply also names the
// region's own channel, so whoever still tests on the old one learns where to go:
// "... 2h AA,BB - use #test-se-jkp". It is part of the reply, never a second transmission.
//
// On by default and for every older config; `set autoreply.hint off` ends it without a
// flashing round. Operator 2026-12-03.
#define AUTOREPLY_HINT_DEF      true
// One sender is told at most once in this long; their other replies stay as they were.
#define AUTOREPLY_HINT_SECS     86400UL
// Senders remembered as told. RAM only: a reboot forgets, and a seventeenth sender in a
// day evicts the oldest, who is then told once more. Neither adds a transmission.
#define AUTOREPLY_HINT_SENDERS  16
#define AUTOREPLY_HINT_LEAD     " - use "

// Whether a reply on this lane may carry the hint at all: the switch is on, the request
// came in on the legacy channel, and there is a region channel to name. A node with no
// region has no new channel and says nothing.
static inline bool autoReplyHintWanted(bool hint, bool legacy_lane, const char* region_channel) {
  return hint && legacy_lane && region_channel != NULL && region_channel[0] != 0;
}

// Whether the whole hint fits after `text` in a buffer of `size`. The hint goes in whole
// or not at all: half a channel name would send people to a channel that does not exist.
static inline bool autoReplyHintFits(const char* text, size_t size, const char* region_channel) {
  if (text == NULL || region_channel == NULL) return false;
  return strlen(text) + strlen(AUTOREPLY_HINT_LEAD) + strlen(region_channel) + 1 <= size;
}

// The hint as `get autoreply.hint` shows it: the switch, and why it does nothing when
// it is on with nothing to do.
static inline const char* autoReplyHintState(bool hint, bool legacy_channel, bool region_channel) {
  if (!hint) return "off";
  if (!legacy_channel) return "on, inert: no legacy channel";
  return region_channel ? "on" : "on, inert: no region channel to name";
}

// Appends the hint to a built reply when every rule allows it, and returns whether it
// did. `now_secs` is a monotonic clock, not the wall clock, which the mesh or the app can
// step. A sender is charged only when the hint really goes out, so a reply too long to
// carry it does not spend their day.
static inline bool autoReplyAddHint(char* text, size_t size, bool hint, bool legacy_lane,
                                    const char* region_channel, AutoReplySender* told,
                                    uint8_t count, uint8_t& next_told, uint32_t sender_id,
                                    uint32_t now_secs) {
  if (!autoReplyHintWanted(hint, legacy_lane, region_channel)) return false;
  if (!autoReplyHintFits(text, size, region_channel)) return false;
  if (!autoReplySenderAllowed(told, count, next_told, sender_id, now_secs,
                              AUTOREPLY_HINT_SECS)) return false;
  strcat(text, AUTOREPLY_HINT_LEAD);
  strcat(text, region_channel);
  return true;
}

// A correlation id is exactly this many hex characters. Fixed rather than ranged
// so the reply budget can be reasoned about, and so a half-typed id is a
// non-trigger rather than a shorter id.
#define AUTOREPLY_ID_LEN  8

// How a request asks to be answered. A requester picks one with a single letter
// after the id; a request that names none takes the node's configured default,
// which is what AUTOREPLY_MODE_DEFAULT stands for in a parsed request.
//
// FLOOD is the reply every node makes today, a group text flooded on the channel.
// PRIVATE and DIRECT are a text message addressed to the requester alone -- the
// first flooded so it finds them wherever they are, the second sent down a known
// return path. SILENT asks for no reply at all: the node still hears the request
// and its observer uplink still reports it, so a probe that wants only "who heard
// me" costs the mesh nothing but its own transmission.
enum {
  AUTOREPLY_MODE_DEFAULT = 0,
  AUTOREPLY_MODE_FLOOD,
  AUTOREPLY_MODE_PRIVATE,
  AUTOREPLY_MODE_DIRECT,
  AUTOREPLY_MODE_SILENT,
};

// A reply slot, assigned by the operator over the control plane. Slots exist so the
// repeaters that answer one request take the air one after another instead of drawing
// random waits that sometimes coincide: two nodes in distinct slots cannot collide,
// where two random draws collide at the birthday rate -- 34% across fifteen nodes.
//
// 0 means unassigned, and it is the default. An unassigned node derives a slot from
// its own public key instead (see autoReplySlotFromKey), so a mesh where nobody hands
// out slots still spreads its replies evenly and needs no configuration at all. That
// is the difference the assignment buys: unassigned is as good as random, assigned is
// collision-free.
#define AUTOREPLY_SLOT_UNASSIGNED 0
#define AUTOREPLY_SLOT_MAX        64

// True for a value an operator may set. The upper bound is the widest slot count the
// firmware will accept rather than the count in use, which is a separate setting: a
// slot above the current count is not wrong, only unused until the count grows.
static inline bool autoReplySlotValid(long slot) {
  return slot >= 0 && slot <= AUTOREPLY_SLOT_MAX;
}

// What a stored byte means when it is read back. A value outside the range is a
// truncated or corrupt config file, and unassigned is the safe reading of it: the node
// falls back to its key-derived slot, which is always a legal one. Refusing to answer,
// or answering at slot 0 as though assigned, would both be worse -- the first silences
// a node the mesh is trying to measure, the second puts it on top of whoever holds it.
static inline uint8_t autoReplyStoredSlot(uint8_t stored) {
  return autoReplySlotValid(stored) ? stored : (uint8_t)AUTOREPLY_SLOT_UNASSIGNED;
}

// How many slots the window is divided into, unless the operator says otherwise.
// Sixteen covers the fifteen repliers JKG has today with room for growth, and divides
// a 110 s window into ~6.9 s slots -- wider than one reply's own flood footprint.
#define AUTOREPLY_SLOTS_DEF 16
#define AUTOREPLY_SLOTS_MIN 1
#define AUTOREPLY_SLOTS_MAX AUTOREPLY_SLOT_MAX

// A slot is not used raw: it is rotated by the day, so the same node does not answer
// first every single test for the rest of its life. Adding one offset to every node is
// a rotation of the whole order, so distinct slots stay distinct -- which is the
// property the whole scheme rests on, and which picking a per-node offset would break.
//
// The offset changes at midnight and holds for the whole day (operator, 2026-09-19):
// an order that reshuffles per request is fairer still, but nobody watching a test can
// anticipate it, and a human tester should be able to. A node whose clock has not
// synced passes day 0 and lands on a legal ordering rather than refusing to answer.
static inline uint8_t autoReplyRotatedSlot(uint8_t index, uint8_t slots, uint32_t day) {
  if (slots == 0) return 0;
  return (uint8_t)(((uint32_t)index + day) % slots);
}

// The slot a node uses when nobody has assigned it one -- which is every node on a
// mesh with no orchestration behind it. Flash the firmware, configure nothing, and
// replies still spread across the window instead of landing together.
//
// **This is not as good as an assignment, and it is not meant to be.** A key byte is
// effectively a uniform draw, so two unassigned nodes share a slot at the birthday
// rate: about a third of the time across fifteen nodes at sixteen slots. What it buys
// over a plain random wait is that the spread is even and bounded, and that the choice
// is *predictable* -- the same node picks the same slot all day, and an observer who
// knows the key and the date can say which. An orchestrated mesh hands out slots and
// gets no collisions at all; that is the difference the assignment is worth.
//
// The byte is chosen by the day rather than by the request, so an unassigned node is
// as stable through a day as an assigned one. `key_len` is passed in rather than
// assuming 32, because this header knows nothing about MeshCore's key sizes.
static inline uint8_t autoReplySlotFromKey(const uint8_t* key, size_t key_len,
                                           uint8_t slots, uint32_t day) {
  if (key == NULL || key_len == 0 || slots == 0) return 0;
  return (uint8_t)(key[day % key_len] % slots);
}

// The window, in seconds after the request, that all replies land inside.
//
// The start clears the request's own flood -- each hop costs up to ~1.35 s of
// retransmit delay plus airtime -- and clears the ~9 s in which nodes on the released
// firmware answer, since a mesh runs mixed builds for months. The end is where the
// project's "a repeater may wait 5-10 minutes" budget is spent, bounded here by what the
// test system records: a reply arriving after the capture closes reads as never
// delivered, which is the one failure this project must not manufacture.
#define AUTOREPLY_WINDOW_START_DEF 10
#define AUTOREPLY_WINDOW_END_DEF   120
#define AUTOREPLY_WINDOW_MAX       600

// A window needs room for every slot to hold a reply and its guards, and the bound is
// arithmetic rather than taste. Two nodes in adjacent slots are separated by their two
// guards, an eighth of a slot each, so the clear air between them is width/4. That has
// to exceed one reply's airtime -- ~0.9 s for a 97-byte reply at SF8/BW62.5/CR4:8 --
// which puts the floor at 3.6 s and rounds to 4.
//
// The measurement agrees: 48 slots in a 110 s window is 2.3 s each, and there even
// assigned nodes collide (planning/firmware/slot-collisions-measured.md). This suite
// caught the constant when it was set to 2 by hand.
#define AUTOREPLY_SLOT_MIN_SECS 4

static inline bool autoReplyWindowValid(long start_s, long end_s, uint8_t slots) {
  if (start_s < 0 || end_s <= start_s || end_s > AUTOREPLY_WINDOW_MAX) return false;
  if (slots == 0) return false;
  return (end_s - start_s) / (long)slots >= AUTOREPLY_SLOT_MIN_SECS;
}

static inline bool autoReplySlotsValid(long slots, long start_s, long end_s) {
  if (slots < AUTOREPLY_SLOTS_MIN || slots > AUTOREPLY_SLOTS_MAX) return false;
  return autoReplyWindowValid(start_s, end_s, (uint8_t)slots);
}

// The day number the rotation turns on, from the node's own clock.
//
// A clock that was never set is not near zero: an nRF52 or STM32 starts at 15 May 2024 and
// an ESP32 at 1 March 2026, and both count up, so taken as real they give every such node
// a day of its own and the rotation falls apart. Any clock before the build of lou-21 was
// never set, and reads as day 0: every unsynced node agrees on day 0 *and* on the
// rotation, which is fine, as they are distinct slots regardless.
#define AUTOREPLY_EPOCH_SANE 1793491200UL   // 2026-11-01, before lou-21 was built
#define AUTOREPLY_SECS_PER_DAY 86400UL

static inline uint32_t autoReplyDayNumber(uint32_t epoch_secs) {
  if (epoch_secs < AUTOREPLY_EPOCH_SANE) return 0;
  return epoch_secs / AUTOREPLY_SECS_PER_DAY;
}

// Which slot index this node answers in: its assignment when it has one, and the
// key-derived slot when it does not. Assigned slots are 1-based as the operator types
// them, so slot 1 is index 0 and no assignment can silently mean "the first slot".
static inline uint8_t autoReplySlotIndex(uint8_t assigned, const uint8_t* key,
                                         size_t key_len, uint8_t slots, uint32_t day) {
  if (slots == 0) return 0;
  if (assigned == AUTOREPLY_SLOT_UNASSIGNED) {
    return autoReplySlotFromKey(key, key_len, slots, day);
  }
  return (uint8_t)((assigned - 1) % slots);
}

// Where in the window a rotated slot sits, in milliseconds after the request.
//
// The window runs from `start_ms` to `end_ms` and is cut into `slots` equal pieces. A
// reply leaves in the middle of its own piece: a guard of an eighth at each edge keeps
// two neighbours apart even though they hear the request at different moments -- each
// hop adds up to ~1.35 s of retransmit delay plus airtime, so slot edges smear across
// the mesh. `entropy` fills the jittered middle; any source will do, and the firmware
// passes the radio's RNG.
//
// Jitter is deliberately not the whole slot. Without a guard the scheme would spread
// the *average* while still letting neighbours touch at the edges, which is the thing
// a collision-free order is for.
static inline uint32_t autoReplySlotDelayMs(uint8_t rotated, uint8_t slots,
                                            uint32_t start_ms, uint32_t end_ms,
                                            uint32_t entropy) {
  if (slots == 0 || end_ms <= start_ms) return start_ms;
  const uint32_t width = (end_ms - start_ms) / slots;
  const uint32_t guard = width / 8;
  const uint32_t base = start_ms + (uint32_t)rotated * width + guard;
  const uint32_t jitter_span = width - 2 * guard;
  return jitter_span ? base + (entropy % jitter_span) : base;
}

// ---- the stored config, as bytes ---------------------------------------------
//
// The layout lives here rather than in AutoReply.cpp so the host suite can test it.
// AutoReply.cpp needs a filesystem and the suite has none, and that gap had grown to
// seven file versions resting on nothing but a target compile. load() and save() now
// read and write one buffer and call these.
//
//   v1  name[32] hops                       the channel was named, not derived
//   v2  enabled hops
//   v3  enabled hops direct_flood
//   v4  ... retired region[32]              `retired` was autoreply.delay
//   v5  ... mode
//   v6  ... private
//   v7  ... slot window_start(LE16) window_end(LE16) slots
//   v8  ... legacy                          from ar-12 region[] also names the channel
//   v9  ... national national_name[32]      lou-19, the national lane
//   v10 ... hint                            lou-22, the legacy channel names the new one
//
// Append-only from v4: a later version adds fields after the ones before it, never
// between them, so a file written by *newer* firmware is read by the fields this one
// knows and the rest ignored. That is what stops a rollback switching the feature off
// in silence.
#ifndef AUTOREPLY_MAX_REGION
  #define AUTOREPLY_MAX_REGION 31
#endif
#define AUTOREPLY_CONFIG_VERSION   10
#define AUTOREPLY_CONFIG_MAX_BYTES 96
// Whether a `test` addressed privately to this node is answered at all. **On** since
// 2026-09-20 (operator): "when someone messages the repeater in private the answer should
// be in private." It was off, so a private request got nothing back -- which reads from
// the outside exactly like a dead repeater, the failure the flood reply already exists to
// avoid. The answer was always private when it came; only the switch was shut.
//
// Turning it on widens nothing a stranger can provoke: a private request is still charged
// to the requester's key by the per-key cooldown, still spends the same per-node reply
// budget as every other reply, and still gets nothing without a key to address.
//
// A node with a stored config keeps whatever it stored, so this reaches a node on a fresh
// flash or after an erase. A node upgrading from a config older than v6 -- which has no
// field for it -- takes the new default, because a field the file does not carry keeps
// the default, and that is now on.
#define AUTOREPLY_PRIVATE_DEF      true

#define AUTOREPLY_HOPS_DEF         8

// Whether the node also answers on '#test-<iata>', the channel every release before
// ar-12 answered on. On by default and for every older config, so an upgrade never
// silences a node: the region's own channel is added beside the old one, and the
// old one goes only when a region switches it off in one planned change.
#define AUTOREPLY_LEGACY_DEF       true

// Whether the node answers on '#test-<national>' too. Auto (on) by default and for every
// older config (operator 2026-11-17): the lane is found from the region table, and
// `set autoreply.national off` ends it without a flashing round.
#define AUTOREPLY_NATIONAL_DEF     AUTOREPLY_NATIONAL_AUTO

struct AutoReplyStoredConfig {
  bool enabled;
  uint8_t hops;
  bool direct_flood;
  char region[AUTOREPLY_MAX_REGION + 1];
  uint8_t mode;
  bool priv;
  uint8_t slot;
  uint16_t window_start;
  uint16_t window_end;
  uint8_t slots;
  bool legacy;
  uint8_t national;
  char national_name[AUTOREPLY_MAX_REGION + 1];
  bool hint;
};

static inline void autoReplyConfigDefaults(AutoReplyStoredConfig* c) {
  memset(c, 0, sizeof(*c));
  c->hops = AUTOREPLY_HOPS_DEF;
  c->priv = AUTOREPLY_PRIVATE_DEF;
  c->direct_flood = true;
  c->mode = AUTOREPLY_MODE_FLOOD;
  c->slot = AUTOREPLY_SLOT_UNASSIGNED;
  c->window_start = AUTOREPLY_WINDOW_START_DEF;
  c->window_end = AUTOREPLY_WINDOW_END_DEF;
  c->slots = AUTOREPLY_SLOTS_DEF;
  c->legacy = AUTOREPLY_LEGACY_DEF;
  c->national = AUTOREPLY_NATIONAL_DEF;
  c->hint = AUTOREPLY_HINT_DEF;
}

// Reads a stored config of any version into `out`, which should hold the defaults on
// entry: a field the file does not carry keeps whatever was there. Returns false for
// an empty buffer or a version this has never heard of, leaving `out` untouched.
//
// A short file stops where it runs out rather than reading past the end; whatever was
// not reached keeps its default. The file.read() calls this replaced would have left
// those fields holding whatever the constructor put there, which came to the same
// thing by luck rather than by design.
static inline bool autoReplyConfigDecode(const uint8_t* buf, size_t len,
                                         AutoReplyStoredConfig* out) {
  if (buf == NULL || out == NULL || len < 1) return false;
  const uint8_t ver = buf[0];
  size_t at = 1;
  #define AR_HAS(n) (at + (n) <= len)

  if (ver >= 4) {
    if (AR_HAS(1)) out->enabled = buf[at++] != 0;
    if (AR_HAS(1)) out->hops = buf[at++];
    if (AR_HAS(1)) out->direct_flood = buf[at++] != 0;
    if (AR_HAS(1)) at++;                                   // the retired delay byte
    if (AR_HAS(sizeof(out->region))) {
      memcpy(out->region, &buf[at], sizeof(out->region));
      at += sizeof(out->region);
    }
    out->region[sizeof(out->region) - 1] = 0;
    if (ver >= 5 && AR_HAS(1)) out->mode = buf[at++];
    if (ver >= 6 && AR_HAS(1)) out->priv = buf[at++] != 0;
    if (ver >= 7 && AR_HAS(6)) {
      out->slot = buf[at++];
      out->window_start = (uint16_t)(buf[at] | (buf[at + 1] << 8)); at += 2;
      out->window_end = (uint16_t)(buf[at] | (buf[at + 1] << 8)); at += 2;
      out->slots = buf[at++];
    }
    if (ver >= 8 && AR_HAS(1)) out->legacy = buf[at++] != 0;
    if (ver >= 9 && AR_HAS(1 + sizeof(out->national_name))) {
      out->national = buf[at++];
      memcpy(out->national_name, &buf[at], sizeof(out->national_name));
      at += sizeof(out->national_name);
    }
    out->national_name[sizeof(out->national_name) - 1] = 0;
    if (ver >= 10 && AR_HAS(1)) out->hint = buf[at++] != 0;
    // A setting this version does not know, or a name the setting needs and lacks, is a
    // damaged file, and takes the default.
    if (out->national > AUTOREPLY_NATIONAL_NAMED
        || (out->national == AUTOREPLY_NATIONAL_NAMED && out->national_name[0] == 0)) {
      out->national = AUTOREPLY_NATIONAL_DEF;
    }
    // Only a standing mode is stored; anything else is a damaged file and takes the
    // reply every node sends today.
    if (out->mode != AUTOREPLY_MODE_PRIVATE && out->mode != AUTOREPLY_MODE_DIRECT) {
      out->mode = AUTOREPLY_MODE_FLOOD;
    }
    out->slot = autoReplyStoredSlot(out->slot);
    // A window that cannot hold its slots would put every repeater in range on one
    // instant -- the thing slots exist to prevent -- so all three fall back together.
    if (!autoReplySlotsValid(out->slots, out->window_start, out->window_end)) {
      out->window_start = AUTOREPLY_WINDOW_START_DEF;
      out->window_end = AUTOREPLY_WINDOW_END_DEF;
      out->slots = AUTOREPLY_SLOTS_DEF;
    }
  } else if (ver == 3) {
    if (AR_HAS(1)) out->enabled = buf[at++] != 0;
    if (AR_HAS(1)) out->hops = buf[at++];
    if (AR_HAS(1)) out->direct_flood = buf[at++] != 0;
  } else if (ver == 2) {
    if (AR_HAS(1)) out->enabled = buf[at++] != 0;
    if (AR_HAS(1)) out->hops = buf[at++];
  } else if (ver == 1) {
    // v1 named the channel to switch the feature on, so a node that had one named
    // wanted it on. The name itself is dropped: it is derived now.
    if (AR_HAS(32)) { out->enabled = buf[at] != 0; at += 32; }
    if (AR_HAS(1)) out->hops = buf[at++];
  } else {
    return false;
  }
  #undef AR_HAS
  return true;
}

// Writes the current version. Returns the bytes written, or 0 if `size` is too small.
static inline size_t autoReplyConfigEncode(const AutoReplyStoredConfig* c, uint8_t* buf,
                                           size_t size) {
  const size_t need = 1 + 4 + sizeof(c->region) + 1 + 1 + 6 + 1 + 1 + sizeof(c->national_name)
                      + 1;
  if (c == NULL || buf == NULL || size < need) return 0;
  size_t at = 0;
  buf[at++] = AUTOREPLY_CONFIG_VERSION;
  buf[at++] = c->enabled ? 1 : 0;
  buf[at++] = c->hops;
  buf[at++] = c->direct_flood ? 1 : 0;
  buf[at++] = 0;                                 // was autoreply.delay; keeps its place
  memcpy(&buf[at], c->region, sizeof(c->region)); at += sizeof(c->region);
  buf[at++] = c->mode;
  buf[at++] = c->priv ? 1 : 0;
  buf[at++] = c->slot;
  buf[at++] = (uint8_t)(c->window_start & 0xFF); buf[at++] = (uint8_t)(c->window_start >> 8);
  buf[at++] = (uint8_t)(c->window_end & 0xFF);   buf[at++] = (uint8_t)(c->window_end >> 8);
  buf[at++] = c->slots;
  buf[at++] = c->legacy ? 1 : 0;
  buf[at++] = c->national;
  memcpy(&buf[at], c->national_name, sizeof(c->national_name)); at += sizeof(c->national_name);
  buf[at++] = c->hint ? 1 : 0;
  return at;
}

// The letter a requester types, either case. Anything else is DEFAULT, which the
// trigger parser treats as "not a mode token" rather than as a choice.
static inline uint8_t autoReplyModeFromLetter(char c) {
  switch (tolower((unsigned char)c)) {
    case 'f': return AUTOREPLY_MODE_FLOOD;
    case 'p': return AUTOREPLY_MODE_PRIVATE;
    case 'd': return AUTOREPLY_MODE_DIRECT;
    case 's': return AUTOREPLY_MODE_SILENT;
    default:  return AUTOREPLY_MODE_DEFAULT;
  }
}

// The letter for a mode, for a probe this node originates; 0 for DEFAULT, which
// names nothing and so has no letter to send.
static inline char autoReplyModeLetter(uint8_t mode) {
  switch (mode) {
    case AUTOREPLY_MODE_FLOOD:   return 'F';
    case AUTOREPLY_MODE_PRIVATE: return 'P';
    case AUTOREPLY_MODE_DIRECT:  return 'D';
    case AUTOREPLY_MODE_SILENT:  return 'S';
    default:                     return 0;
  }
}

// A group text, split into who sent it and whether it asked for a reply. 'sender',
// 'message' and 'id' point into the text buffer passed to autoReplyParseRequest().
struct AutoReplyRequest {
  bool is_trigger;
  const char* sender;
  size_t sender_len;
  const char* message;
  const char* id;        // NULL for a bare keyword
  size_t id_len;
  uint8_t mode;          // AUTOREPLY_MODE_DEFAULT unless the request named one
  const char* pubkey_hex; // 64 hex characters, or NULL: where a private reply goes
};

// Does the message ask for a reply, and does it carry a correlation id or a mode?
//
// The forms accepted are the bare keyword, the keyword and exactly AUTOREPLY_ID_LEN
// hex characters, and either of those followed by one mode letter -- each part
// separated by a single space. A private mode (P or D) may then carry the
// requester's public key as 64 hex characters, because a group text names its
// sender only by an unauthenticated display name and a private reply has to be
// addressed to a key. **The bare form must keep working indefinitely.** Flashing
// this fleet takes months, so probes stay bare until adoption is high; a firmware
// that only answered the id form would silently drop every un-flashed node out of
// the measurement, and those are exactly the nodes whose connectivity is least
// understood.
//
// The tail is matched strictly -- one space between parts, then end of string.
// Anything looser ('test me', 'test 123', a second letter, trailing text, a key
// after F or S) stays a non-trigger, which is what keeps ordinary chat on the
// channel from costing everyone airtime. A mode letter and an id cannot be
// confused: an id is exactly eight hex digits, and a mode is exactly one letter.
//
// 'mode' may be NULL for a caller that has no use for one. Such a caller keeps
// exactly the two older forms: a request that names a mode is a non-trigger there,
// never a trigger with the mode quietly dropped. 'pubkey_hex' likewise: a caller
// that cannot address a private reply treats a request carrying a key as chat.
static inline bool autoReplyMatchTrigger(const char* msg, const char* keyword,
                                         const char** id, size_t* id_len,
                                         uint8_t* mode = NULL,
                                         const char** pubkey_hex = NULL) {
  *id = NULL;
  *id_len = 0;
  if (mode) *mode = AUTOREPLY_MODE_DEFAULT;
  if (pubkey_hex) *pubkey_hex = NULL;
  if (msg == NULL || keyword == NULL) return false;

  size_t klen = strlen(keyword);
  if (strncasecmp(msg, keyword, klen) != 0) return false;
  if (msg[klen] == 0) return true;                 // the bare keyword
  if (msg[klen] != ' ') return false;

  const char* tail = msg + klen + 1;
  size_t n = 0;
  while (n < AUTOREPLY_ID_LEN && isxdigit((unsigned char)tail[n])) n++;
  if (n == AUTOREPLY_ID_LEN && (tail[n] == 0 || tail[n] == ' ')) {
    *id = tail;
    *id_len = n;
    if (tail[n] == 0) return true;                 // keyword and id
    tail += n + 1;
  }

  uint8_t m = autoReplyModeFromLetter(tail[0]);
  bool ok = mode != NULL && m != AUTOREPLY_MODE_DEFAULT;
  if (ok && tail[1] == ' ') {
    // Only a private reply needs an address, so only P and D may carry one.
    bool addressable = m == AUTOREPLY_MODE_PRIVATE || m == AUTOREPLY_MODE_DIRECT;
    ok = addressable && pubkey_hex != NULL && forkHexOfLength(tail + 2, 64);
    if (ok) *pubkey_hex = tail + 2;
  } else if (ok) {
    ok = tail[1] == 0;
  }
  if (!ok) {
    *id = NULL;                                    // a non-trigger carries nothing
    *id_len = 0;
    return false;
  }
  *mode = m;
  return true;
}

// The mode a reply is actually sent in, given what the request asked for and how
// the node is configured. A request that named nothing takes the node's default.
// A private reply needs somewhere to go: with no key to address it to, P and D
// fall back to the flood reply rather than to silence, because a probe that goes
// unanswered for an addressing gap looks exactly like a dead repeater.
static inline uint8_t autoReplyResolveMode(uint8_t requested, uint8_t node_default,
                                           bool has_pubkey) {
  uint8_t m = requested == AUTOREPLY_MODE_DEFAULT ? node_default : requested;
  if (m == AUTOREPLY_MODE_DEFAULT) m = AUTOREPLY_MODE_FLOOD;
  if ((m == AUTOREPLY_MODE_PRIVATE || m == AUTOREPLY_MODE_DIRECT) && !has_pubkey) {
    return AUTOREPLY_MODE_FLOOD;
  }
  return m;
}

// Parse `trigger <keyword>` / `trigger <keyword> <8 hex>`, the command a signed
// MQTT envelope carries to make this node originate a probe.
//
// The id is **echoed, never generated here**. The requester mints it, so the
// requester is the one who can tie the replies that come back to the request it
// sent -- the same decision already taken for the auto-reply correlation id, and
// for the same reason. A node inventing its own id would produce a number nobody
// asked for and nobody can match.
//
// Reuses autoReplyMatchTrigger for the tail so the accepted id and mode grammar is
// defined once: whatever a node accepts in a request, it accepts in a trigger. A
// key is the one thing a trigger never carries -- the probe's requester is this
// node, and it knows its own key -- so a command with one is refused.
static inline bool autoReplyParseTrigger(const char* command, const char* keyword,
                                         const char** id, size_t* id_len,
                                         uint8_t* mode = NULL) {
  *id = NULL;
  *id_len = 0;
  if (mode) *mode = AUTOREPLY_MODE_DEFAULT;
  if (command == NULL || keyword == NULL) return false;

  static const char PREFIX[] = "trigger ";
  const size_t plen = sizeof(PREFIX) - 1;
  if (strncasecmp(command, PREFIX, plen) != 0) return false;

  return autoReplyMatchTrigger(command + plen, keyword, id, id_len, mode);
}

// Parse `trigger private <64 hex key> [<8 hex id>]`, the command that makes this node
// send a private test request to the node with that key -- the requester's side of
// the private exchange, over the same signed control plane the channel probe uses.
// The key is the target's, not ours: our own goes in the packet by construction.
// The id is echoed, never generated, for the reason autoReplyParseTrigger gives.
// Matched as strictly as everything else here: one space between parts, exactly
// 64 hex, then either the end or one space and exactly AUTOREPLY_ID_LEN hex.
static inline bool autoReplyParsePrivateTrigger(const char* command, const char** pubkey_hex,
                                                const char** id, size_t* id_len) {
  *pubkey_hex = NULL;
  *id = NULL;
  *id_len = 0;
  if (command == NULL) return false;

  static const char PREFIX[] = "trigger private ";
  const size_t plen = sizeof(PREFIX) - 1;
  if (strncasecmp(command, PREFIX, plen) != 0) return false;

  const char* key = command + plen;
  size_t klen = 0;
  while (isxdigit((unsigned char)key[klen])) klen++;
  if (klen != 64) return false;
  if (key[klen] == 0) {
    *pubkey_hex = key;
    return true;
  }
  if (key[klen] != ' ') return false;

  const char* tail = key + klen + 1;
  size_t n = 0;
  while (n < AUTOREPLY_ID_LEN && isxdigit((unsigned char)tail[n])) n++;
  if (n != AUTOREPLY_ID_LEN || tail[n] != 0) return false;

  *pubkey_hex = key;
  *id = tail;
  *id_len = n;
  return true;
}

// Build the probe body: the keyword alone, or the keyword and the echoed id, and
// after either a mode letter and, for a private mode, the key the reply should
// come back to -- this node's own.
//
// This is the same text a person sends by hand, deliberately: the probe has to be
// indistinguishable from an ordinary request, or the nodes that answer it would be
// answering something else and the measurement would not compare. A probe names
// no mode unless asked to, for the reason a request does not: an un-flashed
// repeater matches the bare forms only.
//
// Returns the length written, or 0 if it would not fit.
static inline size_t autoReplyBuildProbe(char* out, size_t out_size, const char* sender,
                                         const char* keyword, const char* id, size_t id_len,
                                         uint8_t mode = AUTOREPLY_MODE_DEFAULT,
                                         const char* pubkey_hex = NULL) {
  if (out == NULL || out_size == 0 || keyword == NULL) return 0;
  out[0] = 0;

  // The sender prefix is not decoration. autoReplyParseRequest splits the text at
  // ": " to find who asked, and a repeater echoes that name back inside the
  // reply's [brackets]. Without it every reply to this probe comes back
  // anonymous, and a reply that cannot name the node it answers is worth much
  // less than one that can -- with two probes in flight nothing tells them apart.
  //
  // Measured on air 2026-09-01: a triggered probe sent as bare `test` drew
  // `SNR 7.75 RSSI -106 1h 70` where a client's probe draws
  // `[SE-JKG-LouHome-A] SNR ...`. The probe has to look like the one a person
  // sends, prefix included, or it is not measuring the same thing.
  char letter = autoReplyModeLetter(mode);
  bool keyed = letter && (mode == AUTOREPLY_MODE_PRIVATE || mode == AUTOREPLY_MODE_DIRECT)
               && pubkey_hex != NULL;
  size_t slen = (sender != NULL && sender[0] != 0) ? strlen(sender) : 0;
  size_t klen = strlen(keyword);
  size_t hlen = keyed ? strlen(pubkey_hex) : 0;
  size_t need = (slen ? slen + 2 : 0) + klen + (id != NULL && id_len > 0 ? 1 + id_len : 0)
                + (letter ? 2 : 0) + (keyed ? 1 + hlen : 0);
  if (need == 0 || need + 1 > out_size) return 0;   // never truncate a probe

  size_t n = 0;
  if (slen) {
    memcpy(out, sender, slen);
    n = slen;
    out[n++] = ':';
    out[n++] = ' ';
  }
  memcpy(out + n, keyword, klen);
  n += klen;
  if (id != NULL && id_len > 0) {
    out[n++] = ' ';
    memcpy(out + n, id, id_len);
    n += id_len;
  }
  if (letter) {
    out[n++] = ' ';
    out[n++] = letter;
  }
  if (keyed) {
    out[n++] = ' ';
    memcpy(out + n, pubkey_hex, hlen);
    n += hlen;
  }
  out[n] = 0;
  return n;
}


// Split a group text into its name prefix and message, and test the message against
// the trigger keyword. Group texts are "<sender>: <message>" (see
// BaseChatMesh::sendGroupMessage), and a text without that prefix is treated as all
// message and no sender. 'text' is modified in place: whitespace around the message
// is trimmed before the comparison, so " test " still triggers.
//
// A reply can never trigger a reply: a reply body begins with the bracketed
// requester name, or with "SNR" when there was none, and neither can match the
// keyword. Widening the match to accept a correlation id and a mode letter does not
// change that, and test/test_autoreply pins it.
static inline AutoReplyRequest autoReplyParseRequest(char* text, const char* keyword) {
  AutoReplyRequest req = { false, text, 0, text, NULL, 0, AUTOREPLY_MODE_DEFAULT, NULL };
  if (text == NULL || keyword == NULL) return req;

  char* msg = strstr(text, ": ");
  if (msg) {
    req.sender_len = msg - text;
    msg += 2;
  } else {
    msg = text;
  }

  while (*msg == ' ') msg++;
  char* end = msg + strlen(msg);
  while (end > msg && (end[-1] == ' ' || end[-1] == '\n' || end[-1] == '\r')) end--;
  *end = 0;

  req.message = msg;
  req.is_trigger = autoReplyMatchTrigger(msg, keyword, &req.id, &req.id_len, &req.mode,
                                         &req.pubkey_hex);
  return req;
}

// The body of a private test request -- the text an anonymous request carries after
// its sub-type byte -- against the trigger keyword. Only the bare keyword and the
// keyword with an id are requests here: the packet already names its sender by key
// and already makes the reply private, so a mode letter or a key in the body has
// nothing to say and is refused as chat, exactly as a mode-less caller refuses them
// on the channel. There is no name prefix to split either; a key is the sender.
// 'text' is trimmed in place like a channel request, so a stray line ending or
// trailing space does not turn a request into chat.
static inline bool autoReplyParsePrivateTest(char* text, const char* keyword,
                                             const char** id, size_t* id_len) {
  *id = NULL;
  *id_len = 0;
  if (text == NULL || keyword == NULL) return false;

  char* msg = text;
  while (*msg == ' ') msg++;
  char* end = msg + strlen(msg);
  while (end > msg && (end[-1] == ' ' || end[-1] == '\n' || end[-1] == '\r')) end--;
  *end = 0;

  return autoReplyMatchTrigger(msg, keyword, id, id_len);
}

// The name a mode is configured and reported by. Silent is deliberately absent:
// it is something a request asks for, never a node's standing answer -- a node
// that should answer nobody is switched off, not configured to stay quiet while
// still parsing every request. Anything unrecognised is DEFAULT.
static inline const char* autoReplyModeName(uint8_t mode) {
  switch (mode) {
    case AUTOREPLY_MODE_FLOOD:   return "flood";
    case AUTOREPLY_MODE_PRIVATE: return "private";
    case AUTOREPLY_MODE_DIRECT:  return "direct";
    case AUTOREPLY_MODE_SILENT:  return "silent";
    default:                     return "default";
  }
}

// Read a mode name as `set autoreply.mode` takes it. Measured the same way an
// on/off argument is, so 'flooding' does not pass as 'flood'; and only the three
// standing modes are accepted, for the reason autoReplyModeName gives. 'out' is
// left alone unless a whole valid token was found.
static inline bool autoReplyParseModeName(const char* arg, uint8_t* out) {
  if (arg == NULL || out == NULL) return false;

  while (*arg == ' ') arg++;
  size_t len = 0;
  while (arg[len] && arg[len] != ' ' && arg[len] != '\r' && arg[len] != '\n') len++;

  static const uint8_t standing[] = {
    AUTOREPLY_MODE_FLOOD, AUTOREPLY_MODE_PRIVATE, AUTOREPLY_MODE_DIRECT,
  };
  for (size_t i = 0; i < sizeof(standing); i++) {
    const char* name = autoReplyModeName(standing[i]);
    if (len == strlen(name) && strncasecmp(arg, name, len) == 0) {
      *out = standing[i];
      return true;
    }
  }
  return false;
}

// The route back to a requester whose flood arrived along 'path'. A flood collects
// the hash of each repeater that carried it, first to last, so read backwards it
// is the path from here to the requester -- and that is the only route a private
// direct reply has. 'path_len' is the packet's encoded length byte (hash size in
// the top two bits, count in the rest), returned unchanged so the caller can hand
// both straight to sendDirect(). Hashes are reversed whole, never their bytes.
//
// The same links carried the request the other way, and this mesh is asymmetric
// as a matter of course, so a reply sent down the reverse path can fail where a
// flood would not. That is the trade the requester makes by asking for D.
static inline uint8_t autoReplyReversePath(const uint8_t* path, uint8_t path_len,
                                           uint8_t* out) {
  uint8_t size = (path_len >> 6) + 1;
  uint8_t count = path_len & 63;
  for (uint8_t i = 0; i < count; i++) {
    memcpy(out + i * size, path + (count - 1 - i) * size, size);
  }
  return path_len;
}

// A request from further away than 'max_hops' is ignored. Answering it means
// flooding, and every repeater that heard it floods a reply of its own, so this is
// the setting that bounds what one 'test' costs the mesh.
static inline bool autoReplyHopsAllowed(uint8_t hop_count, uint8_t max_hops) {
  return hop_count <= max_hops;
}

// A request that arrived direct can be answered with a single packet no repeater
// will retransmit, which costs the mesh nothing but reaches only what this node can
// reach. Hearing a request is no promise the requester can hear the answer - it may
// sit in far worse noise than a repeater does - so 'direct_flood' trades that packet
// for a flooded one that a neighbouring repeater can carry back.
static inline bool autoReplyReplyIsZeroHop(uint8_t hop_count, bool direct_flood) {
  return hop_count == 0 && !direct_flood;
}

// Mode M's request is an anonymous request, the packet a login and the regions,
// owner and clock queries arrive in: a 4-byte timestamp, a sub-type byte (data[4]),
// then the body. Upstream uses 0x01-0x03 and reads 0 or anything from ' ' up as the
// first byte of a password. 0xF0 is the private test's, and only 0xF0: releases up to
// ar-13 used 0x04, and that is no longer answered at all (operator, 2026-10-10 -- a
// hard cut-off, so the two never have to be told apart in the field).
//
// 0xF0 is also the first byte a UTF-8 password takes when it starts with an emoji, so
// the sub-type alone does not make a request ours: the body must be the test itself,
// the keyword or the keyword and an id. Anything else goes on to the login it may be.
#define AUTOREPLY_ANON_TEST_SUBTYPE 0xF0

static inline bool autoReplyIsPrivateTest(const uint8_t* data, size_t len, const char* keyword) {
  if (data == NULL || keyword == NULL || len <= 5) return false;
  if (data[4] != AUTOREPLY_ANON_TEST_SUBTYPE) return false;
  char text[128];
  size_t n = len - 5 < sizeof(text) - 1 ? len - 5 : sizeof(text) - 1;
  memcpy(text, &data[5], n);
  text[n] = 0;
  const char* id;
  size_t id_len;
  return autoReplyParsePrivateTest(text, keyword, &id, &id_len);
}

// A command matched with memcmp alone accepts anything that starts with it, so a
// test for "set autoreply.channel" also swallows "set autoreply.channelfoo". The
// commands that take an argument end in a space and match at a boundary by
// construction; a command that takes none has no boundary unless it is given one.
//
// strncmp rather than memcmp because it stops at the terminator: a command shorter
// than the name being tested compares only the bytes that exist, instead of reading
// whatever follows it in the buffer.
static inline bool autoReplyCommandIs(const char* command, const char* name) {
  size_t n = strlen(name);
  return strncmp(command, name, n) == 0 && (command[n] == 0 || command[n] == ' ');
}
