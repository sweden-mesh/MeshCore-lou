#include <gtest/gtest.h>
#include "helpers/RtcBackup.h"

static const uint32_t BUILD = 1796342400UL;   // 2026-12-04 00:00 UTC
static const uint32_t NOW = BUILD + 20 * 3600;

TEST(RtcBuildDay, ReadsTheCompilersDate) {
  EXPECT_EQ(BUILD, rtcBuildDayEpoch("Dec  4 2026"));
  EXPECT_EQ(1772323200UL, rtcBuildDayEpoch("Mar  1 2026"));
  EXPECT_EQ(1709164800UL, rtcBuildDayEpoch("Feb 29 2024")) << "a leap day";
  EXPECT_EQ(1798675200UL, rtcBuildDayEpoch("Dec 31 2026"));
  EXPECT_EQ(1798761600UL, rtcBuildDayEpoch("Jan  1 2027"));
}

TEST(RtcBuildDay, WhatIsNoDateIsZero) {
  EXPECT_EQ(0u, rtcBuildDayEpoch(NULL));
  EXPECT_EQ(0u, rtcBuildDayEpoch(""));
  EXPECT_EQ(0u, rtcBuildDayEpoch("Dec  4 26"));
  EXPECT_EQ(0u, rtcBuildDayEpoch("Foo  4 2026"));
  EXPECT_EQ(0u, rtcBuildDayEpoch("Dec  0 2026"));
  EXPECT_EQ(0u, rtcBuildDayEpoch("Dec  4 1999"));
}

TEST(RtcBackup, ATimeWithItsCheckWordIsBelieved) {
  EXPECT_TRUE(rtcBackupUsable(true, NOW, rtcBackupCheckOf(NOW), BUILD));
  EXPECT_TRUE(rtcBackupUsable(true, NOW + 3 * 365 * 86400UL, rtcBackupCheckOf(NOW + 3 * 365 * 86400UL), BUILD))
      << "an image in use for years keeps its clock across a restart";
  EXPECT_TRUE(rtcBackupUsable(true, NOW, rtcBackupCheckOf(NOW), 0)) << "the build day is not needed for it";
}

TEST(RtcBackup, WithoutTheMagicWordNothingIsBelieved) {
  EXPECT_FALSE(rtcBackupUsable(false, NOW, rtcBackupCheckOf(NOW), BUILD));
}

TEST(RtcBackup, TheWordFoundOnTheHeltecIn2072IsNotATime) {
  const uint32_t found = 0xC04FC359UL;   // 2072-03-29, read as the clock on 2026-12-04
  EXPECT_FALSE(rtcBackupUsable(true, found, 0x12345678UL, BUILD));
  EXPECT_FALSE(rtcBackupUsable(true, found, rtcBackupCheckOf(found), BUILD)) << "not even with a check word that fits";
}

TEST(RtcBackup, NeverOutsideTheYearsAClockCanShow) {
  EXPECT_FALSE(rtcBackupUsable(true, RTC_BACKUP_TIME_MIN, rtcBackupCheckOf(RTC_BACKUP_TIME_MIN), BUILD)) << "the seed itself is no set clock";
  EXPECT_TRUE(rtcBackupUsable(true, RTC_BACKUP_TIME_MIN + 1, rtcBackupCheckOf(RTC_BACKUP_TIME_MIN + 1), BUILD));
  EXPECT_TRUE(rtcBackupUsable(true, RTC_BACKUP_TIME_MAX - 1, rtcBackupCheckOf(RTC_BACKUP_TIME_MAX - 1), BUILD));
  EXPECT_FALSE(rtcBackupUsable(true, RTC_BACKUP_TIME_MAX, rtcBackupCheckOf(RTC_BACKUP_TIME_MAX), BUILD));
  EXPECT_FALSE(rtcBackupUsable(true, 0, rtcBackupCheckOf(0), BUILD));
  EXPECT_FALSE(rtcBackupUsable(true, 0xFFFFFFFFUL, rtcBackupCheckOf(0xFFFFFFFFUL), BUILD));
}

