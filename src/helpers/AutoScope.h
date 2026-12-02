#pragma once

// Auto-scope: a repeater declares the routing domain it belongs to, and companions near it learn
// it. Wire format and rules: docs/auto_scope.md. Everything here is pure (no radio, no file
// system, no MyMesh), so it runs in the host tests and is shared by the repeater and companion.

#include <stdint.h>
#include <stddef.h>
#include <MeshCore.h>
#include <helpers/RegionEntry.h>

#define AUTOSCOPE_MAX_NAME       30     // a region name, as RegionEntry::name holds it
#define AUTOSCOPE_FILENAME       "/autoscope"
#define AUTOSCOPE_FILE_VERSION   2      // [2][len][name][beacon minutes u16]; version 1 had no minutes
#define AUTOSCOPE_FILE_MAX       (2 + AUTOSCOPE_MAX_NAME + 2)
#define AUTOSCOPE_AUTO_WORD      "<auto>"   // companion: a default scope of "<auto>" turns learning on, like "<null>" and "<check>"
#define AUTOSCOPE_CHECK_WORD     "<check>"  // 'region client-default <check>'; '<' and '>' are never in a region name, like "<null>"

// the exchange: PAYLOAD_TYPE_CONTROL sub-types (upper 4 bits of the first byte), zero-hop only
#define AUTOSCOPE_CTL_REQ        0xC0   // [0xC0][tag:4]
#define AUTOSCOPE_CTL_RESP       0xD0   // [0xD0][tag:4][key prefix:4][fp:2][len:1][name:len]
#define AUTOSCOPE_KEY_PREFIX     4
#define AUTOSCOPE_REQ_LEN        5
#define AUTOSCOPE_RESP_MIN       (1 + 4 + AUTOSCOPE_KEY_PREFIX + 2 + 1)
#define AUTOSCOPE_RESP_MAX       (AUTOSCOPE_RESP_MIN + AUTOSCOPE_MAX_NAME)

// the repeater's beacon (R9): its reply, unasked, once in each interval at a random point of its second
// half, skipped when SUPPRESS replies with its own fingerprint were heard in that interval
#define AUTOSCOPE_BEACON_MINS        10     // default
#define AUTOSCOPE_BEACON_MIN_MINS    5
#define AUTOSCOPE_BEACON_MAX_MINS    1440
#define AUTOSCOPE_BEACON_SUPPRESS    2
#define AUTOSCOPE_MISMATCH_SECS      3600UL   // the mismatch report forgets a neighbour's reply after this

// the companion's learning (R6, R9). Times are seconds of a clock that counts from boot and is never
// set, so an RTC the app changes cannot age or revive a reply.
#define AUTOSCOPE_FIRST_ASK_MILLIS   30000UL          // the one request, after boot
#define AUTOSCOPE_ASK_MIN_MILLIS     60000UL          // the app's '<auto>' asks again, at most this often
#define AUTOSCOPE_VOTE_SECS          (30UL * 60)      // a reply older than this does not vote
#define AUTOSCOPE_SILENCE_SECS       (3UL * 3600)     // nothing heard this long: the learned region is dropped
#define AUTOSCOPE_MISS_WAIT_MILLIS   15000UL          // a tagged send with no repeat in this time is a miss
#define AUTOSCOPE_MISS_LIMIT         2                // misses in a row that drop the learned region ...
#define AUTOSCOPE_RELAY_RECENT_SECS  (10UL * 60)      // ... while a relayed packet was heard this recently
#define AUTOSCOPE_BLOCK_SECS         (30UL * 60)      // a region dropped by misses is not taken again this soon
#define AUTOSCOPE_SAVE_MILLIS        (10UL * 60000)   // a learned region goes to flash at most this often

// the companion's learning state (NodePrefs::default_scope_auto), also the byte after the key in the
// default-scope reply
#define AUTOSCOPE_DEFS_PINNED    0   // set by the owner (or the build): never replaced; 0 with no name learns
#define AUTOSCOPE_DEFS_LEARNED   1   // learning: replaced when the repeaters declare another
#define AUTOSCOPE_DEFS_OFF       2   // the owner cleared it: no region, no learning

struct AutoScopeReply {
  uint32_t tag;
  uint8_t key_prefix[AUTOSCOPE_KEY_PREFIX];
  uint16_t fp;
  char name[AUTOSCOPE_MAX_NAME + 1];
};

enum AutoScopeStatus : uint8_t {
  AUTOSCOPE_OK = 0,
  AUTOSCOPE_UNKNOWN,            // not in the region table
  AUTOSCOPE_NOT_FLOOD_ALLOWED,  // in the table, but flood-denied
  AUTOSCOPE_PRIVATE,            // '$' name: its key is not derived from the name
  AUTOSCOPE_WILDCARD,           // '*'
  AUTOSCOPE_TOO_LONG,           // over AUTOSCOPE_MAX_NAME
};

// what the repeaters in earshot declare, from every reply heard (overheard ones included).
// One entry per repeater (key prefix); the newest reply replaces its entry; when full, the entry
// heard longest ago gives way. Kept in RAM only.
#define AUTOSCOPE_TABLE_SIZE     8

struct AutoScopeHeard {
  uint8_t key_prefix[AUTOSCOPE_KEY_PREFIX];
  uint16_t fp;
  int8_t snr;            // SNR x 4, as in Packet::_snr
  uint32_t heard_at;     // RTC seconds
  char name[AUTOSCOPE_MAX_NAME + 1];
};

