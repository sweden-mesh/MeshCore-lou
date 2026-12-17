#pragma once

// StagedFs on the board's own filesystem (lou-23, L23-1): the platform differences in opening a
// file live here once, instead of in a copy of openRead/openWrite per fork feature.
#include <helpers/IdentityStore.h>   // FILESYSTEM and File for this platform
#include "StagedFile.h"
#include <new>

class StagedFsArduino : public StagedFs {
  FILESYSTEM* _fs;
  File _w;
  bool _ok;
  File _r;                       // a reader kept open between the chunks of one check
  char _rpath[STAGED_PATH_MAX];

  void closeRead() {
    if (_rpath[0]) { _r.close(); _rpath[0] = 0; }
  }

public:
  // The Adafruit File (nRF52, STM32) has no empty constructor, so fs must be the real one.
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  explicit StagedFsArduino(FILESYSTEM* fs) : _fs(fs), _w(*fs), _ok(false), _r(*fs) { _rpath[0] = 0; }
#else
  explicit StagedFsArduino(FILESYSTEM* fs) : _fs(fs), _w(), _ok(false), _r() { _rpath[0] = 0; }
#endif
  ~StagedFsArduino() { closeRead(); }

  // Point a long-lived adapter at a filesystem (several features share the one in stagedSave).
  void use(FILESYSTEM* fs) {
    closeRead();
    if (fs != _fs) rebind(fs);
  }

  __attribute__((noinline, noclone)) bool exists(const char* p) override { return _fs->exists(p); }
  __attribute__((noinline, noclone)) bool remove(const char* p) override { closeRead(); return _fs->remove(p); }
  __attribute__((noinline, noclone)) bool rename(const char* a, const char* b) override { closeRead(); return _fs->rename(a, b); }

  __attribute__((noinline, noclone)) bool create(const char* p) override {
    closeRead();
  #if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
    _fs->remove(p);
    _w = _fs->open(p, FILE_O_WRITE);
  #elif defined(RP2040_PLATFORM)
    _w = _fs->open(p, "w");
  #else
    _w = _fs->open(p, "w", true);
  #endif
    _ok = (bool)_w;
    return _ok;
  }
  __attribute__((noinline, noclone)) bool append(const uint8_t* b, size_t n) override {
    if (_ok && _w.write(b, n) != n) _ok = false;
    return _ok;
  }
  __attribute__((noinline, noclone)) bool finish() override {
    if (_w) _w.close();
    return _ok;
  }

  __attribute__((noinline, noclone)) size_t size(const char* p) override {
    return openRead(p) ? (size_t)_r.size() : 0;
  }

  __attribute__((noinline, noclone)) size_t read(const char* p, size_t offset, uint8_t* b, size_t max) override {
    if (!openRead(p) || !_r.seek(offset)) return 0;
    const int n = _r.read(b, max);
    return n > 0 ? (size_t)n : 0;
  }

private:
  // Out of line: the two File temporaries stay off the frame a save runs the filesystem from.
  __attribute__((noinline, noclone)) void rebind(FILESYSTEM* fs) {
    _fs = fs;
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
    _w = File(*fs);
    _r = File(*fs);
#endif
  }

  // The reader for p, kept open across the size and the chunks of one check.
  bool openRead(const char* p) {
    if (strcmp(p, _rpath) != 0) {
      closeRead();
      if (!_fs->exists(p)) return 0;
  #if defined(RP2040_PLATFORM)
      _r = _fs->open(p, "r");
  #else
      _r = _fs->open(p);
  #endif
      if (!_r) return 0;
      strncpy(_rpath, p, sizeof(_rpath) - 1);
      _rpath[sizeof(_rpath) - 1] = 0;
    }
    return true;
  }
};

// The fork's settings files, in one call each. Save runs on the loop task only (its adapter is
// static, off the stack: a save can run inside the mesh receive path, L23-5). False when the new
// copy could not be written; the old one is then still in place.
// The one adapter for save and erase, both of which can run inside the mesh receive path: its
// two File objects (about 300 bytes on nRF52) stay off that stack (lou-23 G5 chain check).
STAGED_SHARED StagedFsArduino* stagedShared(FILESYSTEM* fs) {
  // Built once in static storage by hand: a function-local static object would bring in the
  // C++ runtime's guard and exit handling, about 40 KB of flash on nRF52 (measured).
  alignas(StagedFsArduino) static uint8_t mem[sizeof(StagedFsArduino)];
  static StagedFsArduino* sfs = NULL;
  if (sfs == NULL) sfs = new (mem) StagedFsArduino(fs);
  sfs->use(fs);
  return sfs;
}

STAGED_SHARED bool stagedSave(FILESYSTEM* fs, const char* path, const uint8_t* buf, size_t len) {
  return stagedWrite(stagedShared(fs), path, buf, len);
}

// The newest whole copy into buf; its length, 0 when there is none. Boot time only. tidy: see
// stagedRead; only the file's owner tidies.
STAGED_SHARED size_t stagedLoad(FILESYSTEM* fs, const char* path, uint8_t* buf, size_t max,
                         StagedSource* source = NULL, bool tidy = true) {
  StagedFsArduino sfs(fs);
  StagedSource s;
  const size_t n = stagedRead(&sfs, path, buf, max, &s, tidy);
  if (source != NULL) *source = s;
  return n;
}

// Removes the file and both its staging copies, so no .bak brings it back at the next boot.
// Loop task only, like stagedSave, whose adapter it shares.
STAGED_SHARED void stagedErase(FILESYSTEM* fs, const char* path) {
  stagedRemove(stagedShared(fs), path);
}
