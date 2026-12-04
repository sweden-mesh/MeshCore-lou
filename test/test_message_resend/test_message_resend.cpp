#include <gtest/gtest.h>
#include <string>
#include "helpers/MessageResend.h"

static const uint8_t KEY[6] = { 1, 2, 3, 4, 5, 6 };

// Takes one message with [extra] extra attempts, first code 100, sent at 1000 with a 5 s wait.
static bool takeOne(ResendList& list, uint8_t extra, uint32_t code = 100, uint32_t now = 1000) {
  return list.take(extra, 0, KEY, 777, "hello", code, now, 5000);
}

TEST(Resend, OffTakesNothing) {
  ResendList list;
  EXPECT_FALSE(takeOne(list, 0));
  EXPECT_EQ(0, list.pending());
}

TEST(Resend, TheSettingIsZeroToFive) {
  EXPECT_TRUE(resendSettingOk(0));
  EXPECT_TRUE(resendSettingOk(5));
  EXPECT_FALSE(resendSettingOk(6));
  EXPECT_FALSE(resendSettingOk(-1));
  ResendList list;
  EXPECT_FALSE(takeOne(list, 6)) << "a stored value out of range takes nothing";
}

TEST(Resend, AMessageTheAppRetriesItselfIsNotTaken) {
  ResendList list;
  EXPECT_FALSE(list.take(2, 1, KEY, 777, "hello", 100, 1000, 5000)) << "two layers must not both try again";
  EXPECT_EQ(0, list.pending());
}

TEST(Resend, AMessageWithNoCodeOrTooLongIsNotTaken) {
  ResendList list;
  EXPECT_FALSE(list.take(2, 0, KEY, 777, "hello", 0, 1000, 5000));
  std::string longest(RESEND_TEXT_MAX, 'x'), too_long(RESEND_TEXT_MAX + 1, 'x');
  EXPECT_FALSE(list.take(2, 0, KEY, 777, too_long.c_str(), 100, 1000, 5000));
  EXPECT_TRUE(list.take(2, 0, KEY, 777, longest.c_str(), 100, 1000, 5000));
  EXPECT_EQ(longest, list.at(0)->text);
}

TEST(Resend, NothingIsDueBeforeTheWaitIsOver) {
  ResendList list;
  ASSERT_TRUE(takeOne(list, 2));
  EXPECT_EQ(-1, list.due(1000));
  EXPECT_EQ(-1, list.due(5999));
  EXPECT_EQ(0, list.due(6000));
}

TEST(Resend, TheWaitIsRightAcrossTheClocksWrap) {
  ResendList list;
  ASSERT_TRUE(takeOne(list, 2, 100, 0xFFFFF000u));
  EXPECT_EQ(-1, list.due(0xFFFFF000u + 4999u));
  EXPECT_EQ(0, list.due(0xFFFFF000u + 5000u)) << "that is past the wrap";
}

TEST(Resend, AConfirmationEndsTheTryingAndIsReportedUnderTheFirstCode) {
  ResendList list;
  ASSERT_TRUE(takeOne(list, 2));
  uint32_t first = 0;
  EXPECT_FALSE(list.confirmed(999, &first)) << "someone else's";
  EXPECT_TRUE(list.confirmed(100, &first));
  EXPECT_EQ(100u, first);
  EXPECT_EQ(0, list.pending());
  EXPECT_EQ(-1, list.due(99999));
  EXPECT_FALSE(list.confirmed(100, &first)) << "the same confirmation heard twice";
}

TEST(Resend, EveryAttemptHasItsOwnCodeAndAnyOfThemConfirms) {
  ResendList list;
  ASSERT_TRUE(takeOne(list, 3));
  list.sentAgain(0, 101, 6000, 5000);
  list.sentAgain(0, 102, 11000, 5000);
  uint32_t first = 0;
  ASSERT_TRUE(list.confirmed(101, &first)) << "a late confirmation of an earlier attempt";
  EXPECT_EQ(100u, first);
  EXPECT_EQ(0, list.pending());
}

