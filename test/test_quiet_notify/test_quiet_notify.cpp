#include <gtest/gtest.h>
#include "helpers/QuietNotify.h"

static const uint32_t NOON_UTC = 1796040000UL;   // a day in 2026 at 12:00:00 UTC (1796040000 % 86400 == 43200)

static QuietSettings settings(bool app, int from, int to) {
  QuietSettings s;
  s.while_app = app;
  s.from_min = (uint16_t)from;
  s.to_min = (uint16_t)to;
  return s;
}

TEST(QuietNotify, UntouchedNothingIsSilenced) {
  QuietSettings s = settings(false, QUIET_NO_TIME, QUIET_NO_TIME);
  EXPECT_FALSE(notifySilenced(s, true, 120));
  EXPECT_FALSE(notifySilenced(s, false, 120));
}

TEST(QuietNotify, SilentWhileAnAppIsConnectedAndOnlyThen) {
  QuietSettings s = settings(true, QUIET_NO_TIME, QUIET_NO_TIME);
  EXPECT_TRUE(notifySilenced(s, true, 720));
  EXPECT_FALSE(notifySilenced(s, false, 720));
}

TEST(QuietNotify, QuietHoursInsideOneDay) {
  QuietSettings s = settings(false, 13 * 60, 15 * 60);
  EXPECT_FALSE(notifySilenced(s, false, 13 * 60 - 1));
  EXPECT_TRUE(notifySilenced(s, false, 13 * 60));
  EXPECT_TRUE(notifySilenced(s, false, 15 * 60 - 1));
  EXPECT_FALSE(notifySilenced(s, false, 15 * 60)) << "the end is the first loud minute";
}

TEST(QuietNotify, QuietHoursAcrossMidnight) {
  QuietSettings s = settings(false, 22 * 60, 7 * 60);
  EXPECT_FALSE(notifySilenced(s, false, 21 * 60 + 59));
  EXPECT_TRUE(notifySilenced(s, false, 22 * 60));
  EXPECT_TRUE(notifySilenced(s, false, 0));
  EXPECT_TRUE(notifySilenced(s, false, 6 * 60 + 59));
  EXPECT_FALSE(notifySilenced(s, false, 7 * 60));
  EXPECT_FALSE(notifySilenced(s, false, 12 * 60));
}

TEST(QuietNotify, WithNoClockThereAreNoQuietHours) {
  QuietSettings s = settings(false, 22 * 60, 7 * 60);
  EXPECT_FALSE(notifySilenced(s, false, -1));
  s.while_app = true;
  EXPECT_TRUE(notifySilenced(s, true, -1)) << "the app rule needs no clock";
}

TEST(QuietNotify, TimesThatAreNoTimesSwitchTheHoursOff) {
  EXPECT_FALSE(quietHoursOn(settings(false, QUIET_NO_TIME, 60)));
  EXPECT_FALSE(quietHoursOn(settings(false, 60, 1440)));
  EXPECT_FALSE(quietHoursOn(settings(false, 60, 60)));
  EXPECT_TRUE(quietHoursOn(settings(false, 0, 1439)));
}

TEST(QuietClock, TheLocalMinuteFollowsTheTimeZone) {
  ASSERT_EQ(43200u, NOON_UTC % 86400);
  EXPECT_EQ(12 * 60, quietLocalMinute(NOON_UTC, 0));
  EXPECT_EQ(13 * 60, quietLocalMinute(NOON_UTC, 1));
  EXPECT_EQ(17 * 60 + 30, quietLocalMinute(NOON_UTC, 5.5f));
  EXPECT_EQ(2 * 60, quietLocalMinute(NOON_UTC, -10));
  EXPECT_EQ(1 * 60, quietLocalMinute(NOON_UTC, 13)) << "past midnight into the next day";
  EXPECT_EQ(23 * 60, quietLocalMinute(NOON_UTC + 12 * 3600, -1));
}

TEST(QuietClock, AClockThatWasNeverSetGivesNoMinute) {
  EXPECT_EQ(-1, quietLocalMinute(0, 1));
  EXPECT_EQ(-1, quietLocalMinute(QUIET_CLOCK_SET_MIN - 1, 1));
  EXPECT_GE(quietLocalMinute(QUIET_CLOCK_SET_MIN, 0), 0);
}

TEST(QuietWords, HoursAsTheOwnerWritesThem) {
  uint16_t from = 1, to = 2;
  ASSERT_TRUE(quietParseHours("22:00-07:30", &from, &to));
  EXPECT_EQ(22 * 60, from);
  EXPECT_EQ(7 * 60 + 30, to);
  ASSERT_TRUE(quietParseHours("00:00-23:59", &from, &to));
  EXPECT_EQ(0, from);
  EXPECT_EQ(1439, to);
}

TEST(QuietWords, AnythingElseIsRefusedAndChangesNothing) {
  uint16_t from = 1, to = 2;
  for (const char* bad : { "", "22-07", "22:00", "22:00-7:00", "24:00-07:00", "22:60-07:00", "22:00-24:00",
                           "22:00-07:60", "22:00-22:00", "22.00-07.00", "22:00 07:00", "2a:00-07:00", "22:00-07:000" }) {
    EXPECT_FALSE(quietParseHours(bad, &from, &to)) << "'" << bad << "'";
  }
  EXPECT_EQ(1, from);
  EXPECT_EQ(2, to);
}

TEST(QuietWords, TheSettingsAsTheConsoleShowsThem) {
  char out[40];
  quietFormat(settings(true, 22 * 60, 7 * 60 + 5), out, sizeof(out));
  EXPECT_STREQ("app=on hours=22:00-07:05", out);
  quietFormat(settings(false, QUIET_NO_TIME, QUIET_NO_TIME), out, sizeof(out));
  EXPECT_STREQ("app=off hours=off", out);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
