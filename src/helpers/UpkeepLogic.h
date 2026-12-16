#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Upkeep (lou-21): what keeps a repeater on the mesh without a visit, in every image of the
// fork (docs/upkeep.md). Four rules, each a setting of the file /upkeep:
//
//   cutoff         below `cutoff.stop` mV the node forwards nothing of others', above
//                  `cutoff.resume` it forwards again; it keeps listening, answering its owner
//                  and sending its own. On by default, 3400 / 3700 mV, for Li-ion.
//   watchdog       a radio that has heard nothing for longer than the node's own quiet hours
//                  explain is reset, and the node restarted if that does not help. Images
//                  without Wi-Fi only: the Observer has its own (`radio.watchdog`).
//   advert.spread  the node's own flood advert goes out up to this many minutes after its
//                  interval, at random, so a site that came up together does not advert
//                  together 47 hours later.
//   advert.limit   a sender's flood adverts forwarded per 12 hours; the rest are dropped.
//                  Off by default.
//
// Pure logic: the caller owns the state and passes the readings in.

#define UPKEEP_CUTOFF_STOP_DEF      3400
#define UPKEEP_CUTOFF_RESUME_DEF    3700
#define UPKEEP_MV_MIN               1000
#define UPKEEP_MV_MAX               20000
#define UPKEEP_CUTOFF_READINGS      3        // readings in a row past a threshold to change state
#define UPKEEP_CUTOFF_PERIOD_MS     60000UL  // one reading a minute

#define UPKEEP_WATCH_MIN_DEF        30       // minutes: never less than this
#define UPKEEP_WATCH_MIN_MAX        1440
#define UPKEEP_WATCH_FACTOR         3        // times the longest quiet stretch of the last day
#define UPKEEP_WATCH_CAP_MS         86400000UL
#define UPKEEP_DAY_MS               86400000UL

#define UPKEEP_SPREAD_DEF           60       // minutes
#define UPKEEP_SPREAD_MAX           720

#define UPKEEP_ADVERT_LIMIT_DEF     0        // off
#define UPKEEP_ADVERT_PERIOD_S      43200UL
#define UPKEEP_ADVERT_SENDERS       16
#define UPKEEP_ADVERT_KEY_LEN       4

// ---- cutoff -------------------------------------------------------------------------------
//
// A reading of 0 is a board that cannot read its battery (the announce's rule, MeshReportLogic.h)
// and switches the rule off, as does `cutoff off`. Three readings in a row decide, so one
// sag under a transmit does not stop a node.
struct UpkeepCutoff {
  bool cut;
  uint8_t run;      // readings in a row past the threshold that would change the state
};

// True when the state changed.
static inline bool upkeepCutoffReading(UpkeepCutoff* c, bool enabled, uint16_t mv, uint16_t stop_mv,
                                       uint16_t resume_mv) {
  if (!enabled || mv == 0) {
    const bool was = c->cut;
    c->cut = false;
    c->run = 0;
    return was;
  }
  const bool past = c->cut ? mv >= resume_mv : mv < stop_mv;
  if (!past) {
    c->run = 0;
    return false;
  }
  if (++c->run < UPKEEP_CUTOFF_READINGS) return false;
  c->cut = !c->cut;
  c->run = 0;
  return true;
}

// ---- watchdog -----------------------------------------------------------------------------
//
// Evidence is any change in the radio's count of packets received, good or bad. The limit is
// UPKEEP_WATCH_FACTOR times the longest quiet stretch between two receptions in the last full
// day or this one, at least the `watchdog` minutes and at most a day; a stretch that ended
// after a reset is a fault and never raises the limit. Past the limit the radio is reset once;
// past twice the limit, still silent, the node restarts, but only after a full day of evidence,
// so it restarts at most once a day and a node that has just booted on a quiet mesh never does.
enum { UPKEEP_WATCH_NONE = 0, UPKEEP_WATCH_RESET, UPKEEP_WATCH_RESTART };

