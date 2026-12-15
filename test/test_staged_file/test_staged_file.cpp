// Staged, checksummed settings files (src/helpers/StagedFile.h, lou-23 L23-1): a power cut at
// any point of a save leaves either the old or the new settings, never a mix and never nothing.
#include <gtest/gtest.h>
#include <map>
#include <string>
#include <vector>

#include "helpers/StagedFile.h"

// A filesystem in memory that loses power after a given number of changes. The change that the
// cut lands on is half done when it is a write (a torn file) and not done otherwise.
struct FakeFs : StagedFs {
  std::map<std::string, std::vector<uint8_t>> files;
  int budget = 1 << 30;
  std::string open;
  bool failed = false;
  bool bad_flash = false;   // a write that reports success but stores one wrong bit

  bool spend() { return budget-- > 0; }
  bool exists(const char* p) override { return files.count(p) > 0; }
  bool remove(const char* p) override {
    if (!spend()) return false;
    return files.erase(p) > 0;
  }
  bool rename(const char* a, const char* b) override {
    if (!spend()) return false;
    if (!files.count(a) || files.count(b)) return false;   // SPIFFS: no rename onto a name
    files[b] = files[a];
    files.erase(a);
    return true;
  }
  bool create(const char* p) override {
    failed = false;
    if (!spend()) { failed = true; return false; }
    files[p].clear();
    open = p;
    return true;
  }
  bool append(const uint8_t* b, size_t n) override {
    if (failed) return false;
    if (!spend()) {
      files[open].insert(files[open].end(), b, b + n / 2);
      failed = true;
      return false;
    }
    files[open].insert(files[open].end(), b, b + n);
    if (bad_flash && n > 0) files[open].back() ^= 0x04;
    return true;
  }
  bool finish() override { return !failed; }
  size_t size(const char* p) override {
    auto it = files.find(p);
    return it == files.end() ? 0 : it->second.size();
  }
  size_t read(const char* p, size_t off, uint8_t* b, size_t max) override {
    auto it = files.find(p);
    if (it == files.end() || off >= it->second.size()) return 0;
    size_t n = it->second.size() - off;
    if (n > max) n = max;
    memcpy(b, it->second.data() + off, n);
    return n;
  }
};

static std::vector<uint8_t> bytes(const char* s) { return std::vector<uint8_t>(s, s + strlen(s)); }

static std::string readBack(FakeFs& fs, StagedSource* src) {
  uint8_t buf[64];
  fs.budget = 1 << 30;
  size_t n = stagedRead(&fs, "/cfg", buf, sizeof(buf), src);
  return std::string((const char*)buf, n);
}

TEST(StagedFile, WriteThenReadGivesThePayloadAndLeavesOneFile) {
  FakeFs fs;
  auto a = bytes("first settings");
  ASSERT_TRUE(stagedWrite(&fs, "/cfg", a.data(), a.size()));
  StagedSource src;
  EXPECT_EQ(readBack(fs, &src), "first settings");
  EXPECT_EQ(src, STAGED_PRIMARY);
  EXPECT_EQ(fs.files.size(), 1u);
  EXPECT_EQ(fs.files["/cfg"].size(), a.size() + STAGED_OVERHEAD);
}

TEST(StagedFile, NothingThereIsNoneNotLost) {
  FakeFs fs;
  StagedSource src;
  EXPECT_EQ(readBack(fs, &src), "");
  EXPECT_EQ(src, STAGED_NONE);
}

