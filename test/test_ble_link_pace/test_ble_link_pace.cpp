#include <gtest/gtest.h>
#include "helpers/BleLinkPace.h"

TEST(BlePaceAsk, FastIsFifteenMillisecondsWithNoEventSkipped) {
  BleConnAsk ask = blePaceAsk(true);
  EXPECT_EQ(12, ask.min_interval);          // 15 ms in units of 1.25 ms
  EXPECT_EQ(24, ask.max_interval);          // 30 ms
  EXPECT_EQ(0, ask.latency);
}

TEST(BlePaceAsk, IdleIsSixtyMillisecondsAndOneEventMayBeSkipped) {
  BleConnAsk ask = blePaceAsk(false);
  EXPECT_EQ(48, ask.min_interval);          // 60 ms
  EXPECT_EQ(60, ask.max_interval);          // 75 ms
  EXPECT_EQ(1, ask.latency);
}

TEST(BlePaceAsk, TheWindowIsApplesFifteenMillisecondsWide) {
  for (bool fast : { true, false }) {
    BleConnAsk ask = blePaceAsk(fast);
    EXPECT_EQ(12, ask.max_interval - ask.min_interval);
  }
}

// Bluetooth: timeout > (1 + latency) * interval * 2. Apple: at most 6 s.
TEST(BlePaceAsk, TheTimeoutOutlastsTwoMissedPeriodsAndStaysUnderSixSeconds) {
  for (bool fast : { true, false }) {
    BleConnAsk ask = blePaceAsk(fast);
    double interval_ms = ask.max_interval * 1.25, timeout_ms = ask.timeout * 10.0;
    EXPECT_GT(timeout_ms, (1 + ask.latency) * interval_ms * 2);
    EXPECT_GE(ask.timeout, 400);
    EXPECT_LE(ask.timeout, 600);
  }
}

TEST(BlePaceAsk, TheTimeoutIsKeptBetweenFourAndSixSeconds) {
  EXPECT_EQ(400, blePaceTimeout(24, 0)) << "a quick link still gets four seconds of slack";
  EXPECT_EQ(600, blePaceTimeout(3200, 4)) << "a very slow link is held at Apple's six seconds";
  EXPECT_EQ(500, blePaceTimeout(800, 1)) << "between the two it follows the link: 1 s periods, one skipped";
}

TEST(BlePaceAsk, NoIntervalBelowBluetoothsMinimum) {
  EXPECT_EQ(6, blePaceUnits(1, 1250));
  EXPECT_EQ(6, blePaceUnits(7, 1250));
  EXPECT_EQ(8, blePaceUnits(10, 1250));
  EXPECT_EQ(320, blePaceUnits(BLE_PACE_ADV_MS, 625));   // advertising counts in 0.625 ms
}

TEST(BlePace, NothingHappensBeforeTheLinkIsSecured) {
  BleLinkPace pace;
  EXPECT_FALSE(pace.linked());
  EXPECT_FALSE(pace.onFrameFromApp(100));
  EXPECT_FALSE(pace.poll(5000));
  EXPECT_FALSE(pace.fast());
}

TEST(BlePace, ASecuredLinkStartsFast) {
  BleLinkPace pace;
  EXPECT_TRUE(pace.onSecured(1000));
  EXPECT_TRUE(pace.linked());
  EXPECT_TRUE(pace.fast());
}

TEST(BlePace, ItGoesIdleAfterTwoQuietSeconds) {
  BleLinkPace pace;
  pace.onSecured(1000);
  EXPECT_FALSE(pace.poll(3000)) << "exactly two seconds is not yet quiet";
  EXPECT_TRUE(pace.poll(3001));
  EXPECT_FALSE(pace.fast());
  EXPECT_FALSE(pace.poll(9000)) << "idle stays idle without being asked twice";
}

TEST(BlePace, AFrameFromTheAppKeepsAFastLinkFast) {
  BleLinkPace pace;
  pace.onSecured(1000);
  EXPECT_FALSE(pace.onFrameFromApp(2900));
  EXPECT_FALSE(pace.poll(4800)) << "two seconds count from the last frame";
  EXPECT_TRUE(pace.poll(4901));
}

TEST(BlePace, ThreeFramesCloseTogetherMakeAnIdleLinkFast) {
  BleLinkPace pace;
  pace.onSecured(0);
  pace.poll(2001);
  ASSERT_FALSE(pace.fast());
  EXPECT_FALSE(pace.onFrameFromApp(10000));
  EXPECT_FALSE(pace.onFrameFromApp(10500));
  EXPECT_TRUE(pace.onFrameFromApp(11000));
  EXPECT_TRUE(pace.fast());
}

TEST(BlePace, AnAppThatPollsNowAndThenStaysIdle) {
  BleLinkPace pace;
  pace.onSecured(0);
  pace.poll(2001);
  for (uint32_t t = 10000; t < 60000; t += 2001) EXPECT_FALSE(pace.onFrameFromApp(t)) << t;
  EXPECT_FALSE(pace.fast());
}

TEST(BlePace, ABurstBrokenByAGapStartsOver) {
  BleLinkPace pace;
  pace.onSecured(0);
  pace.poll(2001);
  EXPECT_FALSE(pace.onFrameFromApp(10000));
  EXPECT_FALSE(pace.onFrameFromApp(10100));
  EXPECT_FALSE(pace.onFrameFromApp(12101)) << "more than two seconds after the last: a new burst";
  EXPECT_FALSE(pace.onFrameFromApp(12200));
  EXPECT_TRUE(pace.onFrameFromApp(12300));
}

TEST(BlePace, FramesExactlyTwoSecondsApartAreStillABurst) {
  BleLinkPace pace;
  pace.onSecured(0);
  pace.poll(2001);
  EXPECT_FALSE(pace.onFrameFromApp(10000));
  EXPECT_FALSE(pace.onFrameFromApp(12000));
  EXPECT_TRUE(pace.onFrameFromApp(14000));
}

TEST(BlePace, ADroppedLinkForgetsEverything) {
  BleLinkPace pace;
  pace.onSecured(0);
  pace.onDisconnected();
  EXPECT_FALSE(pace.linked());
  EXPECT_FALSE(pace.fast());
  EXPECT_FALSE(pace.poll(99999));
  EXPECT_TRUE(pace.onSecured(100000));
  EXPECT_TRUE(pace.fast());
}

TEST(BlePace, TheClockMayWrap) {
  BleLinkPace pace;
  pace.onSecured(0xFFFFFF00u);
  EXPECT_FALSE(pace.poll(0x00000100u)) << "512 ms later, across the wrap";
  EXPECT_TRUE(pace.poll(0x00000800u));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