struct UpkeepWatch {
  uint32_t count;         // receptions as last seen
  uint32_t heard_ms;      // millis() the count last changed
  uint32_t day_ms;        // millis() this day of evidence began
  uint32_t gap_day;       // longest quiet stretch this day
  uint32_t gap_prev;      // ... and in the day before
  uint8_t days;           // full days of evidence, saturating
  uint8_t stage;          // 0 listening, 1 reset, 2 restart asked
  uint16_t resets;        // since boot
};

static inline void upkeepWatchStart(UpkeepWatch* w, uint32_t now_ms, uint32_t count) {
  w->count = count;
  w->heard_ms = w->day_ms = now_ms;
  w->gap_day = w->gap_prev = 0;
  w->days = 0;
  w->stage = 0;
  w->resets = 0;
}

static inline uint32_t upkeepWatchLimit(const UpkeepWatch* w, uint16_t floor_min) {
  const uint32_t floor_ms = (uint32_t)floor_min * 60000UL;
  const uint32_t gap = w->gap_day > w->gap_prev ? w->gap_day : w->gap_prev;
  uint32_t derived = gap > UPKEEP_WATCH_CAP_MS / UPKEEP_WATCH_FACTOR ? UPKEEP_WATCH_CAP_MS
                                                                     : gap * UPKEEP_WATCH_FACTOR;
  if (derived < floor_ms) derived = floor_ms;
  return derived > UPKEEP_WATCH_CAP_MS ? UPKEEP_WATCH_CAP_MS : derived;
}

// `floor_min` 0 is the watchdog off: the evidence is still kept.
static inline uint8_t upkeepWatchStep(UpkeepWatch* w, uint32_t now_ms, uint32_t count, uint16_t floor_min) {
  if (count != w->count) {
    const uint32_t gap = now_ms - w->heard_ms;
    if (w->stage == 0 && gap > w->gap_day) w->gap_day = gap;
    w->count = count;
    w->heard_ms = now_ms;
    w->stage = 0;
  }
  if (now_ms - w->day_ms >= UPKEEP_DAY_MS) {
    w->gap_prev = w->gap_day;
    w->gap_day = 0;
    w->day_ms = now_ms;
    if (w->days < 255) w->days++;
  }
  if (floor_min == 0) return UPKEEP_WATCH_NONE;
  const uint32_t silent = now_ms - w->heard_ms;
  const uint32_t limit = upkeepWatchLimit(w, floor_min);
  if (w->stage == 0 && silent > limit) {
    w->stage = 1;
    if (w->resets < 0xFFFF) w->resets++;
    return UPKEEP_WATCH_RESET;
  }
  if (w->stage == 1 && w->days > 0 && silent / 2 > limit) {
    w->stage = 2;
    return UPKEEP_WATCH_RESTART;
  }
  return UPKEEP_WATCH_NONE;
}

// ---- advert.spread ------------------------------------------------------------------------
//
// How long after its due time the node's flood advert goes: `rnd` below the spread, which is
// at most a quarter of the interval, so a short interval stays roughly what it says.
static inline uint32_t upkeepSpreadMs(uint16_t spread_min, uint8_t interval_hours, uint32_t rnd) {
  uint32_t span = (uint32_t)spread_min * 60000UL;
  const uint32_t quarter = (uint32_t)interval_hours * 900000UL;
  if (span > quarter) span = quarter;
  return span == 0 ? 0 : rnd % span;
}

// ---- advert.limit -------------------------------------------------------------------------
//
// The senders whose flood adverts were forwarded lately, by the first bytes of their key: a
// sender over `limit` in UPKEEP_ADVERT_PERIOD_S is not forwarded until its period ends. A full
// table forgets the sender whose period began first.
struct UpkeepAdvertSender {
  uint8_t key[UPKEEP_ADVERT_KEY_LEN];
  uint8_t count;              // 0: a free entry
  uint32_t since_s;
};

struct UpkeepAdverts {
  UpkeepAdvertSender sender[UPKEEP_ADVERT_SENDERS];
  uint32_t dropped;           // since boot
};

