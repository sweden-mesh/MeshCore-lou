#pragma once

#include <stdint.h>
#include <stddef.h>
#include <string.h>

// Staged, checksummed settings files (lou-23, L23-1).
//
// A fork settings file used to be rewritten in place: on nRF52 and STM32 the old file is
// removed before the new one is opened, so a power cut between the two left no file, and
// /mqttcontrol without its command key is a node the owner can no longer reach. Here the new
// copy is written to <path>.tmp with a length and a CRC-32, read back, and only then moved into
// place, with the old copy kept as <path>.bak until the move is done. A reader takes the first
// whole copy of the three, newest first, and puts it back under the real name.
//
// On disk: payload | CRC-32 (LE) of the payload and length | payload length u16 LE | 0xFE 'L'.
// The check sits at the end so that the payload starts at byte 0 as before: an image rolled back
// to lou-22 still reads its settings (its decoders read known fields and ignore what follows).
// A file whose last four bytes are not its own length and the marker was written by lou-22 or
// older and is read as it is, once: the next save writes it in the new form. A file with the
// marker that fails its CRC is torn or corrupt and never used.
//
// The filesystem sits behind StagedFs so the host tests can cut power after any step.

struct StagedFs {
  virtual ~StagedFs() {}
  virtual bool exists(const char* path) = 0;
  virtual bool remove(const char* path) = 0;
  virtual bool rename(const char* from, const char* to) = 0;
  // create, append..., finish: write one whole new file. finish() is false if any part failed.
  virtual bool create(const char* path) = 0;
  virtual bool append(const uint8_t* buf, size_t len) = 0;
  virtual bool finish() = 0;
  // Read up to max bytes at offset; the count read, 0 for a missing file or past its end.
  virtual size_t read(const char* path, size_t offset, uint8_t* buf, size_t max) = 0;
  virtual size_t size(const char* path) = 0;   // 0 for a missing file
};

// Where stagedRead found the settings.
enum StagedSource : uint8_t {
  STAGED_NONE = 0,     // no file under any of the three names: a node that never saved
  STAGED_PRIMARY,      // the file itself
  STAGED_LEGACY,       // the file itself, written before lou-23 (no length or CRC)
  STAGED_TEMP,         // the new copy of a save cut short after it was complete
  STAGED_BACKUP,       // the copy before a save cut short: one save older than the last
  STAGED_LOST,         // something was there, but no copy was whole
};

#define STAGED_MAGIC0 0xFE
#define STAGED_MAGIC1 'L'
#define STAGED_OVERHEAD 8
#define STAGED_PATH_MAX 32

// One shared copy: inlined, the read and the write cost 3-5 KB in every feature's load and save
// (46 KB on nRF52, measured); and no per-file clones either (another 7 KB). An inline function
// is still emitted once per program.
#define STAGED_SHARED inline __attribute__((noinline, noclone))

inline uint32_t stagedCrc32(uint32_t crc, const uint8_t* p, size_t n) {
  crc = ~crc;
  while (n--) {
    crc ^= *p++;
    for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
  }
  return ~crc;
}

inline bool stagedName(char* out, const char* path, const char* suffix) {
  const size_t a = strlen(path), b = strlen(suffix);
  if (a + b + 1 > STAGED_PATH_MAX) return false;
  memcpy(out, path, a);
  memcpy(out + a, suffix, b + 1);
  return true;
}

#define STAGED_NOT_WHOLE  -1   // the marker is there, the CRC is not right: torn or corrupt
#define STAGED_NO_MARKER  -2   // not in the new form: missing, too short, or written by lou-22

