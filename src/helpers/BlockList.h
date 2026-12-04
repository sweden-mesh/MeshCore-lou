#pragma once
#include <stdint.h>
#include <string.h>
#include <stdio.h>

// A companion's short list of senders whose chat messages it throws away (lou-22; after
// FieldMesh's BlockList). Pure; pinned by test/test_block_list.
//
// Two kinds of sender, because MeshCore has two kinds of chat:
//   a key    a private message comes from a contact, known by its public key. An entry is the
//            first bytes of that key (6 to 32): the prefix the app shows.
//   a name   a group message carries no key, only the name its sender wrote in front of the text
//            ("name: text"). An entry is that name, matched exactly. A name can be faked, and so
//            can be dodged; it stops the ordinary nuisance, not a determined one.
// Only chat text is thrown away. Everything else a blocked radio sends (the answers of a repeater
// one is logged in to, adverts, telemetry) is untouched: a blocked repeater still works.

#define BLOCK_MAX_ENTRIES   8
#define BLOCK_DATA_LEN      32
#define BLOCK_KEY_MIN       6
#define BLOCK_KIND_KEY      1
#define BLOCK_KIND_NAME     2
#define BLOCK_FILE_NAME     "/lou_block"
#define BLOCK_FILE_VERSION  1
#define BLOCK_FILE_LEN      (3 + BLOCK_MAX_ENTRIES * (2 + BLOCK_DATA_LEN))

struct BlockEntry {
  uint8_t kind;                  // 0 = empty
  uint8_t len;                   // bytes of data in use
  uint8_t data[BLOCK_DATA_LEN];
};

class BlockList {
  BlockEntry _entries[BLOCK_MAX_ENTRIES];
public:
  BlockList() { clear(); }

  void clear() { memset(_entries, 0, sizeof(_entries)); }

  int count() const {
    int n = 0;
    for (const BlockEntry& e : _entries) if (e.kind) n++;
    return n;
  }
  // The [n]th entry in use (from 0), or NULL.
  const BlockEntry* at(int n) const {
    for (const BlockEntry& e : _entries) if (e.kind && n-- == 0) return &e;
    return NULL;
  }

  // 0 added, 1 already there, 2 the list is full, 3 not a usable key or name.
  int add(uint8_t kind, const uint8_t* data, int len) {
    if (kind == BLOCK_KIND_KEY ? (len < BLOCK_KEY_MIN || len > BLOCK_DATA_LEN) : (kind != BLOCK_KIND_NAME || len < 1 || len > BLOCK_DATA_LEN)) return 3;
    for (const BlockEntry& e : _entries) {
      if (e.kind == kind && e.len == len && memcmp(e.data, data, len) == 0) return 1;
    }
    for (BlockEntry& e : _entries) {
      if (e.kind) continue;
      e.kind = kind;
      e.len = (uint8_t)len;
      memcpy(e.data, data, len);
      return 0;
    }
    return 2;
  }
  int addName(const char* name) { return add(BLOCK_KIND_NAME, (const uint8_t*)name, (int)strlen(name)); }

  // Removes the [n]th entry in use (from 0). False when there is none.
  bool remove(int n) {
    for (BlockEntry& e : _entries) {
      if (e.kind && n-- == 0) { memset(&e, 0, sizeof(e)); return true; }
    }
    return false;
  }

  // A private message from the contact with this public key.
  bool blocksKey(const uint8_t* pub_key, int key_len) const {
    for (const BlockEntry& e : _entries) {
      if (e.kind == BLOCK_KIND_KEY && e.len <= key_len && memcmp(e.data, pub_key, e.len) == 0) return true;
    }
    return false;
  }

  // A group message's text as it arrives, "name: words". A text with no name in front is nobody's.
  bool blocksGroupText(const char* text) const {
    const char* colon = strstr(text, ": ");
    if (colon == NULL) return false;
    int len = (int)(colon - text);   // 0 for a text that starts with the colon: no entry is that short
    for (const BlockEntry& e : _entries) {
      if (e.kind == BLOCK_KIND_NAME && e.len == len && memcmp(e.data, text, len) == 0) return true;
    }
    return false;
  }

  // The file: [ 'L' 'B' ][ version ] then every slot as [ kind ][ len ][ 32 bytes ].
  void toBytes(uint8_t out[BLOCK_FILE_LEN]) const {
    out[0] = 'L';
    out[1] = 'B';
    out[2] = BLOCK_FILE_VERSION;
    uint8_t* at = &out[3];
    for (const BlockEntry& e : _entries) {
      *at++ = e.kind;
      *at++ = e.len;
      memcpy(at, e.data, BLOCK_DATA_LEN);
      at += BLOCK_DATA_LEN;
    }
  }
  // False (and an empty list) for anything that is no file of this version; a slot that makes no
  // sense is left empty.
  bool fromBytes(const uint8_t* in, int len) {
    clear();
    if (len != BLOCK_FILE_LEN || in[0] != 'L' || in[1] != 'B' || in[2] != BLOCK_FILE_VERSION) return false;
    const uint8_t* at = &in[3];
    for (int i = 0; i < BLOCK_MAX_ENTRIES; i++, at += 2 + BLOCK_DATA_LEN) {
      uint8_t kind = at[0], n = at[1];
      bool ok = (kind == BLOCK_KIND_KEY && n >= BLOCK_KEY_MIN && n <= BLOCK_DATA_LEN) ||
                (kind == BLOCK_KIND_NAME && n >= 1 && n <= BLOCK_DATA_LEN);
      if (!ok) continue;
      _entries[i].kind = kind;
      _entries[i].len = n;
      memcpy(_entries[i].data, &at[2], n);
    }
    return true;
  }
};

// Hex digits to bytes, for a key typed or sent by an app. Returns the number of bytes, or -1 when
// the text is not a whole number of hex pairs or does not fit.
static inline int blockHexToBytes(const char* hex, uint8_t* out, int max_len) {
  int n = (int)strlen(hex);
  if (n == 0 || n % 2 != 0 || n / 2 > max_len) return -1;
  for (int i = 0; i < n; i++) {
    char c = hex[i];
    int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    if (v < 0) return -1;
    if (i % 2 == 0) out[i / 2] = (uint8_t)(v << 4); else out[i / 2] |= (uint8_t)v;
  }
  return n / 2;
}

// One entry as the console shows it: "2 key 0a1b2c3d4e5f" or "3 name Somebody".
static inline int blockFormat(int n, const BlockEntry& e, char* out, size_t max_len) {
  if (max_len == 0) return 0;
  int used = snprintf(out, max_len, "%d %s ", n, e.kind == BLOCK_KIND_KEY ? "key" : "name");
  for (int i = 0; i < e.len && used > 0 && (size_t)used + 3 < max_len; i++) {
    if (e.kind == BLOCK_KIND_KEY) used += snprintf(out + used, max_len - used, "%02x", e.data[i]);
    else out[used++] = (char)e.data[i];
  }
  if (used < 0) used = 0;
  if ((size_t)used >= max_len) used = (int)max_len - 1;
  out[used] = 0;
  return used;
}