static inline bool upkeepAdvertAllowed(UpkeepAdverts* t, const uint8_t* key, uint32_t now_s, uint8_t limit) {
  if (limit == 0) return true;
  UpkeepAdvertSender* slot = NULL;
  for (int i = 0; i < UPKEEP_ADVERT_SENDERS; i++) {
    UpkeepAdvertSender* s = &t->sender[i];
    if (s->count != 0 && memcmp(s->key, key, UPKEEP_ADVERT_KEY_LEN) == 0) {
      slot = s;
      break;
    }
    if (slot == NULL || s->count == 0 || (slot->count != 0 && s->since_s < slot->since_s)) slot = s;
  }
  if (slot->count == 0 || memcmp(slot->key, key, UPKEEP_ADVERT_KEY_LEN) != 0 ||
      now_s - slot->since_s >= UPKEEP_ADVERT_PERIOD_S) {
    memcpy(slot->key, key, UPKEEP_ADVERT_KEY_LEN);
    slot->count = 1;
    slot->since_s = now_s;
    return true;
  }
  if (slot->count >= limit) {
    t->dropped++;
    return false;
  }
  slot->count++;
  return true;
}

// ---- the advert's timestamp ---------------------------------------------------------------
//
// A companion that knows a node drops its advert as a replay unless the timestamp is above the
// last one it stored. After a power cut a node's clock starts over (an nRF52 at 15 May 2024, an
// ESP32 at 1 March 2026), so until someone sets it every advert was dropped. Now the node keeps
// the newest timestamp it sent on flash, written at most once an hour, and while its clock is
// below UPKEEP_CLOCK_FLOOR (never set) it sends one past that instead; and it never sends a
// timestamp at or below its previous one since boot. A node with a set clock sends its clock.
#define UPKEEP_CLOCK_FLOOR      1793491200UL   // 2026-11-01: before lou-21 was built, never set
#define UPKEEP_STAMP_SAVE_SECS  3600UL

// `saved` the stamp on flash (0: none), `last` the one sent since boot (0: none).
static inline uint32_t upkeepAdvertStamp(uint32_t clock, uint32_t saved, uint32_t last) {
  uint32_t t = clock;
  if (clock < UPKEEP_CLOCK_FLOOR && saved != 0 && t <= saved + UPKEEP_STAMP_SAVE_SECS) {
    t = saved + UPKEEP_STAMP_SAVE_SECS + 1;
  }
  if (last != 0 && t <= last) t = last + 1;
  return t;
}

// Whether a stamp sent goes to flash: a set clock's, an hour past the one there.
static inline bool upkeepAdvertStampSave(uint32_t stamp, uint32_t saved) {
  return stamp >= UPKEEP_CLOCK_FLOOR && stamp > saved + UPKEEP_STAMP_SAVE_SECS;
}

// ---- retransmit suppression and contention (L21-I3) ---------------------------------------
//
// Both off by default (operator 2026-11-30: built now, every threshold a setting, values from
// measurement later). `retx.dups` N: a flood this node holds to retransmit is dropped once it
// has heard N other copies of it, as the neighbours have carried it already. `retx.stretch` S
// (tenths): the flood retransmit delay is stretched by S/10 times the share of the last
// `retx.window` seconds the channel was busy with what this node heard, so a crowded channel
// spreads the retransmits further.
#define UPKEEP_RETX_DUPS_MAX        15
#define UPKEEP_RETX_STRETCH_MAX     100     // tenths: at most 10 times the busy share
#define UPKEEP_RETX_WINDOW_DEF      60      // seconds
#define UPKEEP_RETX_WINDOW_MIN      10
#define UPKEEP_RETX_WINDOW_MAX      3600
#define UPKEEP_RETX_PENDING         8

// The channel's busy share, in two buckets of `window` each: the one filling and the last full.
struct UpkeepLoad {
  uint32_t start_ms;
  uint32_t busy_ms;
  uint32_t prev_busy_ms;
};

static inline void upkeepLoadRoll(UpkeepLoad* l, uint32_t now_ms, uint32_t window_ms) {
  const uint32_t age = now_ms - l->start_ms;
  if (age < window_ms) return;
  l->prev_busy_ms = age < 2 * window_ms ? l->busy_ms : 0;
  l->busy_ms = 0;
  l->start_ms = now_ms - (age % window_ms);
}

