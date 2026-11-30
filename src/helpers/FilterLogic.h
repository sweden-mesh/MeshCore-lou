#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The forwarding filter (lou-21, L21-I4; operator 2026-11-30: set, read and switched live over
// the command plane like any admitted setting, a new rule starting in dry run). Up to
// FILTER_RULES rules, each a set of conditions that must all hold for a packet this node would
// forward. A rule in dry run counts what it matches and drops nothing; one switched on drops it
// (docs/filter.md). Only forwarding is filtered: what the node hears and sends itself is not.
//
//   type=<advert|txt|grp|data|req|resp|ack|anon|path|trace|multi|control|raw|0-15>
//   route=flood|direct
//   hops>N           the path already holds more than N hops (0-63)
//   unscoped         a flood with no transport code (no region)
//   from=<hex>       2-8 hex: an advert's sender key, else the first hop of the path
//   reserve=P        only while the channel is busy at least P per mille (1-1000) and the
//                    packet is not scoped to the region home or below it
//
// Pure logic: the caller fills FilterFacts from the packet and owns the rules.
#define FILTER_RULES        8
#define FILTER_FROM_MAX     4
#define FILTER_ANY          0xFF
#define FILTER_ROUTE_ANY    0
#define FILTER_ROUTE_FLOOD  1
#define FILTER_ROUTE_DIRECT 2
#define FILTER_TEXT_MAX     72

struct FilterRule {
  bool used;
  bool active;              // drops; false: dry run, counts only
  uint8_t type;             // payload type, FILTER_ANY for any
  uint8_t route;            // FILTER_ROUTE_*
  uint8_t hops_over;        // the condition hops>N is N + 1; 0 none
  bool unscoped;
  uint8_t from_len;         // bytes of `from`, 0 none
  uint8_t from[FILTER_FROM_MAX];
  uint16_t reserve;         // per mille, 0 none
  uint32_t matched;         // since boot
};

struct FilterFacts {
  uint8_t type;
  bool flood;
  uint8_t hops;
  bool scoped;              // carries a transport code
  bool in_home;             // scoped to the region home or below it
  const uint8_t* origin;    // the advert's key, or the path's first hop; NULL for none
  uint8_t origin_len;
  uint32_t load_permille;
};

static const char* const FILTER_TYPE_NAMES[16] = {
  "req", "resp", "txt", "ack", "advert", "grp", "data", "anon",
  "path", "trace", "multi", "control", NULL, NULL, NULL, "raw",
};

static inline bool filterRuleMatches(const FilterRule* r, const FilterFacts* f) {
  if (!r->used) return false;
  if (r->type != FILTER_ANY && r->type != f->type) return false;
  if (r->route == FILTER_ROUTE_FLOOD && !f->flood) return false;
  if (r->route == FILTER_ROUTE_DIRECT && f->flood) return false;
  if (r->hops_over != 0 && f->hops < r->hops_over) return false;
  if (r->unscoped && (!f->flood || f->scoped)) return false;
  if (r->from_len != 0 && (f->origin == NULL || f->origin_len < r->from_len ||
                           memcmp(f->origin, r->from, r->from_len) != 0)) return false;
  if (r->reserve != 0 && (f->load_permille < r->reserve || f->in_home)) return false;
  return true;
}

// Every rule that matches counts it; true when one of them is on, so the packet is dropped.
static inline bool filterDrops(FilterRule* rules, int count, const FilterFacts* f) {
  bool drop = false;
  for (int i = 0; i < count; i++) {
    if (!filterRuleMatches(&rules[i], f)) continue;
    rules[i].matched++;
    if (rules[i].active) drop = true;
  }
  return drop;
}

