#pragma once

// The transmit budgets, carried across a restart the command plane can cause (L22-X35).
//
// Every budget that bounds what a signed command may put on the air lives in RAM: the
// command plane's fifty commands and two triggers an hour, its answers over the mesh, the
// relay's flood gaps, airtime and hundred floods a day, and the guests' share of those. And
// `reboot`, `clkreboot` and `ota update` are admitted on both roads (operator 2026-10-08,
// 2026-11-17). So without this a signed key resets every limit with one command: `reboot`,
// then two more triggers, fifty times an hour; the relay's daily hundred becomes the burst
// gap's one a minute. The rule it breaks is the plane's first: a rate limit applies even to
// validly signed commands (CLAUDE.md).
//
// So the state is written just before such a restart runs, and read once at the next start,
// then removed: a power cut, which no command can cause, still starts afresh, and a stale
// file can never restrict a later start. A budget only ever pulls a remembered time that is
// later than its clock back to now, so a clock that comes up behind costs allowance and
// never mints it.
//
// Explicit little-endian fields behind a version and a length, not a struct copy: an update
// that changes a struct's layout must not read a neighbour's bytes as a count. A file that
// does not parse is ignored (the budgets start afresh, as before this file existed).

#include <stdint.h>
#include <string.h>
#include "MqttControlLogic.h"
#include "MqttControlV3.h"

#define TRANSMIT_BUDGET_FILE     "/txbudget"
#define TRANSMIT_BUDGET_VERSION  2   // 2: auto-reply's reply budgets (L22-X36)
#define TRANSMIT_BUDGET_MAX      1024
#define TRANSMIT_BUDGET_REPLIES  4      // auto-reply's lanes (3) and its private path

// The commands that restart the node and that the plane admits. Matched as the console
// matches them (CommonCLI: a prefix for `reboot` and `clkreboot`), so nothing that restarts
// can slip past by its spelling.
static inline bool transmitBudgetRestartCommand(const char* command) {
  if (command == NULL) return false;
  while (*command == ' ') command++;
  return memcmp(command, "reboot", 6) == 0 || memcmp(command, "clkreboot", 9) == 0 ||
         memcmp(command, "ota update", 10) == 0;
}

struct TransmitBudgetWriter {
  uint8_t* out;
  size_t cap, n;
  bool ok;
  void u8(uint8_t v) { if (n + 1 > cap) { ok = false; return; } out[n++] = v; }
  void u32(uint32_t v) { for (int i = 0; i < 4; i++) u8((uint8_t)(v >> (8 * i))); }
  void bytes(const uint8_t* b, size_t len) { for (size_t i = 0; i < len; i++) u8(b[i]); }
};

struct TransmitBudgetReader {
  const uint8_t* in;
  size_t len, n;
  bool ok;
  uint8_t u8() { if (n + 1 > len) { ok = false; return 0; } return in[n++]; }
  uint32_t u32() { uint32_t v = 0; for (int i = 0; i < 4; i++) v |= (uint32_t)u8() << (8 * i); return v; }
  void bytes(uint8_t* b, size_t count) { for (size_t i = 0; i < count; i++) b[i] = u8(); }
};

template <int SLOTS>
static inline void transmitBudgetPut(TransmitBudgetWriter* w, const SlidingBudgetOf<SLOTS>& b) {
  w->u8(b.used);
  for (uint8_t i = 0; i < b.used; i++) w->u32(b.stamps[i]);
}

// A count over the budget's own maximum is a file from another build: refused, not clamped.
template <int SLOTS>
static inline void transmitBudgetGet(TransmitBudgetReader* r, SlidingBudgetOf<SLOTS>* b) {
  const uint8_t used = r->u8();
  if (used > b->maximum) { r->ok = false; return; }
  uint32_t stamps[SLOTS];
  for (uint8_t i = 0; i < used; i++) stamps[i] = r->u32();
  if (!r->ok) return;
  b->used = used;
  for (uint8_t i = 0; i < used; i++) b->stamps[i] = stamps[i];
}

static inline void transmitBudgetPutAir(TransmitBudgetWriter* w, const MqttCtrlAirBudget& a) {
  w->u32(a.start);
  w->u32(a.spent_ms);
  w->u8(a.counted);
}

static inline void transmitBudgetGetAir(TransmitBudgetReader* r, MqttCtrlAirBudget* a) {
  a->start = r->u32();
  a->spent_ms = r->u32();
  a->counted = r->u8();
}

static inline void transmitBudgetPutCount(TransmitBudgetWriter* w, const Mcc3GuestCount& c) {
  w->bytes(c.prefix, 4);
  w->u8(c.floods);
  w->u32(c.last_counter);
  w->u8(c.used ? 1 : 0);
}

static inline void transmitBudgetGetCount(TransmitBudgetReader* r, Mcc3GuestCount* c) {
  r->bytes(c->prefix, 4);
  c->floods = r->u8();
  c->last_counter = r->u32();
  c->used = r->u8() != 0;
}