static inline void upkeepLoadAdd(UpkeepLoad* l, uint32_t now_ms, uint32_t window_ms, uint32_t airtime_ms) {
  upkeepLoadRoll(l, now_ms, window_ms);
  l->busy_ms += airtime_ms;
}

// Per mille of the last full window and the part of this one.
static inline uint32_t upkeepLoadPermille(UpkeepLoad* l, uint32_t now_ms, uint32_t window_ms) {
  upkeepLoadRoll(l, now_ms, window_ms);
  const uint32_t span = window_ms + (now_ms - l->start_ms);
  const uint64_t busy = (uint64_t)l->busy_ms + l->prev_busy_ms;
  const uint64_t p = busy * 1000 / (span ? span : 1);
  return p > 1000 ? 1000 : (uint32_t)p;
}

static inline uint32_t upkeepStretchDelay(uint32_t delay_ms, uint8_t stretch_tenths, uint32_t load_permille) {
  if (stretch_tenths == 0) return delay_ms;
  const uint64_t d = (uint64_t)delay_ms * (10000ULL + (uint64_t)stretch_tenths * load_permille) / 10000ULL;
  return d > 0xFFFFFFFFULL ? 0xFFFFFFFFu : (uint32_t)d;
}

// The copies heard of floods this node holds to retransmit, by the packet's hash. A count that
// reaches `dups` says drop it; an entry whose packet has gone out is reused by the next.
struct UpkeepPending {
  uint8_t hash[UPKEEP_RETX_PENDING][4];
  uint8_t copies[UPKEEP_RETX_PENDING];
  uint8_t next;
  uint32_t dropped;
};

// A copy heard of the held flood with `hash`: true when it is now to be dropped.
static inline bool upkeepPendingCopy(UpkeepPending* p, const uint8_t* hash, uint8_t dups) {
  if (dups == 0) return false;
  int at = -1;
  for (int i = 0; i < UPKEEP_RETX_PENDING; i++) {
    if (p->copies[i] != 0 && memcmp(p->hash[i], hash, 4) == 0) { at = i; break; }
  }
  if (at < 0) {
    at = p->next;
    p->next = (uint8_t)((p->next + 1) % UPKEEP_RETX_PENDING);
    memcpy(p->hash[at], hash, 4);
    p->copies[at] = 0;
  }
  if (++p->copies[at] < dups) return false;
  p->copies[at] = 0;
  p->dropped++;
  return true;
}

// ---- settings -----------------------------------------------------------------------------
//
// /upkeep, version 3: version, cutoff on, stop mV, resume mV, watchdog minutes, spread minutes,
// advert limit, the owner's mesh clock on (MeshClockLogic.h), retx.dups, retx.stretch,
// retx.window (u16); little-endian. Version 1 ends before the mesh clock, version 2 after it.
// A file that is short or of an unknown version leaves the defaults, and a value out of range
// takes its default.
#define UPKEEP_CONFIG_VERSION   3
#define UPKEEP_CONFIG_BYTES     16
#define UPKEEP_CONFIG_V1_BYTES  11
#define UPKEEP_CONFIG_V2_BYTES  12

struct UpkeepConfig {
  bool cutoff;
  uint16_t stop_mv;
  uint16_t resume_mv;
  uint16_t watchdog_min;
  uint16_t spread_min;
  uint8_t advert_limit;
  bool clock_mesh;
  uint8_t retx_dups;
  uint8_t retx_stretch;
  uint16_t retx_window;
};

static inline void upkeepConfigDefaults(UpkeepConfig* c) {
  c->cutoff = true;
  c->stop_mv = UPKEEP_CUTOFF_STOP_DEF;
  c->resume_mv = UPKEEP_CUTOFF_RESUME_DEF;
  c->watchdog_min = UPKEEP_WATCH_MIN_DEF;
  c->spread_min = UPKEEP_SPREAD_DEF;
  c->advert_limit = UPKEEP_ADVERT_LIMIT_DEF;
  c->clock_mesh = true;
  c->retx_dups = 0;
  c->retx_stretch = 0;
  c->retx_window = UPKEEP_RETX_WINDOW_DEF;
}

