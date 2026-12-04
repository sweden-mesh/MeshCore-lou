// The owner's mesh clock (src/helpers/MeshClockLogic.h): the tag in an advert's Feat1, and
// which advert time a node takes.
#include <gtest/gtest.h>
#include <string.h>

#include <MeshCore.h>
#include "helpers/MeshClockLogic.h"

static const uint32_t REAL = 1795000000UL;   // 2026-11-18
static const uint32_t NRF_START = 1715731200UL;

static void keyOf(uint8_t* key, uint8_t n) {
  for (int i = 0; i < 32; i++) key[i] = (uint8_t)(n + i);
}

TEST(MeshClockTag, TheInputIsLabelCommandKeyNodeKeyAndTimestamp) {
  uint8_t cmd[32], node[32], msg[MESH_CLOCK_TAG_INPUT];
  keyOf(cmd, 1);
  keyOf(node, 3);
  ASSERT_EQ((size_t)MESH_CLOCK_TAG_INPUT, meshClockTagInput(cmd, node, 0x11223344, msg));
  EXPECT_EQ(0, memcmp(msg, "mcc3/clock|", 11));
  EXPECT_EQ(0, memcmp(&msg[11], cmd, 32));
  EXPECT_EQ(0, memcmp(&msg[43], node, 32));
  const uint8_t ts[] = { 0x44, 0x33, 0x22, 0x11 };
  EXPECT_EQ(0, memcmp(&msg[75], ts, 4));
}

TEST(MeshClockTake, AClockNeverSetTakesTheOwnersTime) {
  EXPECT_EQ(REAL, meshClockTake(NRF_START + 600, REAL));
  EXPECT_EQ(0u, meshClockTake(NRF_START + 600, NRF_START + 900));   // a sender that was never set either
}

TEST(MeshClockTake, ASetClockOnlyForwardAndOnlyBeyondTwoMinutes) {
  EXPECT_EQ(0u, meshClockTake(REAL, REAL + MESH_CLOCK_STEP_SECS));
  EXPECT_EQ(REAL + MESH_CLOCK_STEP_SECS + 1, meshClockTake(REAL, REAL + MESH_CLOCK_STEP_SECS + 1));
  EXPECT_EQ(0u, meshClockTake(REAL, REAL - 3600));                  // never back: an old advert replayed
}

TEST(MeshClockTake, ATimeThatCannotBeThePresentIsNotTaken) {
  const uint32_t build = REAL - 30 * 86400UL;
  EXPECT_EQ(0u, meshClockTake(REAL, 3226452848UL, build)) << "an owner node in 2072";
  EXPECT_EQ(0u, meshClockTake(NRF_START + 600, 3226452848UL, build)) << "not even by a clock never set";
  EXPECT_EQ(0u, meshClockTake(REAL, build + 11 * 365 * 86400UL, build)) << "more than ten years after the build";
  EXPECT_EQ(0u, meshClockTake(REAL, RTC_BACKUP_TIME_MAX)) << "2050 is the limit with no build day";
  EXPECT_EQ(REAL + 3600, meshClockTake(REAL, REAL + 3600, build)) << "an hour ahead is still taken";
}

TEST(MeshClockOffers, OnlyASetClock) {
  EXPECT_TRUE(meshClockOffers(REAL));
  EXPECT_FALSE(meshClockOffers(NRF_START));
  EXPECT_FALSE(meshClockOffers(MESH_CLOCK_FLOOR - 1));
}

// The layout AdvertDataBuilder writes and every parser reads: flags (type | 0x10 position |
// 0x20 Feat1 | 0x40 Feat2 | 0x80 name), the position (8), Feat1 (2), Feat2 (2), the name.
TEST(MeshClockAddTag, TheTagGoesWhereFeat1IsRead) {
  const uint8_t plain[] = { 0x82, 'S', 'E', '-', 'X' };
  uint8_t out[MAX_ADVERT_DATA_SIZE];
  ASSERT_EQ(sizeof(plain) + 2, meshClockAddTag(plain, sizeof(plain), 0xBEEF, out, sizeof(out)));
  const uint8_t want[] = { 0xA2, 0xEF, 0xBE, 'S', 'E', '-', 'X' };
  EXPECT_EQ(0, memcmp(want, out, sizeof(want)));

  const uint8_t located[] = { 0x92, 1, 2, 3, 4, 5, 6, 7, 8, 'L' };
  ASSERT_EQ(sizeof(located) + 2, meshClockAddTag(located, sizeof(located), 0x1234, out, sizeof(out)));
  const uint8_t want2[] = { 0xB2, 1, 2, 3, 4, 5, 6, 7, 8, 0x34, 0x12, 'L' };
  EXPECT_EQ(0, memcmp(want2, out, sizeof(want2)));
}

TEST(MeshClockAddTag, NoRoomOrAFeat1AlreadyLeavesTheAdvert) {
  uint8_t full[MAX_ADVERT_DATA_SIZE - 1], out[MAX_ADVERT_DATA_SIZE];
  memset(full, 'a', sizeof(full));
  full[0] = 0x82;
  EXPECT_EQ(0u, meshClockAddTag(full, sizeof(full), 1, out, sizeof(out)));
  const uint8_t feat[] = { 0xA2, 7, 0, 'X' };
  EXPECT_EQ(0u, meshClockAddTag(feat, sizeof(feat), 1, out, sizeof(out)));
  const uint8_t short_loc[] = { 0x92, 1, 2 };
  EXPECT_EQ(0u, meshClockAddTag(short_loc, sizeof(short_loc), 1, out, sizeof(out)));
  EXPECT_EQ(0u, meshClockAddTag(NULL, 3, 1, out, sizeof(out)));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