static inline int filterHexNibble(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// A whole number in [lo, hi] from `s` up to `end`.
static inline bool filterNumber(const char* s, const char* end, uint32_t lo, uint32_t hi, uint32_t* out) {
  if (s == end || end - s > 5) return false;
  uint32_t v = 0;
  for (const char* p = s; p < end; p++) {
    if (*p < '0' || *p > '9') return false;
    v = v * 10 + (uint32_t)(*p - '0');
  }
  if (v < lo || v > hi) return false;
  *out = v;
  return true;
}

// The conditions as typed after `filter add`, space-separated, each at most once. A new rule is
// in dry run. False for anything else, or for no condition at all.
static inline bool filterParse(const char* text, FilterRule* r) {
  if (text == NULL) return false;
  memset(r, 0, sizeof(*r));
  r->type = FILTER_ANY;
  bool any = false, seen_type = false;
  const char* p = text;
  while (*p != 0) {
    while (*p == ' ') p++;
    if (*p == 0) break;
    const char* end = p;
    while (*end != 0 && *end != ' ') end++;
    const size_t n = (size_t)(end - p);
    uint32_t v;
    if (n > 5 && memcmp(p, "type=", 5) == 0 && !seen_type) {
      const char* name = p + 5;
      const size_t nl = n - 5;
      int t = -1;
      for (int i = 0; i < 16; i++) {
        if (FILTER_TYPE_NAMES[i] != NULL && strlen(FILTER_TYPE_NAMES[i]) == nl && memcmp(FILTER_TYPE_NAMES[i], name, nl) == 0) t = i;
      }
      if (t < 0 && filterNumber(name, end, 0, 15, &v)) t = (int)v;
      if (t < 0) return false;
      r->type = (uint8_t)t;
      seen_type = true;
    } else if (n == 11 && memcmp(p, "route=flood", 11) == 0 && r->route == FILTER_ROUTE_ANY) {
      r->route = FILTER_ROUTE_FLOOD;
    } else if (n == 12 && memcmp(p, "route=direct", 12) == 0 && r->route == FILTER_ROUTE_ANY) {
      r->route = FILTER_ROUTE_DIRECT;
    } else if (n > 5 && memcmp(p, "hops>", 5) == 0 && r->hops_over == 0 && filterNumber(p + 5, end, 0, 63, &v)) {
      r->hops_over = (uint8_t)(v + 1);
    } else if (n == 8 && memcmp(p, "unscoped", 8) == 0 && !r->unscoped) {
      r->unscoped = true;
    } else if (n > 5 && memcmp(p, "from=", 5) == 0 && r->from_len == 0) {
      const size_t hex = n - 5;
      if (hex < 2 || hex > 2 * FILTER_FROM_MAX || (hex & 1) != 0) return false;
      for (size_t i = 0; i < hex / 2; i++) {
        const int hi = filterHexNibble(p[5 + 2 * i]), lo = filterHexNibble(p[6 + 2 * i]);
        if (hi < 0 || lo < 0) return false;
        r->from[i] = (uint8_t)((hi << 4) | lo);
      }
      r->from_len = (uint8_t)(hex / 2);
    } else if (n > 8 && memcmp(p, "reserve=", 8) == 0 && r->reserve == 0 && filterNumber(p + 8, end, 1, 1000, &v)) {
      r->reserve = (uint16_t)v;
    } else {
      return false;
    }
    any = true;
    p = end;
  }
  if (!any) return false;
  r->used = true;
  return true;
}

// The rule as `filter add` takes it, into `out` (FILTER_TEXT_MAX); its length.
static inline int filterFormat(const FilterRule* r, char* out, size_t size) {
  int n = 0;
  out[0] = 0;
  #define FILTER_PUT(...) do { if (n < (int)size) n += snprintf(&out[n], size - n, __VA_ARGS__); } while (0)
  if (r->type != FILTER_ANY) {
    if (FILTER_TYPE_NAMES[r->type & 15] != NULL) FILTER_PUT("%stype=%s", n ? " " : "", FILTER_TYPE_NAMES[r->type & 15]);
    else FILTER_PUT("%stype=%u", n ? " " : "", (unsigned)r->type);
  }
  if (r->route != FILTER_ROUTE_ANY) FILTER_PUT("%sroute=%s", n ? " " : "", r->route == FILTER_ROUTE_FLOOD ? "flood" : "direct");
  if (r->hops_over != 0) FILTER_PUT("%shops>%u", n ? " " : "", (unsigned)(r->hops_over - 1));
  if (r->unscoped) FILTER_PUT("%sunscoped", n ? " " : "");
  if (r->from_len != 0) {
    FILTER_PUT("%sfrom=", n ? " " : "");
    for (int i = 0; i < r->from_len; i++) FILTER_PUT("%02X", r->from[i]);
  }
  if (r->reserve != 0) FILTER_PUT("%sreserve=%u", n ? " " : "", (unsigned)r->reserve);
  #undef FILTER_PUT
  return n < (int)size ? n : (int)size - 1;
}

// /filter, version 1: version, then FILTER_RULES rules of FILTER_RULE_BYTES each: used, active,
// type, route, hops_over, unscoped, from_len, from (4), reserve (u16 LE). A short file or an
// unknown version is no rules; a rule that does not make sense is dropped.
#define FILTER_CONFIG_VERSION  1
#define FILTER_RULE_BYTES      13
#define FILTER_CONFIG_BYTES    (1 + FILTER_RULES * FILTER_RULE_BYTES)

static inline size_t filterEncode(const FilterRule* rules, uint8_t* out, size_t size) {
  if (size < FILTER_CONFIG_BYTES) return 0;
  out[0] = FILTER_CONFIG_VERSION;
  for (int i = 0; i < FILTER_RULES; i++) {
    const FilterRule* r = &rules[i];
    uint8_t* b = &out[1 + i * FILTER_RULE_BYTES];
    b[0] = r->used; b[1] = r->active; b[2] = r->type; b[3] = r->route; b[4] = r->hops_over;
    b[5] = r->unscoped; b[6] = r->from_len;
    memcpy(&b[7], r->from, FILTER_FROM_MAX);
    b[11] = (uint8_t)(r->reserve & 0xFF);
    b[12] = (uint8_t)(r->reserve >> 8);
  }
  return FILTER_CONFIG_BYTES;
}

static inline void filterDecode(const uint8_t* in, size_t len, FilterRule* rules) {
  memset(rules, 0, sizeof(FilterRule) * FILTER_RULES);
  if (in == NULL || len < FILTER_CONFIG_BYTES || in[0] != FILTER_CONFIG_VERSION) return;
  for (int i = 0; i < FILTER_RULES; i++) {
    const uint8_t* b = &in[1 + i * FILTER_RULE_BYTES];
    FilterRule r = {};
    r.used = b[0] == 1;
    r.active = b[1] == 1;
    r.type = (b[2] <= 15 || b[2] == FILTER_ANY) ? b[2] : FILTER_ANY;
    r.route = b[3] <= FILTER_ROUTE_DIRECT ? b[3] : FILTER_ROUTE_ANY;
    r.hops_over = b[4] <= 64 ? b[4] : 0;
    r.unscoped = b[5] == 1;
    r.from_len = b[6] <= FILTER_FROM_MAX ? b[6] : 0;
    memcpy(r.from, &b[7], FILTER_FROM_MAX);
    r.reserve = (uint16_t)(b[11] | (b[12] << 8));
    if (r.reserve > 1000) r.reserve = 0;
    const bool any = r.type != FILTER_ANY || r.route != FILTER_ROUTE_ANY || r.hops_over != 0 || r.unscoped ||
                     r.from_len != 0 || r.reserve != 0;
    if (r.used && any) rules[i] = r;
  }
}

// The first free rule, or -1.
static inline int filterFree(const FilterRule* rules) {
  for (int i = 0; i < FILTER_RULES; i++) if (!rules[i].used) return i;
  return -1;
}
