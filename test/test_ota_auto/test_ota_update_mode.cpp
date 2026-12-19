// Host tests for OtaUpdateMode.h: when the manifest is read only in update mode, the trigger
// that starts it, its deadline and the result it leaves for the owner. main() is
// test_ota_auto.cpp's.
#include <gtest/gtest.h>
#include "helpers/OtaUpdateMode.h"

TEST(OtaUpdateMode, NoManifestFetchBesideTwoSessionsWithoutPsram) {
  EXPECT_TRUE(otaDryRunNeedsUpdateMode(false, 2));
  EXPECT_TRUE(otaDryRunNeedsUpdateMode(false, 3));
  EXPECT_FALSE(otaDryRunNeedsUpdateMode(false, 1));    // one session leaves room
  EXPECT_FALSE(otaDryRunNeedsUpdateMode(false, 0));
  EXPECT_FALSE(otaDryRunNeedsUpdateMode(true, 2));     // PSRAM takes the sessions' buffers
  EXPECT_FALSE(otaDryRunNeedsUpdateMode(true, 5));
}

TEST(OtaUpdateMode, TheHeapGoesIntoTheReplyWhenItFitsWhole) {
  char reply[160] = "ERR: manifest HTTP -1";
  otaHeapAppend(reply, sizeof(reply), 41200, 16372);
  EXPECT_STREQ("ERR: manifest HTTP -1, largest block 16372 B of 41200 B free", reply);

  char small[32] = "ERR: manifest HTTP -1";          // no room: the reply stays as it was
  otaHeapAppend(small, sizeof(small), 41200, 16372);
  EXPECT_STREQ("ERR: manifest HTTP -1", small);

  char exact[61] = "ERR: manifest HTTP -1";          // 60 characters and the NUL: it fits
  otaHeapAppend(exact, sizeof(exact), 41200, 16372);
  EXPECT_EQ(60u, strlen(exact));
  char tight[60] = "ERR: manifest HTTP -1";          // one short: unchanged, never cut
  otaHeapAppend(tight, sizeof(tight), 41200, 16372);
  EXPECT_STREQ("ERR: manifest HTTP -1", tight);

  otaHeapAppend(NULL, 160, 1, 1);
  otaHeapAppend(reply, 0, 1, 1);
}

TEST(OtaUpdateMode, RefusedFromAnImageStillPending) {
  EXPECT_NE(nullptr, otaUpdateModeRefusal(true));      // the reboot would roll it back
  EXPECT_EQ(0, strncmp("ERR: ", otaUpdateModeRefusal(true), 5));
  EXPECT_EQ(nullptr, otaUpdateModeRefusal(false));     // valid, or flashed by cable
}

static OtaUmTrigger garbage(uint8_t fill) {
  OtaUmTrigger t;
  memset(&t, fill, sizeof(t));
  return t;
}

TEST(OtaUpdateMode, TheTriggerIsTakenOnceAfterASoftwareRestart) {
  OtaUmTrigger t = otaUmTriggerArm(garbage(0xA7), 2);
  EXPECT_EQ(1, t.counter);                              // after a power-on the count starts at 1
  uint8_t channel = 0xFF, counter = 0;
  EXPECT_TRUE(otaUmTriggerTake(&t, true, &channel, &counter));
  EXPECT_EQ(2, channel);
  EXPECT_EQ(1, counter);
  EXPECT_FALSE(otaUmTriggerTake(&t, true, &channel, &counter));   // spent: the next boot is normal
  EXPECT_EQ(OTA_UM_TRIGGER_SPENT, t.magic);
}

TEST(OtaUpdateMode, OnlyASoftwareRestartEntersAndTheTriggerIsSpentAnyway) {
  OtaUmTrigger t = otaUmTriggerArm(garbage(0), 1);
  EXPECT_FALSE(otaUmTriggerTake(&t, false, NULL, NULL));          // panic or watchdog: normal boot
  EXPECT_FALSE(otaUmTriggerTake(&t, true, NULL, NULL));           // and it does not wait for later
}