// The core property: cut the power after every possible number of changes in a save that
// replaces "old" with "new"; the next boot reads exactly one of the two, and a later save works.
TEST(StagedFile, APowerCutAtEveryStepLeavesTheOldOrTheNewCopy) {
  auto o = bytes("old settings, version 1");
  auto n = bytes("new settings, version 2!");
  int steps = 0;
  for (int cut = 0; cut < 40; cut++) {
    FakeFs fs;
    ASSERT_TRUE(stagedWrite(&fs, "/cfg", o.data(), o.size()));
    fs.budget = cut;
    const bool done = stagedWrite(&fs, "/cfg", n.data(), n.size());
    StagedSource src;
    const std::string got = readBack(fs, &src);
    EXPECT_TRUE(got == "old settings, version 1" || got == "new settings, version 2!") << "cut " << cut << ": " << got;
    if (done) EXPECT_EQ(got, "new settings, version 2!") << "cut " << cut;
    EXPECT_NE(src, STAGED_LOST) << "cut " << cut;
    // the read put one copy back under the name, so the next save and read are normal
    auto z = bytes("third");
    ASSERT_TRUE(stagedWrite(&fs, "/cfg", z.data(), z.size())) << "cut " << cut;
    EXPECT_EQ(readBack(fs, &src), "third");
    EXPECT_EQ(src, STAGED_PRIMARY);
    EXPECT_EQ(fs.files.size(), 1u) << "cut " << cut;
    if (done) { steps = cut; break; }
  }
  EXPECT_GE(steps, 6);   // remove, create, 3 appends, rename, rename, remove: every one was cut
}

TEST(StagedFile, ACutAfterTheOldCopyMovedAsideReadsTheNewCopyFromTmp) {
  FakeFs fs;
  auto o = bytes("old"), n = bytes("new");
  ASSERT_TRUE(stagedWrite(&fs, "/cfg", o.data(), o.size()));
  // build the state by hand: the old copy as .bak, the new one whole in .tmp, no primary
  FakeFs w;
  ASSERT_TRUE(stagedWrite(&w, "/cfg", n.data(), n.size()));
  fs.files["/cfg.bak"] = fs.files["/cfg"];
  fs.files["/cfg.tmp"] = w.files["/cfg"];
  fs.files.erase("/cfg");
  StagedSource src;
  EXPECT_EQ(readBack(fs, &src), "new");
  EXPECT_EQ(src, STAGED_TEMP);
  EXPECT_TRUE(fs.exists("/cfg"));
  EXPECT_FALSE(fs.exists("/cfg.tmp"));
  EXPECT_FALSE(fs.exists("/cfg.bak"));
}

TEST(StagedFile, ATornTmpFallsBackToTheBackup) {
  FakeFs fs;
  auto o = bytes("old copy");
  ASSERT_TRUE(stagedWrite(&fs, "/cfg", o.data(), o.size()));
  fs.files["/cfg.bak"] = fs.files["/cfg"];
  fs.files.erase("/cfg");
  fs.files["/cfg.tmp"] = {'n', 'e', 'w', 0x11};
  StagedSource src;
  EXPECT_EQ(readBack(fs, &src), "old copy");
  EXPECT_EQ(src, STAGED_BACKUP);
  EXPECT_TRUE(fs.exists("/cfg"));
  EXPECT_EQ(fs.files.size(), 1u);
}

TEST(StagedFile, AFlippedByteInThePayloadOrTheCrcIsNeverUsed) {
  auto o = bytes("good backup"), n = bytes("newer copy");
  for (int which = 0; which < 2; which++) {
    FakeFs b, fs;
    ASSERT_TRUE(stagedWrite(&b, "/cfg", o.data(), o.size()));
    ASSERT_TRUE(stagedWrite(&fs, "/cfg", n.data(), n.size()));
    fs.files["/cfg.bak"] = b.files["/cfg"];
    auto& p = fs.files["/cfg"];
    if (which == 0) p[6] ^= 0x01; else p[p.size() - STAGED_OVERHEAD] ^= 0x80;
    StagedSource src;
    EXPECT_EQ(readBack(fs, &src), "good backup") << which;
    EXPECT_EQ(src, STAGED_BACKUP);
  }
}