TEST(Resend, ACodeOfAnAttemptNotYetMadeConfirmsNothing) {
  ResendList list;
  ASSERT_TRUE(takeOne(list, 3));
  uint32_t first = 0;
  EXPECT_FALSE(list.confirmed(0, &first)) << "the empty places of the code list are zero";
  EXPECT_EQ(1, list.pending());
}

TEST(Resend, AsManyExtraAttemptsAsTheSettingAndNoMore) {
  for (int extra = 1; extra <= RESEND_MAX_EXTRA; extra++) {
    ResendList list;
    ASSERT_TRUE(takeOne(list, (uint8_t)extra));
    int made = 0;
    uint32_t now = 1000;
    while (list.mayTryAgain(0)) {
      now += 5000;
      ASSERT_EQ(0, list.due(now));
      EXPECT_EQ(made + 1, list.nextAttempt(0));
      list.sentAgain(0, 200 + made, now, 5000);
      made++;
      ASSERT_LE(made, RESEND_MAX_EXTRA);
    }
    EXPECT_EQ(extra, made) << extra;
    EXPECT_EQ(100u, list.drop(0)) << "the app hears of the end under the first code";
    EXPECT_EQ(0, list.pending());
  }
}

TEST(Resend, OnlyTheLastAttemptGoesByFlood) {
  ResendList list;
  ASSERT_TRUE(takeOne(list, 3));
  EXPECT_FALSE(list.nextIsLast(0));
  list.sentAgain(0, 101, 6000, 5000);
  EXPECT_FALSE(list.nextIsLast(0));
  list.sentAgain(0, 102, 11000, 5000);
  EXPECT_TRUE(list.nextIsLast(0));
  list.sentAgain(0, 103, 16000, 5000);
  EXPECT_FALSE(list.mayTryAgain(0));
  ResendList one;
  ASSERT_TRUE(takeOne(one, 1));
  EXPECT_TRUE(one.nextIsLast(0)) << "with one extra attempt, that one is the last";
}

TEST(Resend, EachAttemptWaitsItsOwnWait) {
  ResendList list;
  ASSERT_TRUE(takeOne(list, 2));
  list.sentAgain(0, 101, 6000, 20000);   // the flood's estimate is longer
  EXPECT_EQ(-1, list.due(25999));
  EXPECT_EQ(0, list.due(26000));
}

TEST(Resend, FourAtATimeAndTheFifthIsNotTaken) {
  ResendList list;
  for (uint32_t i = 0; i < RESEND_SLOTS; i++) ASSERT_TRUE(takeOne(list, 2, 100 + i));
  EXPECT_FALSE(takeOne(list, 2, 500));
  EXPECT_EQ(RESEND_SLOTS, list.pending());
  uint32_t first = 0;
  ASSERT_TRUE(list.confirmed(102, &first));
  EXPECT_TRUE(takeOne(list, 2, 500)) << "a confirmed one frees its place";
  EXPECT_NE(nullptr, list.at(2));
  EXPECT_EQ(500u, list.at(2)->codes[0]);
}

TEST(Resend, MessagesDoNotMixUp) {
  ResendList list;
  ASSERT_TRUE(list.take(2, 0, KEY, 1, "one", 100, 1000, 5000));
  ASSERT_TRUE(list.take(2, 0, KEY, 2, "two", 200, 3000, 5000));
  EXPECT_EQ(0, list.due(6000));
  list.sentAgain(0, 101, 6000, 5000);
  EXPECT_EQ(1, list.due(8000));
  uint32_t first = 0;
  ASSERT_TRUE(list.confirmed(101, &first));
  EXPECT_EQ(100u, first);
  EXPECT_STREQ("two", list.at(1)->text);
  EXPECT_EQ(nullptr, list.at(0));
}

TEST(Resend, ASlotThatIsNotInUseDoesNothing) {
  ResendList list;
  EXPECT_FALSE(list.mayTryAgain(0));
  EXPECT_FALSE(list.mayTryAgain(-1));
  EXPECT_FALSE(list.mayTryAgain(RESEND_SLOTS));
  EXPECT_EQ(0u, list.drop(0));
  list.sentAgain(0, 5, 1, 1);
  EXPECT_EQ(0, list.pending());
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