static inline bool upkeepThresholdsOk(uint16_t stop_mv, uint16_t resume_mv) {
  return stop_mv >= UPKEEP_MV_MIN && resume_mv <= UPKEEP_MV_MAX && stop_mv < resume_mv;
}

static inline size_t upkeepConfigEncode(const UpkeepConfig* c, uint8_t* out, size_t size) {
  if (out == NULL || size < UPKEEP_CONFIG_BYTES) return 0;
  const uint16_t v[4] = { c->stop_mv, c->resume_mv, c->watchdog_min, c->spread_min };
  out[0] = UPKEEP_CONFIG_VERSION;
  out[1] = c->cutoff ? 1 : 0;
  for (int i = 0; i < 4; i++) {
    out[2 + 2 * i] = (uint8_t)(v[i] & 0xFF);
    out[3 + 2 * i] = (uint8_t)(v[i] >> 8);
  }
  out[10] = c->advert_limit;
  out[11] = c->clock_mesh ? 1 : 0;
  out[12] = c->retx_dups;
  out[13] = c->retx_stretch;
  out[14] = (uint8_t)(c->retx_window & 0xFF);
  out[15] = (uint8_t)(c->retx_window >> 8);
  return UPKEEP_CONFIG_BYTES;
}

static inline bool upkeepConfigDecode(const uint8_t* in, size_t len, UpkeepConfig* c) {
  if (in == NULL || len < UPKEEP_CONFIG_V1_BYTES || in[0] < 1 || in[0] > UPKEEP_CONFIG_VERSION) return false;
  if ((in[0] == 2 && len < UPKEEP_CONFIG_V2_BYTES) || (in[0] == 3 && len < UPKEEP_CONFIG_BYTES)) return false;
  uint16_t v[4];
  for (int i = 0; i < 4; i++) v[i] = (uint16_t)(in[2 + 2 * i] | (in[3 + 2 * i] << 8));
  c->cutoff = in[1] != 0;
  if (upkeepThresholdsOk(v[0], v[1])) {
    c->stop_mv = v[0];
    c->resume_mv = v[1];
  }
  if (v[2] <= UPKEEP_WATCH_MIN_MAX) c->watchdog_min = v[2];
  if (v[3] <= UPKEEP_SPREAD_MAX) c->spread_min = v[3];
  c->advert_limit = in[10];
  if (in[0] >= 2) c->clock_mesh = in[11] != 0;
  if (in[0] >= 3) {
    if (in[12] <= UPKEEP_RETX_DUPS_MAX) c->retx_dups = in[12];
    if (in[13] <= UPKEEP_RETX_STRETCH_MAX) c->retx_stretch = in[13];
    const uint16_t w = (uint16_t)(in[14] | (in[15] << 8));
    if (w >= UPKEEP_RETX_WINDOW_MIN && w <= UPKEEP_RETX_WINDOW_MAX) c->retx_window = w;
  }
  return true;
}

// A whole number in [lo, hi] and nothing after it.
static inline bool upkeepParseNumber(const char* s, uint32_t lo, uint32_t hi, uint32_t* out) {
  if (s == NULL || *s < '0' || *s > '9') return false;
  char* end;
  const unsigned long v = strtoul(s, &end, 10);
  if (*end != 0 || v < lo || v > hi) return false;
  *out = (uint32_t)v;
  return true;
}

// `get stack` (L23-2): the least stack the loop task has had free since boot, against its size,
// so the margin the call-graph check estimates can be read on a real board. Read-only.
// free_bytes is FreeRTOS's high-water mark in bytes; size 0 means the board has no such task.
static inline void upkeepStackAnswer(char* out, size_t out_size, uint32_t free_bytes, uint32_t size) {
  if (size == 0) {
    snprintf(out, out_size, "Err - no loop task on this board");
    return;
  }
  const uint32_t used = free_bytes < size ? size - free_bytes : 0;
  snprintf(out, out_size, "> loop: %u of %u B used at most, %u B never touched (%u %%)",
           (unsigned)used, (unsigned)size, (unsigned)(size - used), (unsigned)(used * 100 / size));
}