TEST(StagedFile, ThePayloadStartsAtByteZeroSoAnOlderImageStillReadsIt) {
  FakeFs fs;
  auto o = bytes("\x09settings");
  ASSERT_TRUE(stagedWrite(&fs, "/cfg", o.data(), o.size()));
  const auto& f = fs.files["/cfg"];
  ASSERT_EQ(f.size(), o.size() + STAGED_OVERHEAD);
  EXPECT_EQ(memcmp(f.data(), o.data(), o.size()), 0);
  EXPECT_EQ(f[f.size() - 2], STAGED_MAGIC0);
  EXPECT_EQ(f[f.size() - 1], STAGED_MAGIC1);
}

TEST(StagedFile, APrimaryWithADamagedMarkerLosesToAWholeBackup) {
  FakeFs b, fs;
  auto o = bytes("backup"), n = bytes("primary");
  ASSERT_TRUE(stagedWrite(&b, "/cfg", o.data(), o.size()));
  ASSERT_TRUE(stagedWrite(&fs, "/cfg", n.data(), n.size()));
  fs.files["/cfg.bak"] = b.files["/cfg"];
  fs.files["/cfg"].back() ^= 0x01;
  StagedSource src;
  EXPECT_EQ(readBack(fs, &src), "backup");
  EXPECT_EQ(src, STAGED_BACKUP);
}

TEST(StagedFile, ACutInTheFirstSaveAfterTheUpdateFallsBackToTheOldFileAsBackup) {
  FakeFs fs;
  fs.files["/cfg.bak"] = {0x05, 'o', 'l', 'd'};
  fs.files["/cfg.tmp"] = {0x06, 'n'};
  StagedSource src;
  EXPECT_EQ(readBack(fs, &src), "\x05old");
  EXPECT_EQ(src, STAGED_BACKUP);
  EXPECT_EQ(fs.files.size(), 1u);
}

TEST(StagedFile, OnlyATornCopyLeftIsLostNotAMix) {
  FakeFs fs;
  auto o = bytes("settings");
  ASSERT_TRUE(stagedWrite(&fs, "/cfg", o.data(), o.size()));
  fs.files["/cfg"][5] ^= 0x10;
  StagedSource src;
  EXPECT_EQ(readBack(fs, &src), "");
  EXPECT_EQ(src, STAGED_LOST);
  fs.files["/cfg.tmp"] = {'t', 'o', 'r', 'n'};   // a torn .tmp is never taken as a lou-22 file
  EXPECT_EQ(readBack(fs, &src), "");
  EXPECT_EQ(src, STAGED_LOST);
}

TEST(StagedFile, AFileFromLou22IsReadAsItIsAndRewrittenAtTheNextSave) {
  FakeFs fs;
  fs.files["/cfg"] = {0x05, 1, 2, 3, 4};     // version byte 5, no marker, no trailer
  StagedSource src;
  uint8_t buf[16];
  ASSERT_EQ(stagedRead(&fs, "/cfg", buf, sizeof(buf), &src), 5u);
  EXPECT_EQ(src, STAGED_LEGACY);
  EXPECT_EQ(buf[0], 0x05);
  ASSERT_TRUE(stagedWrite(&fs, "/cfg", buf, 5));
  ASSERT_EQ(stagedRead(&fs, "/cfg", buf, sizeof(buf), &src), 5u);
  EXPECT_EQ(src, STAGED_PRIMARY);
}

TEST(StagedFile, ACutDuringTheFirstSaveAfterTheUpgradeKeepsTheOldFile) {
  for (int cut = 0; cut < 12; cut++) {
    FakeFs fs;
    fs.files["/cfg"] = {0x05, 'o', 'l', 'd'};
    fs.budget = cut;
    auto n = bytes("\x06new");
    stagedWrite(&fs, "/cfg", n.data(), n.size());
    StagedSource src;
    const std::string got = readBack(fs, &src);
    EXPECT_TRUE(got == "\x05old" || got == "\x06new") << "cut " << cut << " " << got;
  }
}

