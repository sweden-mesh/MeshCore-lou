#pragma once

#include <stdint.h>

#define REGION_DENY_FLOOD   0x01
#define REGION_DENY_DIRECT  0x02   // reserved for future

struct RegionEntry {
  uint16_t id;
  uint16_t parent;
  uint8_t flags;
  char name[31];

  bool isWildcard() const { return id == 0; }
};

// accept all alpha-num or accented characters, but exclude most punctuation chars
inline bool region_is_name_char(uint8_t c) {
  return c == '-' || c == '$' || c == '#' || (c >= '0' && c <= '9') || c >= 'A';
}
