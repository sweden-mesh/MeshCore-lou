#include <gtest/gtest.h>
#include "helpers/LowBattery.h"

// Minutes after the first look, in milliseconds.
static uint32_t at(uint32_t minutes) { return 1000 + minutes * 60000UL; }

// Feeds a reading at each minute from [from] to [to]; returns the minute it said "off", or 0.
static uint32_t offAt(LowBattery& b, uint32_t from, uint32_t to, uint16_t mv, uint16_t threshold = 3300, bool external = false) {
  for (uint32_t m = from; m <= to; m++) {
    if (b.due(at(m)) && b.reading(at(m), mv, threshold, external)) return m;
  }
  return 0;
}

TEST(LowBattery, AReadingIsTakenOnceAMinute) {
  LowBattery b;
  EXPECT_FALSE(b.due(1000)) << "the first look only starts the clock";
  EXPECT_FALSE(b.due(1000 + 59999));
  EXPECT_TRUE(b.due(1000 + 60000));
  b.reading(1000 + 60000, 4000, 3300, false);
  EXPECT_FALSE(b.due(1000 + 119999));
  EXPECT_TRUE(b.due(1000 + 120000));
}

TEST(LowBattery, AHealthyBatteryNeverSwitchesOff) {
  LowBattery b;
  b.due(at(0));
  EXPECT_EQ(0u, offAt(b, 1, 600, 3900));
}

TEST(LowBattery, AnEmptyOneSwitchesOffButNotInTheFirstFiveMinutes) {
  LowBattery b;
  b.due(at(0));
  EXPECT_EQ(5u, offAt(b, 1, 60, 3100)) << "three low readings are there at minute 3; the grace runs to minute 5";
}

TEST(LowBattery, LaterItTakesThreeLowReadingsInARow) {
  LowBattery b;
  b.due(at(0));
  ASSERT_EQ(0u, offAt(b, 1, 30, 3900));
  EXPECT_EQ(33u, offAt(b, 31, 60, 3200));
}

TEST(LowBattery, OneGoodReadingStartsTheCountOver) {
  LowBattery b;
  b.due(at(0));
  offAt(b, 1, 30, 3900);
  ASSERT_EQ(0u, offAt(b, 31, 32, 3200));
  EXPECT_EQ(2, b.lowReadings());
  ASSERT_EQ(0u, offAt(b, 33, 33, 3400)) << "a sag under load that recovers is not an empty battery";
  EXPECT_EQ(0, b.lowReadings());
  EXPECT_EQ(36u, offAt(b, 34, 60, 3200));
}

TEST(LowBattery, AReadingAtTheThresholdIsNotLow) {
  LowBattery b;
  b.due(at(0));
  EXPECT_EQ(0u, offAt(b, 1, 60, 3300));
  EXPECT_EQ(63u, offAt(b, 61, 90, 3299));
}

TEST(LowBattery, AReadingOfZeroIsNoReading) {
  LowBattery b;
  b.due(at(0));
  EXPECT_EQ(0u, offAt(b, 1, 600, 0)) << "a board that cannot read its battery never switches off";
}

TEST(LowBattery, OnExternalPowerItNeverSwitchesOffAndTheCountStartsOver) {
  LowBattery b;
  b.due(at(0));
  EXPECT_EQ(0u, offAt(b, 1, 60, 3100, 3300, true));
  EXPECT_EQ(63u, offAt(b, 61, 90, 3100, 3300, false)) << "unplugged: three readings from then";
}

TEST(LowBattery, AThresholdOfZeroSwitchesItOff) {
  LowBattery b;
  b.due(at(0));
  EXPECT_EQ(0u, offAt(b, 1, 600, 2900, 0));
}

TEST(LowBattery, TheThresholdIsTheOwners) {
  LowBattery b;
  b.due(at(0));
  EXPECT_EQ(0u, offAt(b, 1, 60, 3250, 3200));
  EXPECT_EQ(63u, offAt(b, 61, 90, 3250, 3300));
}

TEST(LowBattery, WhatAThresholdMayBe) {
  EXPECT_TRUE(lowBatteryThresholdOk(0));
  EXPECT_TRUE(lowBatteryThresholdOk(LOWBATT_DEFAULT_MV));
  EXPECT_TRUE(lowBatteryThresholdOk(2800));
  EXPECT_TRUE(lowBatteryThresholdOk(3700));
  EXPECT_FALSE(lowBatteryThresholdOk(2799));
  EXPECT_FALSE(lowBatteryThresholdOk(3701)) << "a healthy cell would be switched off at every start";
  EXPECT_FALSE(lowBatteryThresholdOk(1));
  EXPECT_FALSE(lowBatteryThresholdOk(33));
}

TEST(LowBattery, TheClockMayWrap) {
  LowBattery b;
  uint32_t t = 0xFFFFFFFFu - 100000u;   // the clock wraps during the second minute
  b.due(t);
  uint32_t off = 0;
  for (uint32_t m = 1; m <= 10 && !off; m++) {
    uint32_t now = t + m * 60000UL;
    if (b.due(now) && b.reading(now, 3000, 3300, false)) off = m;
  }
  EXPECT_EQ(5u, off);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
