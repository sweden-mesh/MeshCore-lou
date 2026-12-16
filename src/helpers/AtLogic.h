#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

// A signed command that runs at a stated moment (lou-23, L23-3; design note
// planning/firmware/l23-3-scheduled-commands-design-20261214.md in the workspace).
//
//   at <epoch> <command>   hold <command>, run it once the clock reaches <epoch>
//   at                     list what is held and the last results
//   at cancel <counter>    drop a held command, named by the counter of the `at` that held it
//
// `at` lives inside the signed command text, so the signature covers the time as well as the
// command and no envelope changes. The counter, expiry and rate limit are spent at receipt; the
// inner command is judged by the plane's own allow and deny rules at receipt AND again when it
// runs (a later image may have denied it). Pure logic here, host-tested (test/test_at).

#define AT_HELD_MAX        4
#define AT_AHEAD_MAX_SECS  (7UL * 86400UL)   // at most a week ahead
#define AT_LATE_MAX_SECS   3600UL            // after a restart: run if under an hour late, else drop
#define AT_COMMAND_MAX     160               // = MQTTCTRL_MAX_COMMAND
#define AT_RESULT_TEXT     40
#define AT_RESULTS_KEPT    4
#define AT_FILE_VERSION    1

// One shared copy of each: inlined into the plane's execute and loop they cost about 10 KB on
// nRF52 (measured, as the staged writes did, L23-1).
#define AT_SHARED inline __attribute__((noinline, noclone))

struct AtEntry {
  uint32_t id;          // the counter of the `at` command that held it
  uint32_t epoch;       // when to run (node clock, s)
  uint32_t received;    // node clock at receipt (s)
  uint32_t received_ms; // millis() at receipt; meaningless when from_file
  bool from_file;       // held across a restart: no uptime to measure against
  uint8_t len;
  char command[AT_COMMAND_MAX + 1];
};

struct AtResult {
  uint32_t id;
  uint32_t ran;         // node clock when it ran, or was dropped
  char text[AT_RESULT_TEXT + 1];
};

struct AtTable {
  AtEntry held[AT_HELD_MAX];
  uint8_t count;
  AtResult results[AT_RESULTS_KEPT];   // newest first
  uint8_t result_count;
};

static inline void atReset(AtTable* t) { memset(t, 0, sizeof(*t)); }

static inline bool atWordIs(const char* c, size_t len, const char* word) {
  const size_t n = strlen(word);
  return len >= n && strncasecmp(c, word, n) == 0 && (len == n || c[n] == ' ');
}

enum AtForm : uint8_t {
  AT_NOT = 0,     // not an `at` command
  AT_LIST,        // `at`
  AT_CANCEL,      // `at cancel <counter>`
  AT_HOLD,        // `at <epoch> <command>`
  AT_BAD,         // starts with `at` but is none of the above
};

// Which form; for AT_HOLD the epoch and where the inner command starts, for AT_CANCEL the id.
AT_SHARED AtForm atParse(const char* c, size_t len, uint32_t* number, size_t* inner_at) {
  if (c == NULL || !atWordIs(c, len, "at")) return AT_NOT;
  if (len == 2) return AT_LIST;
  size_t i = 3;
  const bool cancel = atWordIs(c + i, len - i, "cancel");
  if (cancel) i += 7;
  if (i >= len) return AT_BAD;
  uint64_t v = 0;
  size_t digits = 0;
  while (i < len && c[i] >= '0' && c[i] <= '9' && digits < 11) {
    v = v * 10 + (uint64_t)(c[i] - '0');
    i++;
    digits++;
  }
  if (digits == 0 || v > 0xFFFFFFFFull) return AT_BAD;
  if (number != NULL) *number = (uint32_t)v;
  if (cancel) return i == len ? AT_CANCEL : AT_BAD;
  if (i + 1 >= len || c[i] != ' ' || c[i + 1] == ' ') return AT_BAD;
  if (inner_at != NULL) *inner_at = i + 1;
  return AT_HOLD;
}

