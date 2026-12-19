// Where a learned region is kept (src/helpers/RegionSave.h, L23-6), and the region frames passed to
// the app as stock does.
#include <gtest/gtest.h>
#include <stdio.h>
#include <string>
#include "helpers/RegionSave.h"

struct Region {
  char default_scope_name[31];
  uint8_t default_scope_key[16];
  uint8_t default_scope_auto;
};

static Region held(uint8_t defs_auto) {
  Region r;
  memset(&r, 0, sizeof(r));
  strcpy(r.default_scope_name, "se-jkp");
  memset(r.default_scope_key, 0xAB, sizeof(r.default_scope_key));
  r.default_scope_auto = defs_auto;
  return r;
}

// what a write puts in the file, and that RAM is unchanged after it
static std::string written(Region& r, uint8_t setting) {
  std::string name;
  bool keyed = false;
  EXPECT_TRUE(regionSaveWrite(r, setting, [&]() {
    name = r.default_scope_name;
    keyed = r.default_scope_key[0] != 0;
    return true;
  }));
  EXPECT_EQ(!name.empty(), keyed);
  EXPECT_STREQ("se-jkp", r.default_scope_name);
  EXPECT_EQ(0xAB, r.default_scope_key[15]);
  return name;
}

TEST(RegionSave, TheSwitchReadsOnAndOffOnly) {
  EXPECT_EQ(1, regionSaveParse("on"));
  EXPECT_EQ(0, regionSaveParse("off"));
  EXPECT_EQ(-1, regionSaveParse("yes"));
  EXPECT_EQ(-1, regionSaveParse("onn"));
  EXPECT_EQ(-1, regionSaveParse(""));
  EXPECT_EQ(-1, regionSaveParse(0));
}

TEST(RegionSave, OffALearnedRegionStaysInRam) {
  Region r = held(REGION_SAVE_LEARNED);
  EXPECT_EQ("", written(r, 0));
  EXPECT_EQ(REGION_SAVE_LEARNED, r.default_scope_auto);   // learning goes on after a start
}

TEST(RegionSave, OnALearnedRegionIsWritten) {
  Region r = held(REGION_SAVE_LEARNED);
  EXPECT_EQ("se-jkp", written(r, 1));
}

TEST(RegionSave, APinnedRegionIsAlwaysWritten) {
  Region r = held(0);   // AUTOSCOPE_DEFS_PINNED
  EXPECT_EQ("se-jkp", written(r, 0));
  EXPECT_EQ("se-jkp", written(r, 1));
}

TEST(RegionSave, TheWritersResultIsPassedOn) {
  Region r = held(REGION_SAVE_LEARNED);
  EXPECT_FALSE(regionSaveWrite(r, 0, []() { return false; }));
  EXPECT_FALSE(regionSaveWrite(r, 1, []() { return false; }));
}

TEST(RegionSave, LearningWritesLazilyOnlyWhenOn) {
  EXPECT_FALSE(regionSaveDueOnChange(0));
  EXPECT_TRUE(regionSaveDueOnChange(1));
}

// a file from lou-22 holds a learned region: read once, then written without it
TEST(RegionSave, AnOldFilesLearnedRegionIsReadOnce) {
  EXPECT_TRUE(regionSaveDueAtStart(0, REGION_SAVE_LEARNED, true));
  EXPECT_FALSE(regionSaveDueAtStart(0, REGION_SAVE_LEARNED, false));
  EXPECT_FALSE(regionSaveDueAtStart(1, REGION_SAVE_LEARNED, true));
  EXPECT_FALSE(regionSaveDueAtStart(0, 0, true));   // pinned
  EXPECT_FALSE(regionSaveDueAtStart(0, 2, false));  // off
}

// Stock companion 1.19 hands every control packet to the app; lou-22 kept the region's requests and
// replies back (auto-scope R9c), and an app (Stafett) reads them. The companion's handler reads a
// region reply and then goes on to stock's push: the only return before the push is stock's
// length check.
TEST(RegionFrames, PassedToTheAppAsStockDoes) {
  FILE* f = fopen("examples/companion_radio/MyMesh.cpp", "r");
  ASSERT_NE(nullptr, f);
  std::string src;
  char buf[4096];
  size_t n;
  while ((n = fread(buf, 1, sizeof(buf), f)) > 0) src.append(buf, n);
  fclose(f);
  size_t start = src.find("void MyMesh::onControlDataRecv(");
  ASSERT_NE(std::string::npos, start);
  size_t push = src.find("out_frame[i++] = PUSH_CODE_CONTROL_DATA;", start);
  ASSERT_NE(std::string::npos, push);
  std::string before = src.substr(start, push - start);
  EXPECT_NE(std::string::npos, before.find("AutoScope::parseReply"));
  int returns = 0;
  for (size_t at = before.find("return"); at != std::string::npos; at = before.find("return", at + 1)) returns++;
  EXPECT_EQ(1, returns) << before;
  EXPECT_NE(std::string::npos, before.find("payload_len too long"));
}