class AutoScopeTable {
  AutoScopeHeard _entries[AUTOSCOPE_TABLE_SIZE];
  int _count;
public:
  AutoScopeTable() { clear(); }
  void clear() { _count = 0; }
  void put(const AutoScopeReply& reply, int8_t snr, uint32_t now);
  int count() const { return _count; }
  const AutoScopeHeard& get(int i) const { return _entries[i]; }
  const AutoScopeHeard* find(const uint8_t key_prefix[]) const;
};

class AutoScope {
public:
  // the name without a leading '#'
  static const char* bareName(const char* name);

  // a region name of 1..AUTOSCOPE_MAX_NAME characters, every one a region name character
  static bool isValidName(const char* name, int len);

  // can 'name' be declared? 'found' is the exact lookup of it in the region table (NULL if none)
  static AutoScopeStatus validateDeclaration(const RegionEntry* found, const char* name);

  // the declared region while it is still valid, else NULL. 'found' is the exact lookup of the
  // stored name, made afresh each time, so a later denyf, remove or load is always honoured.
  static const RegionEntry* effective(const RegionEntry* found);

  static const char* statusText(AutoScopeStatus s);

  // the advert's ADV_FEAT2 value for a region key (sha256("#" + name)[0:16]): key[0] | key[1] << 8,
  // never 0, which means "no declaration"
  static uint16_t fingerprint(const uint8_t key[16]);

  // how many bytes of the node's name an advert can carry (AdvertDataBuilder's layout)
  static int advertNameRoom(bool has_loc, bool has_feat2);

  // the exchange. build* return the length written, 0 if it does not fit or the name is bad.
  // parse* refuse a wrong sub-type and anything short or malformed; they ignore the reserved low
  // 4 bits of the first byte and any bytes after the defined fields.
  static int buildRequest(uint32_t tag, uint8_t dest[], int max_len);
  static bool parseRequest(const uint8_t src[], int len, uint32_t* tag);
  static int buildReply(uint32_t tag, const uint8_t key_prefix[], uint16_t fp, const char* name,
                        uint8_t dest[], int max_len);
  static bool parseReply(const uint8_t src[], int len, AutoScopeReply& out);

  // should a repeater answer a request? Silent without a declaration in effect or with forwarding
  // off, and then no limiter slot is spent; otherwise the limiter (4 per 120 s) decides.
  template <class Limiter>
  static bool shouldAnswer(const RegionEntry* effective, bool fwd_disabled, Limiter& limiter, uint32_t now) {
    if (effective == NULL || fwd_disabled) return false;
    return limiter.allow(now);
  }

  // which neighbours declare something other than 'own_fp' (0: this node declares nothing), e.g.
  // "2 neighbours declare se-jkp, 1 neighbour declares dk". Writes a terminated string of at most
  // max_len - 1 chars, leaving out groups that do not fit; returns its length, 0 when all agree.
  // Only replies heard within 'max_age' seconds of 'now' count (0: no age limit).
  static int formatMismatch(const AutoScopeTable& heard, uint16_t own_fp, char dest[], int max_len,
                            uint32_t now = 0, uint32_t max_age = 0);

  // what a companion adopts as its default scope (design.md §4), from the replies heard within
  // 'max_age' seconds of 'now' (0: no age limit). One vote per repeater; the domain declared by the
  // most of them wins. A tie that includes 'current_fp' keeps it; another tie goes to the higher
  // summed SNR, then the lower fingerprint, so every companion in the same place picks the same.
  // Returns the winning entry, or NULL when nothing fresh was heard: keep the last value.
  static const AutoScopeHeard* chooseDomain(const AutoScopeTable& heard, uint16_t current_fp,
                                            uint32_t now, uint32_t max_age);

  // the domain a learning companion should switch to, or NULL: learning off, nothing heard within
  // AUTOSCOPE_VOTE_SECS, the winner is what it already holds, or the winner is 'blocked_fp' (dropped
  // after misses; 0: none). 'current_fp' is 0 when it holds no default scope.
  static const AutoScopeHeard* toAdopt(bool learning, const AutoScopeTable& heard, uint16_t current_fp,
                                       uint32_t now, uint16_t blocked_fp = 0);

  // does a companion learn? state AUTOSCOPE_DEFS_*; an untouched companion (state 0, no name) learns
  static bool learningActive(bool name_set, uint8_t state);

  // should a learned region be dropped for silence? 'last_heard' is when any reply was last heard (or
  // boot, when none was); a clock that wrapped counts as silence
  static bool silent(uint32_t now, uint32_t last_heard);

  // should a learned region be dropped for misses? 'misses' in a row, 'last_relay' when a relayed packet
  // was last heard (0: never)
  static bool missDrop(int misses, uint32_t now, uint32_t last_relay);

  // the repeater's beacon. A valid interval is 0 (off) or AUTOSCOPE_BEACON_MIN_MINS..MAX_MINS.
  static bool validBeaconMins(long mins);
  // when in an interval of 'mins' minutes the beacon fires: [mins/2, mins] minutes in, from 'rnd'
  static uint32_t beaconAtMillis(uint16_t mins, uint32_t rnd);
  // skip this interval's beacon? 'heard_same' replies with the repeater's own fingerprint heard in it
  static bool beaconSuppressed(int heard_same);

  // the /autoscope file: [version][len][name][beacon minutes u16 LE]. encodeFile returns the length, 0
  // for a bad name or interval.
  static int encodeFile(const char* name, uint16_t beacon_mins, uint8_t dest[], int max_len);
  // false for anything but a well-formed file; 'name' then is set to "". A version-1 file (no minutes)
  // reads as AUTOSCOPE_BEACON_MINS.
  static bool decodeFile(const uint8_t src[], int len, char name[AUTOSCOPE_MAX_NAME + 1],
                         uint16_t* beacon_mins);
};