// Checks one copy in the new form, the whole payload against its CRC. Copies the payload to out
// (when given; only its first max bytes, so newer firmware's longer settings still give their
// prefix after a downgrade, as before) and compares it with expect (when given). The length
// copied, or STAGED_NOT_WHOLE / STAGED_NO_MARKER.
STAGED_SHARED int stagedCheck(StagedFs* fs, const char* path, uint8_t* out, size_t max, const uint8_t* expect) {
  const size_t size = fs->size(path);
  // Static, off the stack: a save runs inside the mesh receive path on a 4 KB nRF52 loop task
  // (L23-2's chain check). Loop task only; nothing here calls itself.
  static uint8_t tail[8];
  if (size < STAGED_OVERHEAD || fs->read(path, size - STAGED_OVERHEAD, tail, 8) != 8) return STAGED_NO_MARKER;
  const size_t len = tail[4] | ((size_t)tail[5] << 8);
  if (tail[6] != STAGED_MAGIC0 || tail[7] != STAGED_MAGIC1 || len != size - STAGED_OVERHEAD) return STAGED_NO_MARKER;
  uint32_t crc = 0;
  static uint8_t chunk[16];
  for (size_t at = 0; at < len; ) {
    const size_t n = len - at < sizeof(chunk) ? len - at : sizeof(chunk);
    if (fs->read(path, at, chunk, n) != n) return STAGED_NOT_WHOLE;
    if (expect != NULL && memcmp(chunk, expect + at, n) != 0) return STAGED_NOT_WHOLE;
    if (out != NULL && at < max) memcpy(out + at, chunk, max - at < n ? max - at : n);
    crc = stagedCrc32(crc, chunk, n);
    at += n;
  }
  crc = stagedCrc32(crc, tail + 4, 2);
  const uint32_t stored = tail[0] | ((uint32_t)tail[1] << 8) | ((uint32_t)tail[2] << 16) | ((uint32_t)tail[3] << 24);
  if (stored != crc) return STAGED_NOT_WHOLE;
  return (int)(out != NULL && len > max ? max : len);
}

// An old-form copy: at least 1 byte and without the marker. Its length (up to max), or -1.
STAGED_SHARED int stagedLegacy(StagedFs* fs, const char* path, uint8_t* out, size_t max) {
  if (max == 0 || stagedCheck(fs, path, NULL, 0, NULL) != STAGED_NO_MARKER) return -1;
  const size_t n = fs->read(path, 0, out, max);
  return n > 0 ? (int)n : -1;
}

// Writes payload to path: the new copy is whole and read back before the old one is let go.
// False when the copy could not be written or moved; the old copy is then still readable.
STAGED_SHARED bool stagedWrite(StagedFs* fs, const char* path, const uint8_t* payload, size_t len) {
  static char tmp[STAGED_PATH_MAX], bak[STAGED_PATH_MAX];   // static: see stagedCheck
  if (len > 0xFFFF || !stagedName(tmp, path, ".tmp") || !stagedName(bak, path, ".bak")) return false;
  const uint8_t size[2] = { (uint8_t)(len & 0xFF), (uint8_t)(len >> 8) };
  const uint32_t crc = stagedCrc32(stagedCrc32(0, payload, len), size, 2);
  static uint8_t tail[8];
  tail[0] = (uint8_t)crc; tail[1] = (uint8_t)(crc >> 8); tail[2] = (uint8_t)(crc >> 16); tail[3] = (uint8_t)(crc >> 24);
  tail[4] = size[0]; tail[5] = size[1]; tail[6] = STAGED_MAGIC0; tail[7] = STAGED_MAGIC1;

  fs->remove(tmp);
  bool ok = fs->create(tmp);
  if (ok) {
    if (len > 0) fs->append(payload, len);
    fs->append(tail, 8);
    ok = fs->finish();
  }
  if (!ok || stagedCheck(fs, tmp, NULL, 0, payload) != (int)len) {
    fs->remove(tmp);
    return false;
  }
  if (fs->exists(path)) {
    fs->remove(bak);                       // SPIFFS cannot rename onto an existing name
    if (!fs->rename(path, bak)) return false;
  }
  if (!fs->rename(tmp, path)) return false;  // the next read takes .tmp, which is whole
  fs->remove(bak);
  return true;
}

