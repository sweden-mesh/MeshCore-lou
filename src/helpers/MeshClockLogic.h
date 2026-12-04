#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "RtcBackup.h"

// The owner's mesh clock (lou-21, L21-I5; operator 2026-11-30: "take time only from nodes of
// the same owner, no vote of strangers"). A node whose clock is set puts a tag in its adverts
// that only a node holding the same command key can make or check: the advert's Feat1 field
// (2 bytes, which stock parsers read and skip, AdvertDataHelpers.h), holding
//
//   SHA-256("mcc3/clock|" || command key || node key || advert timestamp)[0:2]
//
// The advert's signature already proves the node made the timestamp; the tag says that the
// node is the owner's, and as the timestamp is inside it, it cannot be copied into another
// advert. A node of the same owner then takes the advert's time: always while its own clock
// was never set, and forward only, by more than MESH_CLOCK_STEP_SECS, once it is set. A clock
// that is ahead comes back only by the owner's own signed `time` (L21-A13).
#define MESH_CLOCK_LABEL       "mcc3/clock|"
#define MESH_CLOCK_FLOOR       1793491200UL   // 2026-11-01: before lou-21 was built, never set
#define MESH_CLOCK_STEP_SECS   120

#define MESH_CLOCK_TAG_INPUT   (sizeof(MESH_CLOCK_LABEL) - 1 + 32 + 32 + 4)

// What the tag hashes, into `msg` (MESH_CLOCK_TAG_INPUT bytes); the caller takes SHA-256 of it
// and the first two bytes, little-endian, are the tag.
static inline size_t meshClockTagInput(const uint8_t command_key[32], const uint8_t node_key[32],
                                       uint32_t timestamp, uint8_t* msg) {
  size_t at = sizeof(MESH_CLOCK_LABEL) - 1;
  memcpy(msg, MESH_CLOCK_LABEL, at);
  memcpy(&msg[at], command_key, 32); at += 32;
  memcpy(&msg[at], node_key, 32); at += 32;
  msg[at++] = (uint8_t)timestamp;
  msg[at++] = (uint8_t)(timestamp >> 8);
  msg[at++] = (uint8_t)(timestamp >> 16);
  msg[at++] = (uint8_t)(timestamp >> 24);
  return at;
}

// Whether a node puts the tag in its adverts: only a clock that is set.
static inline bool meshClockOffers(uint32_t clock) {
  return clock >= MESH_CLOCK_FLOOR;
}

// The time to set from an advert of the same owner with `timestamp`, or 0 to keep the clock.
// `build`: this image's build day (rtcBuildDayEpoch), 0 for none. A time that cannot be the present
// is not taken: one owner node whose clock ran ahead (a companion in 2072, 2026-12-04) would
// otherwise carry the owner's other nodes there, and none of them could be set back by hand.
static inline uint32_t meshClockTake(uint32_t clock, uint32_t timestamp, uint32_t build = 0) {
  if (timestamp < MESH_CLOCK_FLOOR || !rtcTimePlausible(timestamp, build)) return 0;
  if (clock < MESH_CLOCK_FLOOR) return timestamp;
  return timestamp > clock + MESH_CLOCK_STEP_SECS ? timestamp : 0;
}

// The app data with the tag in Feat1 (flags bit 0x20, after the position when there is one),
// in `out`; its length, or 0 when the advert already has a Feat1 or the tag does not fit.
static inline size_t meshClockAddTag(const uint8_t* app_data, size_t len, uint16_t tag, uint8_t* out,
                                     size_t out_size) {
  if (app_data == NULL || len == 0 || len + 2 > out_size || (app_data[0] & 0x20) != 0) return 0;
  const size_t at = 1 + ((app_data[0] & 0x10) ? 8 : 0);
  if (at > len) return 0;
  memcpy(out, app_data, at);
  out[0] |= 0x20;
  out[at] = (uint8_t)tag;
  out[at + 1] = (uint8_t)(tag >> 8);
  memcpy(&out[at + 2], &app_data[at], len - at);
  return len + 2;
}
