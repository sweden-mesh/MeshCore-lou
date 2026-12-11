// The GPS looked for in the loop instead of in setup (src/helpers/GpsLateDetect.h, L22-X33).
#include <gtest/gtest.h>
#include "helpers/GpsLateDetect.h"

TEST(GpsLateDetect, a_gps_that_speaks_is_found_at_once_not_after_five_seconds) {
  GpsLateDetect d;
  gpsLateStart(&d, 1000);
  EXPECT_EQ(GPS_LATE_WAITING, gpsLateStep(&d, 1010, false));
  EXPECT_EQ(GPS_LATE_FOUND, gpsLateStep(&d, 1300, true));
  EXPECT_FALSE(d.pending);
}

TEST(GpsLateDetect, no_gps_is_given_up_after_stocks_five_seconds_and_not_before) {
  GpsLateDetect d;
  gpsLateStart(&d, 1000);
  EXPECT_EQ(GPS_LATE_WAITING, gpsLateStep(&d, 1000 + GPS_LATE_DETECT_MS - 1, false));
  EXPECT_EQ(GPS_LATE_ABSENT, gpsLateStep(&d, 1000 + GPS_LATE_DETECT_MS, false));
  EXPECT_FALSE(d.pending);
  // over is over: a byte after the look does not make a GPS of it
  EXPECT_EQ(GPS_LATE_ABSENT, gpsLateStep(&d, 1000 + GPS_LATE_DETECT_MS + 10, true));
}

TEST(GpsLateDetect, the_five_seconds_hold_across_a_millis_wrap) {
  GpsLateDetect d;
  const uint32_t start = 0xFFFFFF00UL;
  gpsLateStart(&d, start);
  EXPECT_EQ(GPS_LATE_WAITING, gpsLateStep(&d, (uint32_t)(start + 512U), false));   // wrapped
  EXPECT_EQ(GPS_LATE_ABSENT, gpsLateStep(&d, (uint32_t)(start + GPS_LATE_DETECT_MS), false));
}

TEST(GpsLateDetect, a_setting_while_looking_is_kept_and_applied_when_found) {
  GpsLateDetect d;
  gpsLateStart(&d, 0);
  EXPECT_TRUE(gpsLateWant(&d, true));              // the saved "gps on", just after setup
  ASSERT_EQ(GPS_LATE_FOUND, gpsLateStep(&d, 200, true));
  EXPECT_TRUE(gpsLateStaysOn(true, false, d.wanted));
  GpsLateDetect off;
  gpsLateStart(&off, 0);
  EXPECT_TRUE(gpsLateWant(&off, false));
  ASSERT_EQ(GPS_LATE_FOUND, gpsLateStep(&off, 200, true));
  EXPECT_FALSE(gpsLateStaysOn(true, true, off.wanted));   // "off" wins over a board that keeps it
}

TEST(GpsLateDetect, after_the_look_a_setting_goes_the_stock_way) {
  GpsLateDetect d;
  gpsLateStart(&d, 0);
  gpsLateStep(&d, GPS_LATE_DETECT_MS, false);
  EXPECT_FALSE(gpsLateWant(&d, true));
}

TEST(GpsLateDetect, with_no_setting_the_gps_is_left_as_stock_leaves_it) {
  EXPECT_TRUE(gpsLateStaysOn(true, true, -1));     // PERSISTANT_GPS or a board that keeps it on
  EXPECT_FALSE(gpsLateStaysOn(true, false, -1));
  EXPECT_FALSE(gpsLateStaysOn(false, true, 1));    // no GPS: nothing to keep on
}

// Quick start-up (helpers/BootQuick.h, operator 2026-12-11).
#include "helpers/BootQuick.h"

TEST(BootQuick, OnOrOffAndNothingElse) {
  EXPECT_EQ(1, bootQuickParse("on"));
  EXPECT_EQ(0, bootQuickParse("off"));
  EXPECT_EQ(-1, bootQuickParse("On"));
  EXPECT_EQ(-1, bootQuickParse("1"));
  EXPECT_EQ(-1, bootQuickParse("offf"));
  EXPECT_EQ(-1, bootQuickParse("onx"));
  EXPECT_EQ(-1, bootQuickParse("o"));
  EXPECT_EQ(-1, bootQuickParse(""));
  EXPECT_EQ(-1, bootQuickParse(nullptr));
}

TEST(BootQuick, OnByDefaultAndForAnySavedValueButZero) {
  EXPECT_TRUE(bootQuickOn(BOOT_QUICK_DEFAULT));
  EXPECT_TRUE(bootQuickOn(1));
  EXPECT_TRUE(bootQuickOn(255));
  EXPECT_FALSE(bootQuickOn(0));
}
