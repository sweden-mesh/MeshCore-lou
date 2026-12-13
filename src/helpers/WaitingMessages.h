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

// --- 1b. the lazy save -------------------------------------------------------------------------
// Operator 2026-12-05: "lazy-save, configurable, default off". With `set waiting.save <minutes>`
// the list is written at most once in that many minutes, and only when it changed since the last
// write: the first change starts the wait, later ones ride along. A crash then loses at most what
// came in during that wait, against everything waiting when it is off. 0 is off; the save at an
// orderly power-off stays either way.
#define WAITING_SAVE_MAX_MINUTES 60

struct WaitingLazySave {
  bool dirty = false;
  uint32_t due = 0;
  void changed(uint32_t now_ms, uint8_t minutes) {
    if (minutes == 0 || dirty) return;
    dirty = true;
    due = now_ms + (uint32_t)minutes * 60000UL;
  }
  // True once per wait, when the list changed and the wait is over.
  bool saveNow(uint32_t now_ms, uint8_t minutes) {
    if (minutes == 0 || !dirty || (int32_t)(now_ms - due) < 0) return false;
    dirty = false;
    return true;
  }
};

static inline bool waitingSaveSettingOk(int minutes) {
  return minutes >= 0 && minutes <= WAITING_SAVE_MAX_MINUTES;
}

// After the messages saved at the last power-off were read at start ([count] in the header, [loaded]
// taken into the queue): whether the file is to be written empty now. The file itself is always
// kept, because on SPIFFS a missing file costs a scan of the whole file system at every look
// (backlog L22-X34). With the lazy save on it stays as it is, the fallback until the next save; a
// file that held nothing is not written again, so a start costs no write; an unreadable one
// (count -1), or one whose records were all damaged, is written empty once.
// Messages that were read are not emptied here: the file keeps them until the app has taken them
// (WaitingRestored below). Emptied at start, a second start before the app came lost them all
// (backlog L22-X30).
static inline bool waitingEmptyAfterLoad(int count, int loaded, uint8_t lazy_minutes) {
  return lazy_minutes == 0 && (count < 0 || (count > 0 && loaded == 0));
}

// The messages restored at start, while the file still holds them. Armed with how many were loaded
// (lazy save off only); each one that leaves the queue counts down, whether the app took it or a
// full queue threw it out. When the last has gone the file is written empty: one write, after the
// app has read them, never at start. A start before that restores them again, so the app may see
// some twice (it drops repeats), never none.
struct WaitingRestored {
  int left = 0;
  void loaded(int n) { left = n > 0 ? n : 0; }
  // A message left the queue from [position]. True once, when the last restored one has gone.
  bool leftQueue(int position) {
    if (left <= 0 || position < 0 || position >= left) return false;
    return --left == 0;
  }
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
