#pragma once
#include <stdint.h>
#include <string.h>

// A companion that sends a private message again by itself when no confirmation came (lou-22;
// after MeshCore-Solo). Pure; pinned by test/test_message_resend.
//
// MeshCore leaves the trying-again to the app, so a message is only tried again while the phone
// is connected and awake. With `resend` set to 1-5 the radio does it: after each wait without a
// confirmation it sends the same message again, up to that many extra times, the last one by
// flood. It is off (0) until an app that knows about it switches it on, and such an app stops its
// own retries: two layers that both try again would multiply the transmissions.
//
// Rules:
//   - only a message the app sends as its first attempt is taken; one the app marks as a retry is
//     the app's own business, and is sent once as always;
//   - every attempt has its own confirmation code (the attempt number is part of what is hashed).
//     A confirmation for any attempt, also a late one for an earlier attempt, ends the trying and
//     is reported to the app under the FIRST code, the one it was given when it sent;
//   - nothing is sent again before the wait MeshCore itself estimates for the attempt is over;
//   - at most RESEND_SLOTS messages are tried again at a time; one more is sent once, stock, and
//     the app is told so.

#define RESEND_MAX_EXTRA    5
#define RESEND_SLOTS        4
#define RESEND_TEXT_MAX     160     // MeshCore's MAX_TEXT_LEN
#define RESEND_KEY_LEN      6       // the recipient's key prefix, as the app's frame carries it

// What the radio tells the app (frame PUSH_CODE_LOU_RESEND): [code][kind][first code, 4][attempt][wait ms, 4]
#define RESEND_TOLD_AGAIN     1     // sent again; attempt = its number (1 = the first extra one), wait = the new estimate
#define RESEND_TOLD_GAVE_UP   2     // every attempt went unconfirmed
#define RESEND_TOLD_NOT_TAKEN 3     // sent once only: no free slot

static inline bool resendSettingOk(long extra) { return extra >= 0 && extra <= RESEND_MAX_EXTRA; }

struct ResendEntry {
  bool in_use;
  uint8_t key[RESEND_KEY_LEN];
  uint32_t timestamp;                       // the message's own, the same in every attempt
  char text[RESEND_TEXT_MAX + 1];
  uint32_t codes[RESEND_MAX_EXTRA + 1];     // the confirmation code of every attempt made so far
  uint8_t attempts_made;                    // 1 after the app's own send
  uint8_t extra_allowed;
  uint32_t sent_at;                         // millis of the latest attempt
  uint32_t wait;                            // millis to wait for its confirmation
};

class ResendList {
  ResendEntry _entries[RESEND_SLOTS];
public:
  ResendList() { memset(_entries, 0, sizeof(_entries)); }

  int pending() const {
    int n = 0;
    for (const ResendEntry& e : _entries) if (e.in_use) n++;
    return n;
  }
  const ResendEntry* at(int slot) const { return (slot >= 0 && slot < RESEND_SLOTS && _entries[slot].in_use) ? &_entries[slot] : NULL; }

  // The app sent a message. True when the radio takes over the trying-again.
  // [app_attempt] is the attempt number in the app's frame: anything but 0 is the app retrying.
  bool take(uint8_t extra_setting, uint8_t app_attempt, const uint8_t* key, uint32_t timestamp, const char* text,
            uint32_t first_code, uint32_t now, uint32_t wait) {
    if (extra_setting == 0 || extra_setting > RESEND_MAX_EXTRA || app_attempt != 0 || first_code == 0) return false;
    size_t len = strlen(text);
    if (len > RESEND_TEXT_MAX) return false;
    for (ResendEntry& e : _entries) {
      if (e.in_use) continue;
      memset(&e, 0, sizeof(e));
      e.in_use = true;
      memcpy(e.key, key, RESEND_KEY_LEN);
      e.timestamp = timestamp;
      memcpy(e.text, text, len + 1);
      e.codes[0] = first_code;
      e.attempts_made = 1;
      e.extra_allowed = extra_setting;
      e.sent_at = now;
      e.wait = wait;
      return true;
    }
    return false;
  }

  // A confirmation came in. True when it belongs to a message here, in any of its attempts: the
  // trying ends and [first_code] is the code the app knows the message by.
  bool confirmed(uint32_t code, uint32_t* first_code) {
    for (ResendEntry& e : _entries) {
      if (!e.in_use) continue;
      for (int i = 0; i < e.attempts_made; i++) {
        if (e.codes[i] != code) continue;
        *first_code = e.codes[0];
        e.in_use = false;
        return true;
      }
    }
    return false;
  }

  // The slot whose wait is over, or -1. Right across the wrap of the millisecond clock.
  int due(uint32_t now) const {
    for (int i = 0; i < RESEND_SLOTS; i++) {
      const ResendEntry& e = _entries[i];
      if (e.in_use && (uint32_t)(now - e.sent_at) >= e.wait) return i;
    }
    return -1;
  }

  // For a slot that is due: is there an attempt left?
  bool mayTryAgain(int slot) const {
    const ResendEntry* e = at(slot);
    return e != NULL && e->attempts_made <= e->extra_allowed;
  }
  // The number the next attempt carries in the packet (1 for the first extra one).
  uint8_t nextAttempt(int slot) const { const ResendEntry* e = at(slot); return e ? e->attempts_made : 0; }
  // The last attempt goes by flood: the direct way has failed every time before it.
  bool nextIsLast(int slot) const { const ResendEntry* e = at(slot); return e != NULL && e->attempts_made == e->extra_allowed; }

  // The next attempt was sent.
  void sentAgain(int slot, uint32_t code, uint32_t now, uint32_t wait) {
    if (!mayTryAgain(slot)) return;
    ResendEntry& e = _entries[slot];
    e.codes[e.attempts_made++] = code;
    e.sent_at = now;
    e.wait = wait;
  }

  // Ends the trying for a slot: every attempt went unconfirmed, or the message could not be sent.
  uint32_t drop(int slot) {
    if (at(slot) == NULL) return 0;
    _entries[slot].in_use = false;
    return _entries[slot].codes[0];
  }
};