TEST(RtcBackup, ATimeFromTheImageBeforeHasNoCheckWordAndIsBelievedOnlyNearTheBuildDay) {
  const uint32_t stray_check = 0xDEADBEEFUL;
  EXPECT_TRUE(rtcBackupUsable(true, NOW, stray_check, BUILD)) << "the clock of a radio updated on the build day";
  EXPECT_TRUE(rtcBackupUsable(true, BUILD + 399 * 86400UL, stray_check, BUILD)) << "updated a year after the build";
  EXPECT_FALSE(rtcBackupUsable(true, BUILD + 401 * 86400UL, stray_check, BUILD));
  EXPECT_TRUE(rtcBackupUsable(true, BUILD - 29 * 86400UL, stray_check, BUILD)) << "a clock a little behind";
  EXPECT_FALSE(rtcBackupUsable(true, BUILD - 31 * 86400UL, stray_check, BUILD));
  EXPECT_FALSE(rtcBackupUsable(true, NOW, stray_check, 0)) << "with no build day there is nothing to hold it against";
}

TEST(RtcBackup, TheCheckWordBelongsToItsTime) {
  EXPECT_NE(rtcBackupCheckOf(NOW), rtcBackupCheckOf(NOW + 1));
  EXPECT_NE(NOW, rtcBackupCheckOf(NOW)) << "a memory of equal words is no time with its check";
  EXPECT_NE(0u, rtcBackupCheckOf(0)) << "nor a memory of zeros";
  EXPECT_NE(0xFFFFFFFFUL, rtcBackupCheckOf(0xFFFFFFFFUL));
  // a time far from the build day, with the check of another time: not believed
  const uint32_t far = BUILD + 3 * 365 * 86400UL;
  EXPECT_FALSE(rtcBackupUsable(true, far, rtcBackupCheckOf(far + 1), BUILD));
}

TEST(RtcPlausible, ATimeThatCanBeThePresentForThisImage) {
  EXPECT_TRUE(rtcTimePlausible(NOW, BUILD));
  EXPECT_TRUE(rtcTimePlausible(BUILD + 9 * 365 * 86400UL, BUILD)) << "an image in use for nine years";
  EXPECT_FALSE(rtcTimePlausible(BUILD + 11 * 365 * 86400UL, BUILD));
  EXPECT_TRUE(rtcTimePlausible(1715770351UL, BUILD)) << "the firmware's old default of May 2024 is behind, not impossible";
  EXPECT_TRUE(rtcTimePlausible(0, BUILD));
}

TEST(RtcPlausible, TheTimesFoundOnTheHeltecAreNot) {
  EXPECT_FALSE(rtcTimePlausible(3226452848UL, BUILD)) << "its clock, 2072";
  EXPECT_FALSE(rtcTimePlausible(RTC_BACKUP_TIME_MAX, BUILD));
  EXPECT_FALSE(rtcTimePlausible(RTC_BACKUP_TIME_MAX, 0)) << "2050 is the limit whatever the build day";
  EXPECT_TRUE(rtcTimePlausible(RTC_BACKUP_TIME_MAX - 1, 0)) << "with no build day only that limit holds";
}

TEST(RtcStamp, AStampThatCannotBeATimeBecomesTheEarliestAndNeverZero) {
  EXPECT_EQ(NOW, rtcStampOrEarliest(NOW, BUILD));
  EXPECT_EQ(RTC_BACKUP_TIME_MIN, rtcStampOrEarliest(3226452848UL, BUILD));
  EXPECT_NE(0u, rtcStampOrEarliest(0xFFFFFFFFUL, BUILD)) << "the contact listing leaves out a contact stamped 0";
  EXPECT_EQ(0u, rtcStampOrEarliest(0, BUILD)) << "a stamp of 0 was 0 before and stays";
}

TEST(RtcStamp, OnlyAnObservedTimeSetsTheClock) {
  EXPECT_TRUE(rtcStampTellsTheTime(NOW, BUILD));
  EXPECT_FALSE(rtcStampTellsTheTime(3226452848UL, BUILD));
  EXPECT_FALSE(rtcStampTellsTheTime(RTC_BACKUP_TIME_MIN, BUILD)) << "a mended stamp is no observed time";
  EXPECT_TRUE(rtcStampTellsTheTime(RTC_BACKUP_TIME_MIN + 1, BUILD));
  EXPECT_FALSE(rtcStampTellsTheTime(1715770351UL, BUILD)) << "before the firmware's earliest: the clock would go back";
  EXPECT_FALSE(rtcStampTellsTheTime(0, BUILD));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