TEST(StagedFile, APayloadLargerThanTheBufferGivesItsCheckedPrefix) {
  // newer firmware's longer settings, read after a downgrade: the prefix, as before lou-23
  FakeFs fs;
  auto o = bytes("0123456789");
  ASSERT_TRUE(stagedWrite(&fs, "/cfg", o.data(), o.size()));
  uint8_t buf[4];
  StagedSource src;
  ASSERT_EQ(stagedRead(&fs, "/cfg", buf, sizeof(buf), &src), 4u);
  EXPECT_EQ(memcmp(buf, "0123", 4), 0);
  EXPECT_EQ(src, STAGED_PRIMARY);
  fs.files["/cfg"][8] ^= 0x01;                 // a flipped byte past the prefix still counts
  EXPECT_EQ(stagedRead(&fs, "/cfg", buf, sizeof(buf), &src), 0u);
  EXPECT_EQ(src, STAGED_LOST);
}

TEST(StagedFile, GetCmdSaysWhenTheSettingsCameFromTheBackupOrWereLost) {
  EXPECT_STREQ(stagedNote(STAGED_PRIMARY), "");
  EXPECT_STREQ(stagedNote(STAGED_TEMP), "");
  EXPECT_STREQ(stagedNote(STAGED_LEGACY), "");
  EXPECT_STREQ(stagedNote(STAGED_NONE), "");
  EXPECT_NE(strstr(stagedNote(STAGED_BACKUP), "backup"), nullptr);
  EXPECT_NE(strstr(stagedNote(STAGED_LOST), "lost"), nullptr);
}

TEST(StagedFile, AWriteThatFailsLeavesTheOldCopyInPlace) {
  FakeFs fs;
  auto o = bytes("old"), n = bytes("new");
  ASSERT_TRUE(stagedWrite(&fs, "/cfg", o.data(), o.size()));
  fs.budget = 3;               // remove .tmp, create, then the first append tears
  EXPECT_FALSE(stagedWrite(&fs, "/cfg", n.data(), n.size()));
  StagedSource src;
  EXPECT_EQ(readBack(fs, &src), "old");
  EXPECT_EQ(src, STAGED_PRIMARY);
}

TEST(StagedFile, ACopyThatReadsBackWrongIsNotMovedIntoPlace) {
  FakeFs fs;
  auto o = bytes("old"), n = bytes("new");
  ASSERT_TRUE(stagedWrite(&fs, "/cfg", o.data(), o.size()));
  fs.bad_flash = true;
  EXPECT_FALSE(stagedWrite(&fs, "/cfg", n.data(), n.size()));
  fs.bad_flash = false;
  EXPECT_FALSE(fs.exists("/cfg.tmp"));
  StagedSource src;
  EXPECT_EQ(readBack(fs, &src), "old");
  EXPECT_EQ(src, STAGED_PRIMARY);
}

TEST(StagedFile, AStaleBackupFromAnEarlierCutDoesNotBlockTheNextSave) {
  FakeFs fs;
  auto o = bytes("old"), n = bytes("new");
  ASSERT_TRUE(stagedWrite(&fs, "/cfg", o.data(), o.size()));
  fs.files["/cfg.bak"] = fs.files["/cfg"];   // a cut between the last rename and the remove
  ASSERT_TRUE(stagedWrite(&fs, "/cfg", n.data(), n.size()));
  StagedSource src;
  EXPECT_EQ(readBack(fs, &src), "new");
  EXPECT_EQ(fs.files.size(), 1u);
}