TEST(OtaUpdateMode, APowerCutLeavesGarbageThatBootsNormally) {
  for (int fill = 0; fill < 256; fill++) {
    OtaUmTrigger t = garbage((uint8_t)fill);
    EXPECT_FALSE(otaUmTriggerTake(&t, true, NULL, NULL)) << fill;
    EXPECT_EQ(0u, t.magic);                                       // and is wiped
  }
  OtaUmTrigger t = otaUmTriggerArm(garbage(0), 1);
  t.channel ^= 1;                                                 // one bit off
  EXPECT_FALSE(otaUmTriggerTake(&t, true, NULL, NULL));
  t = otaUmTriggerArm(garbage(0), 1);
  t.counter = 0;
  t.check = otaUmTriggerCheck(t.magic, t.channel, t.counter);
  EXPECT_FALSE(otaUmTriggerTake(&t, true, NULL, NULL));
  EXPECT_FALSE(otaUmTriggerTake(NULL, true, NULL, NULL));
}

TEST(OtaUpdateMode, RequestsAreNumberedWhilePowerHolds) {
  OtaUmTrigger t = otaUmTriggerArm(garbage(0x5C), 0);
  ASSERT_TRUE(otaUmTriggerTake(&t, true, NULL, NULL));
  t = otaUmTriggerArm(t, 0);                            // the spent record still counts
  uint8_t counter = 0;
  ASSERT_TRUE(otaUmTriggerTake(&t, true, NULL, &counter));
  EXPECT_EQ(2, counter);
  t.counter = 0xFF;
  t.check = otaUmTriggerCheck(t.magic, t.channel, t.counter);
  EXPECT_EQ(1, otaUmTriggerArm(t, 0).counter);          // wraps past zero
  EXPECT_EQ(0, otaUmTriggerArm(t, OTA_UM_CHANNEL_MAX + 1).channel);   // an unknown channel: the native one
}

TEST(OtaUpdateMode, TheDeadlineEndsItAcrossTheMillisWrap) {
  EXPECT_FALSE(otaUmDeadlinePassed(1000, 1000));
  EXPECT_FALSE(otaUmDeadlinePassed(1000, 1000 + OTA_UM_DEADLINE_MS - 1));
  EXPECT_TRUE(otaUmDeadlinePassed(1000, 1000 + OTA_UM_DEADLINE_MS));
  EXPECT_FALSE(otaUmDeadlinePassed(0xFFFFFF00u, 0x100u));                       // 512 ms, wrapped
  EXPECT_TRUE(otaUmDeadlinePassed(0xFFFFFF00u, (uint32_t)(0xFFFFFF00u + OTA_UM_DEADLINE_MS)));
  EXPECT_LE(OTA_UM_DEADLINE_MS, 10UL * 60 * 1000);      // a stuck update mode is minutes, not hours
}

TEST(OtaUpdateMode, NothingToTakeIsNotAFailure) {
  EXPECT_EQ(OTA_UM_WRITTEN, otaUmOutcomeOf(true, "OK: v1 written and verified, rebooting"));
  EXPECT_EQ(OTA_UM_CURRENT, otaUmOutcomeOf(false, "OK: already up to date: v1 (abc1234)"));
  EXPECT_EQ(OTA_UM_CURRENT, otaUmOutcomeOf(false, "OK: the channel offers an older build (v0); not taken"));
  EXPECT_EQ(OTA_UM_FAILED, otaUmOutcomeOf(false, "ERR: manifest HTTP -1, largest block 16372 B of 41200 B free"));
  EXPECT_EQ(OTA_UM_FAILED, otaUmOutcomeOf(false, ""));
  EXPECT_EQ(OTA_UM_FAILED, otaUmOutcomeOf(false, NULL));
  EXPECT_STREQ("the download", otaUmStepName(OTA_UM_STEP_DOWNLOAD));
  EXPECT_STREQ("?", otaUmStepName(OTA_UM_STEP_COUNT));
}