// Commands that are never held, whatever the deny list says of them:
// - another `at` (no nesting), `rekey` (the key change has its own 60-minute handover),
// - anything that transmits (`trigger`, `advert`): many nodes sending at one stated moment is the
//   reply-storm collision this project exists to avoid,
// - the clock (`clock`, `time`): a held command's moment is read off that clock,
// - `cmd ping`: it reports a round trip that nobody would be waiting for.
AT_SHARED bool atInnerRefused(const char* c, size_t len) {
  static const char* const refused[] = {
    "at", "rekey", "trigger", "advert", "advert.zerohop", "clock", "time", "cmd ping",
  };
  for (size_t i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
    if (atWordIs(c, len, refused[i])) return true;
  }
  return false;
}

enum AtHoldCheck : uint8_t {
  AT_HOLD_OK = 0,
  AT_HOLD_NO_CLOCK,   // the clock was never set this boot
  AT_HOLD_PAST,       // the moment is not after now
  AT_HOLD_TOO_FAR,    // more than a week ahead
  AT_HOLD_FULL,       // four are held already
  AT_HOLD_TOO_LONG,   // the inner command does not fit
};

AT_SHARED AtHoldCheck atCheckHold(const AtTable* t, uint32_t now, bool clock_trusted, uint32_t epoch,
                                      size_t inner_len) {
  if (!clock_trusted) return AT_HOLD_NO_CLOCK;
  if (epoch <= now) return AT_HOLD_PAST;
  if (epoch - now > AT_AHEAD_MAX_SECS) return AT_HOLD_TOO_FAR;
  if (inner_len == 0 || inner_len > AT_COMMAND_MAX) return AT_HOLD_TOO_LONG;
  if (t->count >= AT_HELD_MAX) return AT_HOLD_FULL;
  return AT_HOLD_OK;
}

static inline const char* atHoldCheckText(AtHoldCheck c) {
  switch (c) {
    case AT_HOLD_NO_CLOCK: return "Err - at: the clock is not set";
    case AT_HOLD_PAST:     return "Err - at: that moment has passed";
    case AT_HOLD_TOO_FAR:  return "Err - at: at most 7 days ahead";
    case AT_HOLD_FULL:     return "Err - at: 4 are held already";
    case AT_HOLD_TOO_LONG: return "Err - at: no command";
    default:               return "OK";
  }
}

AT_SHARED bool atAdd(AtTable* t, uint32_t id, uint32_t epoch, uint32_t now, uint32_t now_ms,
                         const char* inner, size_t inner_len) {
  if (t->count >= AT_HELD_MAX || inner_len == 0 || inner_len > AT_COMMAND_MAX) return false;
  AtEntry* e = &t->held[t->count++];
  memset(e, 0, sizeof(*e));
  e->id = id;
  e->epoch = epoch;
  e->received = now;
  e->received_ms = now_ms;
  e->from_file = false;
  e->len = (uint8_t)inner_len;
  memcpy(e->command, inner, inner_len);
  e->command[inner_len] = 0;
  return true;
}

AT_SHARED void atRemoveAt(AtTable* t, uint8_t i) {
  if (i >= t->count) return;
  for (uint8_t j = i; j + 1 < t->count; j++) t->held[j] = t->held[j + 1];
  t->count--;
  memset(&t->held[t->count], 0, sizeof(AtEntry));
}

AT_SHARED bool atCancel(AtTable* t, uint32_t id) {
  for (uint8_t i = 0; i < t->count; i++) {
    if (t->held[i].id == id) { atRemoveAt(t, i); return true; }
  }
  return false;
}

enum AtDue : uint8_t {
  AT_WAIT = 0,
  AT_RUN,
  AT_DROP,     // held across a restart and more than an hour late
};

// Whether a held command is due. While the node has been up since receipt, the clock reaching
// the moment is not enough: the node must also have been up for as long as the wait it was given,
// so a clock that jumps forward never runs a command early. Across a restart there is no such
// measure, so it runs if the clock is past the moment by less than an hour, and is dropped after.
AT_SHARED AtDue atDue(const AtEntry* e, uint32_t now, uint32_t now_ms, bool clock_trusted) {
  if (!clock_trusted || now < e->epoch) return AT_WAIT;
  if (e->from_file) return now - e->epoch <= AT_LATE_MAX_SECS ? AT_RUN : AT_DROP;
  const uint32_t wait_ms = (e->epoch - e->received) * 1000UL;   // at most 7 days: fits
  return now_ms - e->received_ms >= wait_ms ? AT_RUN : AT_WAIT;
}