TEST(StagedFile, AnUntidyReadChangesNothingSoTheOwnerStillSeesTheBackup) {
  FakeFs fs;
  auto o = bytes("old copy");
  ASSERT_TRUE(stagedWrite(&fs, "/cfg", o.data(), o.size()));
  fs.files["/cfg.bak"] = fs.files["/cfg"];
  fs.files.erase("/cfg");
  fs.files["/cfg.tmp"] = {'n', 'e', 'w', 0x11};
  const auto before = fs.files;
  uint8_t buf[32];
  StagedSource src;
  ASSERT_EQ(stagedRead(&fs, "/cfg", buf, sizeof(buf), &src, false), o.size());
  EXPECT_EQ(src, STAGED_BACKUP);
  EXPECT_EQ(fs.files, before);
  EXPECT_EQ(readBack(fs, &src), "old copy");
  EXPECT_EQ(src, STAGED_BACKUP);
}

TEST(StagedFile, ALou22FileThatHappensToEndInTheMarkerIsStillReadAsItIs) {
  FakeFs fs;
  fs.files["/cfg"] = {0x05, 1, 2, 3, 4, 5, 0x30, 0x00, STAGED_MAGIC0, STAGED_MAGIC1};   // length 0x30 is not its own
  StagedSource src;
  uint8_t buf[16];
  EXPECT_EQ(stagedRead(&fs, "/cfg", buf, sizeof(buf), &src), 10u);
  EXPECT_EQ(src, STAGED_LEGACY);
}

TEST(StagedFile, ARecoveryFromTmpReplacesATornPrimary) {
  FakeFs w, fs;
  auto n = bytes("new");
  ASSERT_TRUE(stagedWrite(&w, "/cfg", n.data(), n.size()));
  fs.files["/cfg.tmp"] = w.files["/cfg"];
  fs.files["/cfg"] = w.files["/cfg"];
  fs.files["/cfg"][0] ^= 0x01;                 // torn
  StagedSource src;
  EXPECT_EQ(readBack(fs, &src), "new");
  EXPECT_EQ(src, STAGED_TEMP);
  EXPECT_EQ(fs.files.size(), 1u);
  EXPECT_EQ(readBack(fs, &src), "new");
  EXPECT_EQ(src, STAGED_PRIMARY);
}

TEST(StagedFile, AWholePrimaryClearsLeftoverStagingCopies) {
  FakeFs fs;
  auto n = bytes("settings");
  ASSERT_TRUE(stagedWrite(&fs, "/cfg", n.data(), n.size()));
  fs.files["/cfg.tmp"] = {'x'};
  fs.files["/cfg.bak"] = fs.files["/cfg"];
  StagedSource src;
  EXPECT_EQ(readBack(fs, &src), "settings");
  EXPECT_EQ(src, STAGED_PRIMARY);
  EXPECT_EQ(fs.files.size(), 1u);
}

TEST(StagedFile, RemoveDropsAllThreeNames) {
  FakeFs fs;
  fs.files["/cfg"] = {1}; fs.files["/cfg.tmp"] = {2}; fs.files["/cfg.bak"] = {3}; fs.files["/other"] = {4};
  stagedRemove(&fs, "/cfg");
  EXPECT_EQ(fs.files.size(), 1u);
}

TEST(StagedFile, ALongPathIsRefusedRatherThanCut) {
  FakeFs fs;
  uint8_t b = 1;
  EXPECT_FALSE(stagedWrite(&fs, "/a-name-that-is-far-too-long-xyz", &b, 1));
  EXPECT_TRUE(fs.files.empty());
}

TEST(StagedFile, TheCrcIsTheStandardCrc32) {
  const char* s = "123456789";
  EXPECT_EQ(stagedCrc32(0, (const uint8_t*)s, 9), 0xCBF43926u);
}

TEST(StagedFile, TheCounterAfterARestoreFromBackupMovesForward50) {
  EXPECT_EQ(stagedRestoredCounter(1000), 1050u);
  EXPECT_EQ(stagedRestoredCounter(UINT32_MAX - 10), UINT32_MAX);
  EXPECT_GT(stagedRestoredCounter(0), 0u);
}
int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
