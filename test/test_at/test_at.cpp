// `at`: a signed command held until a stated moment (src/helpers/AtLogic.h, lou-23 L23-3).
#include <gtest/gtest.h>
#include <string>

#include "helpers/AtLogic.h"

static AtForm parse(const char* s, uint32_t* n = nullptr, size_t* inner = nullptr) {
  uint32_t dn; size_t di;
  return atParse(s, strlen(s), n ? n : &dn, inner ? inner : &di);
}

TEST(AtParse, TheThreeFormsAndWhatIsNotAt) {
  uint32_t n = 0; size_t inner = 0;
  EXPECT_EQ(parse("at"), AT_LIST);
  EXPECT_EQ(parse("at cancel 1734200000", &n), AT_CANCEL);
  EXPECT_EQ(n, 1734200000u);
  EXPECT_EQ(parse("at 1737763200 set af 2", &n, &inner), AT_HOLD);
  EXPECT_EQ(n, 1737763200u);
  EXPECT_STREQ("at 1737763200 set af 2" + inner, "set af 2");
  EXPECT_EQ(parse("attest"), AT_NOT);
  EXPECT_EQ(parse("set at 1"), AT_NOT);
}

TEST(AtParse, MalformedIsBadNeverAGuess) {
  EXPECT_EQ(parse("at "), AT_BAD);
  EXPECT_EQ(parse("at cancel"), AT_BAD);
  EXPECT_EQ(parse("at cancel 12 x"), AT_BAD);
  EXPECT_EQ(parse("at 1737763200"), AT_BAD);          // no command
  EXPECT_EQ(parse("at 1737763200 "), AT_BAD);
  EXPECT_EQ(parse("at 1737763200  set x"), AT_BAD);   // two spaces: the command would start blank
  EXPECT_EQ(parse("at 1737763200x set x"), AT_BAD);
  EXPECT_EQ(parse("at 99999999999 set x"), AT_BAD);   // past 32 bits
  EXPECT_EQ(parse("at x set x"), AT_BAD);
}

TEST(AtInner, NoNestingNoTransmitNoClockNoRekey) {
  for (const char* c : {"at 5 ver", "trigger test", "advert", "advert.zerohop", "clock sync", "time 1737763200",
                        "rekey abc", "cmd ping"}) {
    EXPECT_TRUE(atInnerRefused(c, strlen(c))) << c;
  }
  for (const char* c : {"set af 2", "region default se", "reboot", "ota update", "set radio 869.5,62.5,8,8",
                        "timeout 5", "clockwork"}) {
    EXPECT_FALSE(atInnerRefused(c, strlen(c))) << c;
  }
}

TEST(AtHold, LimitsOnTheMomentTheClockAndTheTable) {
  AtTable t; atReset(&t);
  const uint32_t now = 1735000000;
  EXPECT_EQ(atCheckHold(&t, now, false, now + 60, 5), AT_HOLD_NO_CLOCK);
  EXPECT_EQ(atCheckHold(&t, now, true, now, 5), AT_HOLD_PAST);
  EXPECT_EQ(atCheckHold(&t, now, true, now - 1, 5), AT_HOLD_PAST);
  EXPECT_EQ(atCheckHold(&t, now, true, now + AT_AHEAD_MAX_SECS, 5), AT_HOLD_OK);
  EXPECT_EQ(atCheckHold(&t, now, true, now + AT_AHEAD_MAX_SECS + 1, 5), AT_HOLD_TOO_FAR);
  for (uint32_t i = 0; i < AT_HELD_MAX; i++) ASSERT_TRUE(atAdd(&t, 100 + i, now + 60, now, 0, "ver", 3));
  EXPECT_EQ(atCheckHold(&t, now, true, now + 60, 5), AT_HOLD_FULL);
  EXPECT_FALSE(atAdd(&t, 200, now + 60, now, 0, "ver", 3));
  EXPECT_STREQ(atHoldCheckText(AT_HOLD_FULL), "Err - at: 4 are held already");
}

TEST(AtDue, RunsWhenTheClockAndTheUptimeBothAgree) {
  AtTable t; atReset(&t);
  const uint32_t now = 1735000000, ms = 5000;
  ASSERT_TRUE(atAdd(&t, 7, now + 600, now, ms, "set af 2", 8));
  const AtEntry* e = &t.held[0];
  EXPECT_EQ(atDue(e, now + 599, ms + 599000, true), AT_WAIT);
  EXPECT_EQ(atDue(e, now + 600, ms + 600000, true), AT_RUN);
  EXPECT_EQ(atDue(e, now + 600, ms + 600000, false), AT_WAIT);   // the clock went unset: wait
}

TEST(AtDue, AClockThatJumpsForwardDoesNotRunItEarly) {
  AtTable t; atReset(&t);
  const uint32_t now = 1735000000, ms = 1000;
  ASSERT_TRUE(atAdd(&t, 7, now + 3600, now, ms, "reboot", 6));
  EXPECT_EQ(atDue(&t.held[0], now + 7200, ms + 10000, true), AT_WAIT);     // clock +2 h after 10 s up
  EXPECT_EQ(atDue(&t.held[0], now + 7200, ms + 3600000, true), AT_RUN);   // an hour of uptime later
}

