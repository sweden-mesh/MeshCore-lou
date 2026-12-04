#pragma once
#include <stdint.h>
#include <string.h>

// A second copy of what a companion must not lose (lou-22): its key, which is who it is to
// everyone it has talked to, and its settings. Pure; pinned by test/test_two_copies.
//
// At every start both copies are looked at. A sound first copy is the truth, and the second is
// made to match it (once, only when it differs). A first copy that is missing or damaged is
// replaced from a sound second one. Only when both are bad is there nothing to restore, and the
// radio does what MeshCore does: a new key, default settings.
//
// A save writes the first copy only. The second is written at the next start, from a first copy
// that was read back and found sound: a save that was cut off by a power-off can damage one copy,
// never both.

enum TwoCopiesAct : uint8_t {
  TWO_COPIES_USE_FIRST = 0,            // both sound and alike: nothing to write
  TWO_COPIES_REFRESH_SECOND = 1,       // the first is sound, the second missing, damaged or older: copy first to second
  TWO_COPIES_RESTORE_FIRST = 2,        // the first is bad, the second sound: copy second to first and use it
  TWO_COPIES_NOTHING = 3,              // neither is sound
};

static inline TwoCopiesAct twoCopies(bool first_sound, bool second_sound, bool alike) {
  if (first_sound) return (second_sound && alike) ? TWO_COPIES_USE_FIRST : TWO_COPIES_REFRESH_SECOND;
  return second_sound ? TWO_COPIES_RESTORE_FIRST : TWO_COPIES_NOTHING;
}

// Whether `word` occurs in a text read in pieces (a settings file, 64 bytes at a time). On a
// mismatch the longest end of what matched so far that begins the word is kept, so a word that
// repeats its own start ("lou_lowbatt" after "lou_lo") is still found.
struct WordInText {
  const char* _w;
  int at = 0;
  bool seen = false;
  explicit WordInText(const char* w) : _w(w) { }
  void feed(const uint8_t* text, int len) {
    for (int i = 0; i < len && !seen; i++) {
      const uint8_t c = text[i];
      int next = at;
      while (true) {
        if (c == (uint8_t)_w[next]) { next++; break; }
        if (next == 0) break;
        // the longest proper end of _w[0..next) that is also its start
        int k = next - 1;
        while (k > 0 && memcmp(_w, _w + next - k, k) != 0) k--;
        next = k;
      }
      at = next;
      if (_w[at] == 0) seen = true;
    }
  }
};

// A key file's bytes as they must not be: flash that was erased reads all 0xFF, a file cut off
// reads zeros. A real key is neither. (Whether the public half belongs to the private half is
// checked by the caller, which has the mathematics for it.)
static inline bool keyBytesPlausible(const uint8_t* key, int len) {
  if (len <= 0) return false;
  bool all_zero = true, all_ff = true;
  for (int i = 0; i < len; i++) {
    if (key[i] != 0x00) all_zero = false;
    if (key[i] != 0xFF) all_ff = false;
  }
  return !all_zero && !all_ff;
}
