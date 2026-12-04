#include <gtest/gtest.h>
#include "helpers/IdleSleep.h"

TEST(IdleSleep, AFreshStartIsNotIdleForAMinute) {
  IdleSleep idle;
  EXPECT_FALSE(idle.update(1000, false, false));
  EXPECT_FALSE(idle.update(60999, false, false));
  EXPECT_TRUE(idle.update(61000, false, false)) << "sixty seconds after the first look";
  EXPECT_TRUE(idle.update(900000, false, false));
}

TEST(IdleSleep, AConnectedAppIsNeverIdle) {
  IdleSleep idle;
  for (uint32_t t = 0; t < 600000; t += 10000) EXPECT_FALSE(idle.update(t, true, false)) << t;
}

TEST(IdleSleep, TheMinuteCountsFromWhenTheAppLeft) {
  IdleSleep idle;
  idle.update(0, true, false);
  idle.update(500000, true, false);
  EXPECT_FALSE(idle.update(500001, false, false));
  EXPECT_FALSE(idle.update(559999, false, false));
  EXPECT_TRUE(idle.update(560000, false, false));
}

TEST(IdleSleep, AnAppThatConnectsEndsIdleAtOnce) {
  IdleSleep idle;
  idle.update(0, false, false);
  ASSERT_TRUE(idle.update(70000, false, false));
  EXPECT_FALSE(idle.update(70010, true, false));
  EXPECT_FALSE(idle.update(70020, false, false)) << "and a new minute starts when it leaves";
  EXPECT_TRUE(idle.update(130010, false, false));
}

TEST(IdleSleep, ASerialByteEndsIdleForAMinuteEvenWithNoFrame) {
  IdleSleep idle;
  idle.update(0, false, false);
  ASSERT_TRUE(idle.update(70000, false, false));
  EXPECT_FALSE(idle.update(70010, false, true));
  EXPECT_FALSE(idle.update(100000, false, false)) << "a PC app's second try finds it awake";
  EXPECT_FALSE(idle.update(130009, false, false));
  EXPECT_TRUE(idle.update(130010, false, false));
}

TEST(IdleSleep, EachSerialByteStartsTheHoldAgain) {
  IdleSleep idle;
  idle.update(0, false, false);
  idle.update(70000, false, true);
  idle.update(120000, false, true);
  EXPECT_FALSE(idle.update(179999, false, false));
  EXPECT_TRUE(idle.update(180000, false, false));
}

TEST(IdleSleep, ASerialByteInTheFirstMinuteDoesNotMakeItIdleSooner) {
  IdleSleep idle;
  idle.update(0, false, false);
  idle.update(1000, false, true);
  EXPECT_FALSE(idle.update(60500, false, false)) << "the hold runs to 61 s";
  EXPECT_TRUE(idle.update(61000, false, false));
}

TEST(IdleSleep, TheClockMayWrapAndStillBecomeIdle) {
  IdleSleep idle;
  idle.update(0xFFFFFF00u, false, false);
  EXPECT_FALSE(idle.update(0x00000100u, false, false)) << "512 ms later";
  EXPECT_TRUE(idle.update(0x0000EB00u, false, false)) << "a minute later, across the wrap";
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