// The first held command that is due (to run or to drop), or -1.
AT_SHARED int atNextDue(const AtTable* t, uint32_t now, uint32_t now_ms, bool clock_trusted, AtDue* what) {
  for (uint8_t i = 0; i < t->count; i++) {
    const AtDue d = atDue(&t->held[i], now, now_ms, clock_trusted);
    if (d != AT_WAIT) {
      if (what != NULL) *what = d;
      return i;
    }
  }
  return -1;
}

AT_SHARED void atRecord(AtTable* t, uint32_t id, uint32_t ran, const char* text) {
  for (int i = AT_RESULTS_KEPT - 1; i > 0; i--) t->results[i] = t->results[i - 1];
  t->results[0].id = id;
  t->results[0].ran = ran;
  size_t n = text != NULL ? strlen(text) : 0;
  if (n > AT_RESULT_TEXT) n = AT_RESULT_TEXT;
  if (n > 0) memcpy(t->results[0].text, text, n);
  t->results[0].text[n] = 0;
  if (t->result_count < AT_RESULTS_KEPT) t->result_count++;
}

// The file /at: version, count, then per entry id, epoch, received (u32 LE), length, command.
#define AT_FILE_MAX  (2 + AT_HELD_MAX * (13 + AT_COMMAND_MAX))

static inline void atPut32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static inline uint32_t atGet32(const uint8_t* p) {
  return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

AT_SHARED size_t atEncode(const AtTable* t, uint8_t* out, size_t size) {
  if (size < 2) return 0;
  size_t at = 2;
  out[0] = AT_FILE_VERSION;
  out[1] = t->count;
  for (uint8_t i = 0; i < t->count; i++) {
    const AtEntry* e = &t->held[i];
    if (at + 13 + e->len > size) return 0;
    atPut32(out + at, e->id);
    atPut32(out + at + 4, e->epoch);
    atPut32(out + at + 8, e->received);
    out[at + 12] = e->len;
    memcpy(out + at + 13, e->command, e->len);
    at += 13 + e->len;
  }
  return at;
}

// Entries come back marked from_file. A damaged file holds nothing: a command is never run
// from a guess.
AT_SHARED bool atDecode(const uint8_t* in, size_t len, AtTable* t) {
  t->count = 0;
  if (in == NULL || len < 2 || in[0] != AT_FILE_VERSION || in[1] > AT_HELD_MAX) return false;
  size_t at = 2;
  AtTable tmp;
  atReset(&tmp);
  for (uint8_t i = 0; i < in[1]; i++) {
    if (at + 13 > len) return false;
    AtEntry* e = &tmp.held[i];
    e->id = atGet32(in + at);
    e->epoch = atGet32(in + at + 4);
    e->received = atGet32(in + at + 8);
    e->len = in[at + 12];
    e->from_file = true;
    if (e->len == 0 || e->len > AT_COMMAND_MAX || at + 13 + e->len > len) return false;
    memcpy(e->command, in + at + 13, e->len);
    e->command[e->len] = 0;
    at += 13 + e->len;
  }
  memcpy(t->held, tmp.held, sizeof(t->held));
  t->count = in[1];
  return true;
}

// `at`: what is held (counter@moment) and the newest results, cut to the reply's size.
AT_SHARED void atDescribe(const AtTable* t, char* out, size_t size) {
  if (out == NULL || size == 0) return;
  size_t used = (size_t)snprintf(out, size, "> held %u", (unsigned)t->count);
  for (uint8_t i = 0; i < t->count && used < size; i++) {
    used += (size_t)snprintf(out + used, size - used, "%s%lu@%lu", i == 0 ? ": " : ", ",
                             (unsigned long)t->held[i].id, (unsigned long)t->held[i].epoch);
  }
  for (uint8_t i = 0; i < t->result_count && used < size; i++) {
    used += (size_t)snprintf(out + used, size - used, "%s%lu: %s", i == 0 ? "; ran " : ", ",
                             (unsigned long)t->results[i].id, t->results[i].text);
  }
}