TEST(AtDue, MillisWrapDoesNotBlockIt) {
  AtTable t; atReset(&t);
  const uint32_t now = 1735000000, ms = 0xFFFFF000u;
  ASSERT_TRUE(atAdd(&t, 7, now + 60, now, ms, "ver", 3));
  EXPECT_EQ(atDue(&t.held[0], now + 60, ms + 60000u, true), AT_RUN);
}

TEST(AtDue, AfterARestartUnderAnHourLateRunsLaterIsDropped) {
  AtTable t; atReset(&t);
  ASSERT_TRUE(atAdd(&t, 7, 1735000600, 1735000000, 0, "ver", 3));
  t.held[0].from_file = true;
  EXPECT_EQ(atDue(&t.held[0], 1735000599, 0, true), AT_WAIT);
  EXPECT_EQ(atDue(&t.held[0], 1735000600 + AT_LATE_MAX_SECS, 0, true), AT_RUN);
  EXPECT_EQ(atDue(&t.held[0], 1735000600 + AT_LATE_MAX_SECS + 1, 0, true), AT_DROP);
  EXPECT_EQ(atDue(&t.held[0], 1735009999, 0, false), AT_WAIT);
}

TEST(AtTable, CancelRemovesOnlyThatOneAndNextDueFindsTheRest) {
  AtTable t; atReset(&t);
  const uint32_t now = 1735000000;
  ASSERT_TRUE(atAdd(&t, 1, now + 100, now, 0, "a", 1));
  ASSERT_TRUE(atAdd(&t, 2, now + 50, now, 0, "b", 1));
  ASSERT_TRUE(atAdd(&t, 3, now + 10, now, 0, "c", 1));
  EXPECT_FALSE(atCancel(&t, 9));
  EXPECT_TRUE(atCancel(&t, 2));
  EXPECT_EQ(t.count, 2);
  EXPECT_EQ(t.held[0].id, 1u);
  EXPECT_EQ(t.held[1].id, 3u);
  AtDue d;
  EXPECT_EQ(atNextDue(&t, now + 5, 5000, true, &d), -1);
  EXPECT_EQ(atNextDue(&t, now + 10, 10000, true, &d), 1);
  EXPECT_EQ(d, AT_RUN);
}

TEST(AtFile, RoundTripComesBackFromFileAndADamagedFileHoldsNothing) {
  AtTable t; atReset(&t);
  ASSERT_TRUE(atAdd(&t, 11, 1735000600, 1735000000, 77, "set af 2", 8));
  ASSERT_TRUE(atAdd(&t, 12, 1735001600, 1735000001, 78, "region default se", 17));
  uint8_t buf[AT_FILE_MAX];
  const size_t n = atEncode(&t, buf, sizeof(buf));
  ASSERT_EQ(n, 2u + 13 + 8 + 13 + 17);
  AtTable r; atReset(&r);
  ASSERT_TRUE(atDecode(buf, n, &r));
  ASSERT_EQ(r.count, 2);
  EXPECT_EQ(r.held[1].id, 12u);
  EXPECT_EQ(r.held[1].epoch, 1735001600u);
  EXPECT_STREQ(r.held[1].command, "region default se");
  EXPECT_TRUE(r.held[0].from_file);
  for (size_t cut = 0; cut < n; cut++) {
    AtTable x; atReset(&x);
    EXPECT_FALSE(atDecode(buf, cut, &x)) << cut;
    EXPECT_EQ(x.count, 0) << cut;
  }
  buf[1] = AT_HELD_MAX + 1;
  EXPECT_FALSE(atDecode(buf, n, &r));
  EXPECT_EQ(r.count, 0);
}

TEST(AtFile, AnEmptyTableEncodesToTwoBytes) {
  AtTable t; atReset(&t);
  uint8_t buf[4];
  EXPECT_EQ(atEncode(&t, buf, sizeof(buf)), 2u);
  AtTable r; atReset(&r);
  EXPECT_TRUE(atDecode(buf, 2, &r));
  EXPECT_EQ(r.count, 0);
}

TEST(AtResults, NewestFirstCutTo40AndAtMostFour) {
  AtTable t; atReset(&t);
  for (uint32_t i = 1; i <= 6; i++) atRecord(&t, i, 100 + i, "OK");
  EXPECT_EQ(t.result_count, AT_RESULTS_KEPT);
  EXPECT_EQ(t.results[0].id, 6u);
  EXPECT_EQ(t.results[3].id, 3u);
  atRecord(&t, 9, 200, std::string(60, 'x').c_str());
  EXPECT_EQ(strlen(t.results[0].text), (size_t)AT_RESULT_TEXT);
}

TEST(AtDescribe, ListsHeldAndResultsWithinTheReply) {
  AtTable t; atReset(&t);
  char out[160];
  atDescribe(&t, out, sizeof(out));
  EXPECT_STREQ(out, "> held 0");
  ASSERT_TRUE(atAdd(&t, 11, 1735000600, 1735000000, 0, "ver", 3));
  atRecord(&t, 10, 1734999999, "OK - af 2");
  atDescribe(&t, out, sizeof(out));
  EXPECT_STREQ(out, "> held 1: 11@1735000600; ran 10: OK - af 2");
  for (uint32_t i = 0; i < 3; i++) atAdd(&t, 20 + i, 1735000600, 1735000000, 0, "ver", 3);
  for (uint32_t i = 0; i < 4; i++) atRecord(&t, 30 + i, 1, std::string(40, 'y').c_str());
  char small[160];
  atDescribe(&t, small, sizeof(small));
  EXPECT_LT(strlen(small), sizeof(small));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