// Reads the newest whole copy of path into buf (up to max) and, when tidy, puts it back under
// path, so the next save starts from one file again. The owner of a file reads it tidy; another
// reader (OTA's look at an old /mqttcontrol) must not, or the owner would no longer see that its
// settings came from the backup. The payload length (0 when nothing usable), and where it came
// from in *source.
STAGED_SHARED size_t stagedRead(StagedFs* fs, const char* path, uint8_t* buf, size_t max, StagedSource* source,
                         bool tidy = true) {
  char tmp[STAGED_PATH_MAX], bak[STAGED_PATH_MAX];
  *source = STAGED_NONE;
  if (!stagedName(tmp, path, ".tmp") || !stagedName(bak, path, ".bak")) return 0;
  const bool has_main = fs->exists(path), has_tmp = fs->exists(tmp), has_bak = fs->exists(bak);
  if (!has_main && !has_tmp && !has_bak) return 0;

  int n;
  if (has_main && (n = stagedCheck(fs, path, buf, max, NULL)) >= 0) {
    if (tidy && has_tmp) fs->remove(tmp);
    if (tidy && has_bak) fs->remove(bak);
    *source = STAGED_PRIMARY;
    return (size_t)n;
  }
  // The primary is missing or torn. A whole .tmp is the newer copy: the save had written and
  // checked it and was only moving names.
  if (has_tmp && (n = stagedCheck(fs, tmp, buf, max, NULL)) >= 0) {
    if (tidy && has_main) fs->remove(path);
    if (tidy && fs->rename(tmp, path) && has_bak) fs->remove(bak);
    *source = STAGED_TEMP;
    return (size_t)n;
  }
  // The copy before the save that was cut short, in the new form; only then a lou-22 file, so a
  // primary whose marker was damaged does not win over a whole backup.
  if (has_bak && (n = stagedCheck(fs, bak, buf, max, NULL)) >= 0) {
    if (tidy) {
      if (has_main) fs->remove(path);
      if (has_tmp) fs->remove(tmp);
      fs->rename(bak, path);
    }
    *source = STAGED_BACKUP;
    return (size_t)n;
  }
  if (has_main && (n = stagedLegacy(fs, path, buf, max)) >= 0) {
    if (tidy && has_tmp) fs->remove(tmp);
    *source = STAGED_LEGACY;
    return (size_t)n;
  }
  // A cut in the first save after the update: the lou-22 file had already been moved aside.
  if (has_bak && (n = stagedLegacy(fs, bak, buf, max)) >= 0) {
    if (tidy) {
      if (has_main) fs->remove(path);
      if (has_tmp) fs->remove(tmp);
      fs->rename(bak, path);
    }
    *source = STAGED_BACKUP;
    return (size_t)n;
  }
  *source = STAGED_LOST;
  return 0;
}

// What `get cmd` adds when this boot's settings did not come from the file itself.
inline const char* stagedNote(StagedSource s) {
  if (s == STAGED_BACKUP) return ", settings from the backup (counter +50)";
  if (s == STAGED_LOST) return ", settings lost (no whole copy)";
  return "";
}

// Removes every copy (a file read once and then dropped, as /txbudget).
inline void stagedRemove(StagedFs* fs, const char* path) {
  char tmp[STAGED_PATH_MAX], bak[STAGED_PATH_MAX];
  fs->remove(path);
  if (stagedName(tmp, path, ".tmp")) fs->remove(tmp);
  if (stagedName(bak, path, ".bak")) fs->remove(bak);
}

// The command counter after the settings came back from .bak: the lost save may have stored a
// command that had already been accepted, so the counter moves past it. 50 is one hour of the
// command limit; mccontrol's counters are seconds, so the owner loses at most 50 s of them.
// Operator 2026-12-14 via PM ("2 yes").
#define STAGED_COUNTER_BUMP 50

inline uint32_t stagedRestoredCounter(uint32_t counter) {
  return counter > UINT32_MAX - STAGED_COUNTER_BUMP ? UINT32_MAX : counter + STAGED_COUNTER_BUMP;
}
