#pragma once
#include <stdint.h>
#include <stddef.h>

// The companion's queue of messages that wait for the app (lou-22): two ways a message used to be
// lost, closed. Pure; pinned by test/test_waiting_messages.
//
// 1. Handing over. MeshCore takes a message off the queue the moment the app asks for it; when the
//    link drops before the app has it, it is gone. Here the message stays at the head of the queue
//    until the app asks for the next one, which is its word that the last one arrived. After a
//    link that dropped, or an app that started over, the head is handed out again: an app may then
//    see one message twice, never lose one.
//
// 2. Power-off. The queue lives in memory. When the radio powers itself off (low battery, or the
//    owner's command or button) the waiting messages are written to a file once and read back at
//    the next start. The file is removed when it has been read, so nothing is restored twice, and
//    it is capped: the newest messages are the ones kept.

// --- 1. handing over ---------------------------------------------------------------------------

class QueueHandover {
  bool _handed = false;
public:
  bool handed() const { return _handed; }

  // The app asks for the next message. True when the head was handed out before and is now known
  // to have arrived: the caller removes it from the queue, then serves the (new) head.
  bool appAsksNext() {
    bool arrived = _handed;
    _handed = false;
    return arrived;
  }
  // The head was written to the link ([ok]) or could not be.
  void served(bool ok) { _handed = ok; }
  // The link dropped, another connection took over, or the app started over: whatever was handed
  // out may not have arrived.
  void linkLost() { _handed = false; }
  // The queue was full and the message at [position] was thrown out to make room.
  void removed(int position) { if (position == 0) _handed = false; }
};

// --- 2. the file ---------------------------------------------------------------------------------
// [ 'L' 'W' ][ version 1 ][ count, 2 bytes LE ] then count times [ length 1 ][ the frame ].

#define WAITING_FILE_NAME      "/lou_waiting"
#define WAITING_FILE_VERSION   1
#define WAITING_HEADER_LEN     5
#define WAITING_FILE_CAP       16384   // bytes: a board's file system is small, and one write must not fill it

static inline void waitingHeader(uint8_t out[WAITING_HEADER_LEN], uint16_t count) {
  out[0] = 'L';
  out[1] = 'W';
  out[2] = WAITING_FILE_VERSION;
  out[3] = (uint8_t)(count & 0xFF);
  out[4] = (uint8_t)(count >> 8);
}

// The count in a header, or -1 when it is no header of this version.
static inline int waitingHeaderCount(const uint8_t in[WAITING_HEADER_LEN]) {
  if (in[0] != 'L' || in[1] != 'W' || in[2] != WAITING_FILE_VERSION) return -1;
  return in[3] | (in[4] << 8);
}

// Which messages fit the file: the index of the first one saved, so that the newest are kept and
// the file stays within [cap]. [lens] are the frames' lengths, oldest first.
static inline int waitingFirstToSave(const uint8_t lens[], int count, uint32_t cap = WAITING_FILE_CAP) {
  uint32_t used = WAITING_HEADER_LEN;
  int first = count;
  while (first > 0) {
    uint32_t need = 1u + lens[first - 1];
    if (used + need > cap) break;
    used += need;
    first--;
  }
  return first;
}

// A frame length a record may have.
static inline bool waitingLengthOk(uint8_t len, uint8_t max_frame) {
  return len > 0 && len <= max_frame;
}