// The budgets as bytes; 0 when `cap` is too small. `relay` and `guests` may be NULL (a build
// without the relay), and are then written as absent. `replies` are auto-reply's budgets
// (L22-X36: each lane's and the private path's; `reply_count` 0 in a build without it): a key
// holder who alternates `reboot` with tests would otherwise get a fresh ten replies each time.
static inline size_t transmitBudgetEncode(const MqttCtrlBudget& commands, const MqttCtrlBudget& triggers,
                                          const MqttCtrlAirBudget& mesh_answers,
                                          const MqttCtrlRelayBudget* relay, const Mcc3Guests* guests,
                                          SlidingBudget* const* replies, uint8_t reply_count,
                                          uint8_t* out, size_t cap) {
  TransmitBudgetWriter w = { out, cap, 0, true };
  w.u8(TRANSMIT_BUDGET_VERSION);
  transmitBudgetPut(&w, commands);
  transmitBudgetPut(&w, triggers);
  transmitBudgetPutAir(&w, mesh_answers);
  w.u8(relay ? 1 : 0);
  if (relay) {
    transmitBudgetPutAir(&w, relay->air);
    w.u32(relay->last_flood);
    w.u32(relay->day_start);
    for (int i = 0; i < MQTTCTRL_RELAY_WIDE_AN_HOUR; i++) w.u32(relay->wide_at[i]);
    w.u8(relay->day_floods);
    w.u8(relay->wide_used);
    w.u8(relay->any_flood ? 1 : 0);
  }
  w.u8(guests ? 1 : 0);
  if (guests) {
    w.u32(guests->day);
    for (int i = 0; i < MCC3_GUEST_RING; i++) transmitBudgetPutCount(&w, guests->key[i]);
    for (int i = 0; i < MCC3_GUEST_RING; i++) transmitBudgetPutCount(&w, guests->target[i]);
    w.u8(guests->key_next);
    w.u8(guests->target_next);
    w.u8(guests->floods);
  }
  w.u8(reply_count);
  for (uint8_t i = 0; i < reply_count; i++) transmitBudgetPut(&w, *replies[i]);
  return w.ok ? w.n : 0;
}

// Reads what transmitBudgetEncode wrote into the budgets given. All or nothing: on any
// mismatch (version, a count over its maximum, a part present in the file and not in this
// build or the reverse, a short or long file) nothing is changed and false comes back.
static inline bool transmitBudgetDecode(const uint8_t* in, size_t len, MqttCtrlBudget* commands,
                                        MqttCtrlBudget* triggers, MqttCtrlAirBudget* mesh_answers,
                                        MqttCtrlRelayBudget* relay, Mcc3Guests* guests,
                                        SlidingBudget* const* replies, uint8_t reply_count) {
  TransmitBudgetReader r = { in, len, 0, true };
  if (r.u8() != TRANSMIT_BUDGET_VERSION || !r.ok) return false;
  MqttCtrlBudget c = *commands, t = *triggers;
  MqttCtrlAirBudget m;
  transmitBudgetGet(&r, &c);
  transmitBudgetGet(&r, &t);
  transmitBudgetGetAir(&r, &m);
  if (!r.ok || r.u8() != (relay ? 1 : 0)) return false;
  MqttCtrlRelayBudget rb;
  if (relay) {
    transmitBudgetGetAir(&r, &rb.air);
    rb.last_flood = r.u32();
    rb.day_start = r.u32();
    for (int i = 0; i < MQTTCTRL_RELAY_WIDE_AN_HOUR; i++) rb.wide_at[i] = r.u32();
    rb.day_floods = r.u8();
    rb.wide_used = r.u8();
    rb.any_flood = r.u8() != 0;
    if (rb.wide_used > MQTTCTRL_RELAY_WIDE_AN_HOUR) return false;
  }
  if (!r.ok || r.u8() != (guests ? 1 : 0)) return false;
  Mcc3Guests g;
  if (guests) {
    memset(&g, 0, sizeof(g));
    g.day = r.u32();
    for (int i = 0; i < MCC3_GUEST_RING; i++) transmitBudgetGetCount(&r, &g.key[i]);
    for (int i = 0; i < MCC3_GUEST_RING; i++) transmitBudgetGetCount(&r, &g.target[i]);
    g.key_next = r.u8();
    g.target_next = r.u8();
    g.floods = r.u8();
    if (g.key_next >= MCC3_GUEST_RING || g.target_next >= MCC3_GUEST_RING) return false;
  }
  if (!r.ok || r.u8() != reply_count || reply_count > TRANSMIT_BUDGET_REPLIES) return false;
  uint8_t reply_used[TRANSMIT_BUDGET_REPLIES];
  uint32_t reply_stamps[TRANSMIT_BUDGET_REPLIES][SLIDING_BUDGET_SLOTS];
  for (uint8_t i = 0; i < reply_count; i++) {
    reply_used[i] = r.u8();
    if (reply_used[i] > replies[i]->maximum) return false;
    for (uint8_t k = 0; k < reply_used[i]; k++) reply_stamps[i][k] = r.u32();
  }
  if (!r.ok || r.n != len) return false;
  *commands = c;
  *triggers = t;
  *mesh_answers = m;
  if (relay) *relay = rb;
  if (guests) *guests = g;
  for (uint8_t i = 0; i < reply_count; i++) {
    replies[i]->used = reply_used[i];
    for (uint8_t k = 0; k < reply_used[i]; k++) replies[i]->stamps[k] = reply_stamps[i][k];
  }
  return true;
}
