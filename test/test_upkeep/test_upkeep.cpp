// Upkeep (src/helpers/UpkeepLogic.h): the battery cut-off, the radio watchdog, the spread of
// the node's own flood advert, the per-sender advert limit and the /upkeep file.
#include <gtest/gtest.h>
#include <string.h>

#include "helpers/UpkeepLogic.h"

static bool feed(UpkeepCutoff* c, uint16_t mv, int times, bool enabled = true) {
  bool changed = false;
  for (int i = 0; i < times; i++) changed = upkeepCutoffReading(c, enabled, mv, 3400, 3700);
  return changed;
}

TEST(UpkeepCutoff, ThreeLowReadingsStopAndThreeHighOnesResume) {
  UpkeepCutoff c = {};
  EXPECT_FALSE(feed(&c, 3399, 2));
  EXPECT_FALSE(c.cut);
  EXPECT_TRUE(feed(&c, 3399, 1));
  EXPECT_TRUE(c.cut);
  EXPECT_FALSE(feed(&c, 3699, 5));      // between the two: stays stopped
  EXPECT_TRUE(c.cut);
  EXPECT_FALSE(feed(&c, 3700, 2));
  EXPECT_TRUE(feed(&c, 3700, 1));
  EXPECT_FALSE(c.cut);
}

TEST(UpkeepCutoff, TheThresholdItselfDoesNotStop) {
  UpkeepCutoff c = {};
  feed(&c, 3400, 10);
  EXPECT_FALSE(c.cut);
}

TEST(UpkeepCutoff, OneSagUnderATransmitIsNotEnough) {
  UpkeepCutoff c = {};
  feed(&c, 3300, 2);
  feed(&c, 3900, 1);
  feed(&c, 3300, 2);
  EXPECT_FALSE(c.cut);
}

TEST(UpkeepCutoff, NoReadingOrSwitchedOffForwards) {
  UpkeepCutoff c = {};
  feed(&c, 0, 10);
  EXPECT_FALSE(c.cut);
  feed(&c, 3000, 3);
  ASSERT_TRUE(c.cut);
  EXPECT_TRUE(feed(&c, 3000, 1, false));
  EXPECT_FALSE(c.cut);
  feed(&c, 3000, 3);
  ASSERT_TRUE(c.cut);
  EXPECT_TRUE(feed(&c, 0, 1));
  EXPECT_FALSE(c.cut);
}

// ---- watchdog ----

static const uint32_t MIN = 60000UL;

TEST(UpkeepWatch, TheFloorUntilThereIsEvidence) {
  UpkeepWatch w;
  upkeepWatchStart(&w, 1000, 5);
  EXPECT_EQ(30 * MIN, upkeepWatchLimit(&w, 30));
  EXPECT_EQ(UPKEEP_WATCH_NONE, upkeepWatchStep(&w, 1000 + 30 * MIN, 5, 30));
  EXPECT_EQ(UPKEEP_WATCH_RESET, upkeepWatchStep(&w, 1001 + 30 * MIN, 5, 30));
  EXPECT_EQ(1, w.resets);
  // Once per silence, and no restart in the first day.
  EXPECT_EQ(UPKEEP_WATCH_NONE, upkeepWatchStep(&w, 1000 + 120 * MIN, 5, 30));
}

TEST(UpkeepWatch, AQuietNightRaisesTheLimit) {
  UpkeepWatch w;
  uint32_t t = 0;
  upkeepWatchStart(&w, t, 0);
  uint32_t n = 0;
  // A day with a packet every 5 minutes and one quiet stretch of 2 hours.
  for (int i = 0; i < 100; i++) upkeepWatchStep(&w, t += 5 * MIN, ++n, 30);
  EXPECT_EQ(UPKEEP_WATCH_NONE, upkeepWatchStep(&w, t += 120 * MIN, ++n, 30));
  EXPECT_EQ(360 * MIN, upkeepWatchLimit(&w, 30));
  // The next night is 5 hours quiet: no reset.
  EXPECT_EQ(UPKEEP_WATCH_NONE, upkeepWatchStep(&w, t + 300 * MIN, n, 30));
  EXPECT_EQ(UPKEEP_WATCH_RESET, upkeepWatchStep(&w, t + 361 * MIN, n, 30));
}

TEST(UpkeepWatch, TheLimitRemembersYesterdayAndForgetsTheDayBefore) {
  UpkeepWatch w;
  uint32_t t = 0, n = 0;
  upkeepWatchStart(&w, t, n);
  upkeepWatchStep(&w, t += 100 * MIN, ++n, 30);        // 100 min quiet on day one
  while (w.days < 1) upkeepWatchStep(&w, t += 10 * MIN, ++n, 30);
  EXPECT_EQ(300 * MIN, upkeepWatchLimit(&w, 30));
  while (w.days < 2) upkeepWatchStep(&w, t += 10 * MIN, ++n, 30);
  EXPECT_EQ(30 * MIN, upkeepWatchLimit(&w, 30));         // 3 x 10 min = the floor
}

TEST(UpkeepWatch, AStretchEndedAfterAResetIsAFaultNotTheMesh) {
  UpkeepWatch w;
  uint32_t t = 0, n = 0;
  upkeepWatchStart(&w, t, n);
  upkeepWatchStep(&w, t += 10 * MIN, ++n, 30);
  EXPECT_EQ(UPKEEP_WATCH_RESET, upkeepWatchStep(&w, t += 31 * MIN, n, 30));
  upkeepWatchStep(&w, t += 200 * MIN, ++n, 30);           // heard again after the reset
  EXPECT_EQ(10 * MIN, w.gap_day);
  EXPECT_EQ(0, w.stage);
}

TEST(UpkeepWatch, RestartOnlyAfterADayOfEvidenceAndTwiceTheLimit) {
  UpkeepWatch w;
  uint32_t t = 0, n = 0;
  upkeepWatchStart(&w, t, n);
  while (w.days < 1) upkeepWatchStep(&w, t += 10 * MIN, ++n, 30);
  const uint32_t heard = t;
  EXPECT_EQ(UPKEEP_WATCH_RESET, upkeepWatchStep(&w, heard + 31 * MIN, n, 30));
  EXPECT_EQ(UPKEEP_WATCH_NONE, upkeepWatchStep(&w, heard + 60 * MIN, n, 30));
  EXPECT_EQ(UPKEEP_WATCH_RESTART, upkeepWatchStep(&w, heard + 62 * MIN, n, 30));
  EXPECT_EQ(UPKEEP_WATCH_NONE, upkeepWatchStep(&w, heard + 200 * MIN, n, 30));
}

TEST(UpkeepWatch, OffKeepsTheEvidence) {
  UpkeepWatch w;
  uint32_t t = 0, n = 0;
  upkeepWatchStart(&w, t, n);
  upkeepWatchStep(&w, t += 50 * MIN, ++n, 0);
  EXPECT_EQ(UPKEEP_WATCH_NONE, upkeepWatchStep(&w, t += 1000 * MIN, n, 0));
  EXPECT_EQ(50 * MIN, w.gap_day);
}

TEST(UpkeepWatch, MillisWrapIsJustTime) {
  UpkeepWatch w;
  uint32_t t = 0xFFFFFFFFu - 5 * MIN, n = 0;
  upkeepWatchStart(&w, t, n);
  EXPECT_EQ(UPKEEP_WATCH_NONE, upkeepWatchStep(&w, t += 20 * MIN, n, 30));
  EXPECT_EQ(UPKEEP_WATCH_RESET, upkeepWatchStep(&w, t += 11 * MIN, n, 30));
}

TEST(UpkeepWatch, TheLimitIsAtMostADay) {
  UpkeepWatch w;
  upkeepWatchStart(&w, 0, 0);
  w.gap_day = 20 * 60 * MIN;
  EXPECT_EQ(UPKEEP_WATCH_CAP_MS, upkeepWatchLimit(&w, 30));
  EXPECT_EQ(UPKEEP_WATCH_CAP_MS, upkeepWatchLimit(&w, 1440));
}

// ---- advert.spread ----

TEST(UpkeepSpread, BelowTheSpreadAndAtMostAQuarterOfTheInterval) {
  EXPECT_EQ(0u, upkeepSpreadMs(0, 47, 12345));
  EXPECT_EQ(12345u, upkeepSpreadMs(60, 47, 12345));
  EXPECT_EQ(3600000u - 1, upkeepSpreadMs(60, 47, 3600000u - 1));
  EXPECT_EQ(0u, upkeepSpreadMs(60, 47, 3600000u));
  EXPECT_EQ(900000u - 1, upkeepSpreadMs(720, 1, 0xFFFFFFFFu - (0xFFFFFFFFu % 900000u) - 1));
  EXPECT_EQ(0u, upkeepSpreadMs(60, 0, 777));
}

// ---- advert.limit ----

static void keyOf(uint8_t* key, uint8_t n) {
  memset(key, 0, 32);
  key[0] = n;
  key[3] = 0x5A;
}

TEST(UpkeepAdverts, OverTheLimitInTwelveHoursIsDropped) {
  UpkeepAdverts t = {};
  uint8_t a[32], b[32];
  keyOf(a, 1);
  keyOf(b, 2);
  EXPECT_TRUE(upkeepAdvertAllowed(&t, a, 100, 2));
  EXPECT_TRUE(upkeepAdvertAllowed(&t, a, 200, 2));
  EXPECT_FALSE(upkeepAdvertAllowed(&t, a, 300, 2));
  EXPECT_TRUE(upkeepAdvertAllowed(&t, b, 300, 2));   // another sender is its own count
  EXPECT_FALSE(upkeepAdvertAllowed(&t, a, 100 + UPKEEP_ADVERT_PERIOD_S - 1, 2));
  EXPECT_TRUE(upkeepAdvertAllowed(&t, a, 100 + UPKEEP_ADVERT_PERIOD_S, 2));
  EXPECT_EQ(2u, t.dropped);
}

TEST(UpkeepAdverts, OffForwardsEverything) {
  UpkeepAdverts t = {};
  uint8_t a[32];
  keyOf(a, 1);
  for (int i = 0; i < 100; i++) EXPECT_TRUE(upkeepAdvertAllowed(&t, a, i, 0));
  EXPECT_EQ(0u, t.dropped);
}

TEST(UpkeepAdverts, AFullTableForgetsTheOldestPeriod) {
  UpkeepAdverts t = {};
  uint8_t k[32];
  for (int i = 0; i < UPKEEP_ADVERT_SENDERS; i++) {
    keyOf(k, (uint8_t)i);
    upkeepAdvertAllowed(&t, k, 10 + i, 1);
  }
  keyOf(k, 1);
  EXPECT_FALSE(upkeepAdvertAllowed(&t, k, 50, 1));
  keyOf(k, 200);
  EXPECT_TRUE(upkeepAdvertAllowed(&t, k, 60, 1));    // takes sender 0's place
  keyOf(k, 0);
  EXPECT_TRUE(upkeepAdvertAllowed(&t, k, 70, 1));    // forgotten, so counted afresh
  keyOf(k, 2);
  EXPECT_FALSE(upkeepAdvertAllowed(&t, k, 80, 1));   // ... which pushed out sender 1, not 2
  keyOf(k, 1);
  EXPECT_TRUE(upkeepAdvertAllowed(&t, k, 90, 1));
}

// ---- the advert's timestamp ----

static const uint32_t NRF_START = 1715731200UL;    // 15 May 2024, where an nRF52 starts
static const uint32_t REAL = 1795000000UL;         // 2026-11-18

TEST(UpkeepAdvertStamp, ASetClockIsSentAsItIs) {
  EXPECT_EQ(REAL, upkeepAdvertStamp(REAL, 0, 0));
  EXPECT_EQ(REAL, upkeepAdvertStamp(REAL, REAL - 100, REAL - 50));
}

TEST(UpkeepAdvertStamp, AfterAPowerCutTheAdvertStaysAboveWhatWasSent) {
  // Every advert before the cut was at most an hour past the stamp on flash.
  const uint32_t saved = REAL;
  const uint32_t first = upkeepAdvertStamp(NRF_START + 20, saved, 0);
  EXPECT_EQ(saved + UPKEEP_STAMP_SAVE_SECS + 1, first);
  EXPECT_EQ(first + 1, upkeepAdvertStamp(NRF_START + 140, saved, first));
  // ... and once the clock is set it is the clock again.
  EXPECT_EQ(REAL + 7200, upkeepAdvertStamp(REAL + 7200, saved, first + 1));
}

TEST(UpkeepAdvertStamp, NeverAtOrBelowThePreviousOneSinceBoot) {
  EXPECT_EQ(REAL + 1, upkeepAdvertStamp(REAL, 0, REAL));
  EXPECT_EQ(REAL + 501, upkeepAdvertStamp(REAL - 3600, 0, REAL + 500));   // a clock stepped back
  EXPECT_EQ(NRF_START + 5, upkeepAdvertStamp(NRF_START + 5, 0, 0));      // nothing known: as it is
}

TEST(UpkeepAdvertStamp, FlashIsWrittenAtMostHourlyAndOnlyFromASetClock) {
  EXPECT_TRUE(upkeepAdvertStampSave(REAL, 0));
  EXPECT_FALSE(upkeepAdvertStampSave(REAL + UPKEEP_STAMP_SAVE_SECS, REAL));
  EXPECT_TRUE(upkeepAdvertStampSave(REAL + UPKEEP_STAMP_SAVE_SECS + 1, REAL));
  EXPECT_FALSE(upkeepAdvertStampSave(NRF_START + 100, 0));
  EXPECT_FALSE(upkeepAdvertStampSave(UPKEEP_CLOCK_FLOOR - 1, 0));
}

// ---- the file ----

TEST(UpkeepConfig, RoundTripAndDefaults) {
  UpkeepConfig c;
  upkeepConfigDefaults(&c);
  EXPECT_TRUE(c.cutoff);
  EXPECT_EQ(3400, c.stop_mv);
  EXPECT_EQ(3700, c.resume_mv);
  EXPECT_EQ(0, c.advert_limit);
  c.cutoff = false;
  c.stop_mv = 2900;
  c.resume_mv = 3350;
  c.watchdog_min = 0;
  c.spread_min = 720;
  c.advert_limit = 3;
  uint8_t buf[UPKEEP_CONFIG_BYTES];
  ASSERT_EQ((size_t)UPKEEP_CONFIG_BYTES, upkeepConfigEncode(&c, buf, sizeof(buf)));
  UpkeepConfig d;
  upkeepConfigDefaults(&d);
  ASSERT_TRUE(upkeepConfigDecode(buf, sizeof(buf), &d));
  EXPECT_FALSE(d.cutoff);
  EXPECT_EQ(2900, d.stop_mv);
  EXPECT_EQ(3350, d.resume_mv);
  EXPECT_EQ(0, d.watchdog_min);
  EXPECT_EQ(720, d.spread_min);
  EXPECT_EQ(3, d.advert_limit);
}

TEST(UpkeepConfig, ShortUnknownOrOutOfRangeKeepsTheDefaults) {
  UpkeepConfig c;
  upkeepConfigDefaults(&c);
  uint8_t buf[UPKEEP_CONFIG_BYTES];
  upkeepConfigEncode(&c, buf, sizeof(buf));
  UpkeepConfig d;
  upkeepConfigDefaults(&d);
  EXPECT_FALSE(upkeepConfigDecode(buf, sizeof(buf) - 1, &d));
  EXPECT_FALSE(upkeepConfigDecode(NULL, sizeof(buf), &d));
  buf[0] = UPKEEP_CONFIG_VERSION + 1;
  EXPECT_FALSE(upkeepConfigDecode(buf, sizeof(buf), &d));
  buf[0] = UPKEEP_CONFIG_VERSION;
  buf[2] = 0xFF; buf[3] = 0xFF;                       // stop above resume
  buf[6] = 0xFF; buf[7] = 0xFF;                       // watchdog out of range
  buf[8] = 0xFF; buf[9] = 0xFF;                       // spread out of range
  ASSERT_TRUE(upkeepConfigDecode(buf, sizeof(buf), &d));
  EXPECT_EQ(3400, d.stop_mv);
  EXPECT_EQ(3700, d.resume_mv);
  EXPECT_EQ(UPKEEP_WATCH_MIN_DEF, d.watchdog_min);
  EXPECT_EQ(UPKEEP_SPREAD_DEF, d.spread_min);
  EXPECT_EQ(0u, upkeepConfigEncode(&c, buf, sizeof(buf) - 1));
}

TEST(UpkeepConfig, VersionOneReadsWithTheMeshClockOn) {
  UpkeepConfig c;
  upkeepConfigDefaults(&c);
  c.clock_mesh = false;
  c.advert_limit = 4;
  uint8_t buf[UPKEEP_CONFIG_BYTES];
  upkeepConfigEncode(&c, buf, sizeof(buf));
  EXPECT_EQ(0, buf[11]);
  UpkeepConfig d;
  upkeepConfigDefaults(&d);
  ASSERT_TRUE(upkeepConfigDecode(buf, sizeof(buf), &d));
  EXPECT_FALSE(d.clock_mesh);
  buf[0] = 1;                                       // a lou-21 file before the mesh clock
  upkeepConfigDefaults(&d);
  ASSERT_TRUE(upkeepConfigDecode(buf, UPKEEP_CONFIG_V1_BYTES, &d));
  EXPECT_TRUE(d.clock_mesh);
  EXPECT_EQ(4, d.advert_limit);
  buf[0] = 2;
  EXPECT_FALSE(upkeepConfigDecode(buf, UPKEEP_CONFIG_V1_BYTES, &d));
  EXPECT_TRUE(upkeepConfigDecode(buf, UPKEEP_CONFIG_V2_BYTES, &d));
  EXPECT_EQ(0, d.retx_dups);                        // a version 2 file: retransmits as upstream
  EXPECT_EQ(UPKEEP_RETX_WINDOW_DEF, d.retx_window);
  buf[0] = 3;
  EXPECT_FALSE(upkeepConfigDecode(buf, UPKEEP_CONFIG_V2_BYTES, &d));
}

TEST(UpkeepConfig, TheRetransmitSettingsRoundTripAndKeepTheirRanges) {
  UpkeepConfig c;
  upkeepConfigDefaults(&c);
  EXPECT_EQ(0, c.retx_dups);
  EXPECT_EQ(0, c.retx_stretch);
  c.retx_dups = 3;
  c.retx_stretch = 20;
  c.retx_window = 120;
  uint8_t buf[UPKEEP_CONFIG_BYTES];
  upkeepConfigEncode(&c, buf, sizeof(buf));
  UpkeepConfig d;
  upkeepConfigDefaults(&d);
  ASSERT_TRUE(upkeepConfigDecode(buf, sizeof(buf), &d));
  EXPECT_EQ(3, d.retx_dups);
  EXPECT_EQ(20, d.retx_stretch);
  EXPECT_EQ(120, d.retx_window);
  buf[12] = 99; buf[13] = 200; buf[14] = 1; buf[15] = 0;
  upkeepConfigDefaults(&d);
  ASSERT_TRUE(upkeepConfigDecode(buf, sizeof(buf), &d));
  EXPECT_EQ(0, d.retx_dups);
  EXPECT_EQ(0, d.retx_stretch);
  EXPECT_EQ(UPKEEP_RETX_WINDOW_DEF, d.retx_window);
}

// ---- retransmits ----

TEST(UpkeepLoad, TheBusyShareOfTheLastWindowAndThisOne) {
  UpkeepLoad l = {};
  const uint32_t W = 60000;
  l.start_ms = 1000;
  upkeepLoadAdd(&l, 2000, W, 6000);
  EXPECT_EQ(6000u * 1000 / (W + 1000), upkeepLoadPermille(&l, 2000, W));
  upkeepLoadAdd(&l, 61500, W, 3000);                // a new window: the first is the last full one
  EXPECT_EQ(6000u, l.prev_busy_ms);
  EXPECT_EQ(3000u, l.busy_ms);
  EXPECT_EQ(9000u * 1000 / (W + 500), upkeepLoadPermille(&l, 61500, W));
  EXPECT_EQ(0u, upkeepLoadPermille(&l, 61500 + 3 * W, W));   // quiet for two windows: nothing
}

TEST(UpkeepLoad, NeverMoreThanAllOfIt) {
  UpkeepLoad l = {};
  upkeepLoadAdd(&l, 10, 10000, 50000);
  EXPECT_EQ(1000u, upkeepLoadPermille(&l, 10, 10000));
}

TEST(UpkeepStretch, OffOrIdleIsUpstreamsDelay) {
  EXPECT_EQ(800u, upkeepStretchDelay(800, 0, 900));
  EXPECT_EQ(800u, upkeepStretchDelay(800, 20, 0));
  EXPECT_EQ(1600u, upkeepStretchDelay(800, 20, 500));   // twice the busy half: 2.0 x 0.5 = +100 %
  EXPECT_EQ(800u + 80u, upkeepStretchDelay(800, 10, 100));
}

TEST(UpkeepPending, DroppedAtTheNthCopyAndOffWithZero) {
  UpkeepPending p = {};
  const uint8_t a[4] = { 1, 2, 3, 4 }, b[4] = { 9, 9, 9, 9 };
  EXPECT_FALSE(upkeepPendingCopy(&p, a, 0));
  EXPECT_FALSE(upkeepPendingCopy(&p, a, 2));
  EXPECT_FALSE(upkeepPendingCopy(&p, b, 2));
  EXPECT_TRUE(upkeepPendingCopy(&p, a, 2));
  EXPECT_EQ(1u, p.dropped);
  EXPECT_TRUE(upkeepPendingCopy(&p, b, 1));
}

TEST(UpkeepConfig, Thresholds) {
  EXPECT_TRUE(upkeepThresholdsOk(3400, 3700));
  EXPECT_TRUE(upkeepThresholdsOk(2900, 3350));       // LiFePO4
  EXPECT_FALSE(upkeepThresholdsOk(3700, 3700));
  EXPECT_FALSE(upkeepThresholdsOk(3700, 3400));
  EXPECT_FALSE(upkeepThresholdsOk(999, 3400));
  EXPECT_FALSE(upkeepThresholdsOk(3400, 20001));
}

TEST(UpkeepParse, WholeNumbersInRangeOnly) {
  uint32_t v = 0;
  EXPECT_TRUE(upkeepParseNumber("3400", 1000, 20000, &v));
  EXPECT_EQ(3400u, v);
  EXPECT_FALSE(upkeepParseNumber("", 0, 10, &v));
  EXPECT_FALSE(upkeepParseNumber(NULL, 0, 10, &v));
  EXPECT_FALSE(upkeepParseNumber(" 5", 0, 10, &v));
  EXPECT_FALSE(upkeepParseNumber("-5", 0, 10, &v));
  EXPECT_FALSE(upkeepParseNumber("5x", 0, 10, &v));
  EXPECT_FALSE(upkeepParseNumber("11", 0, 10, &v));
  EXPECT_FALSE(upkeepParseNumber("99999999999999999999", 0, 10, &v));
  EXPECT_TRUE(upkeepParseNumber("0", 0, 10, &v));
  EXPECT_EQ(0u, v);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}

TEST(UpkeepStack, AnswersUsedAndFree) {
  char out[96];
  upkeepStackAnswer(out, sizeof(out), 1232, 4096);
  EXPECT_STREQ("> loop: 2864 of 4096 B used at most, 1232 B never touched (69 %)", out);
}

TEST(UpkeepStack, AFullStackReadsAllUsed) {
  char out[96];
  upkeepStackAnswer(out, sizeof(out), 0, 4096);
  EXPECT_STREQ("> loop: 4096 of 4096 B used at most, 0 B never touched (100 %)", out);
  upkeepStackAnswer(out, sizeof(out), 5000, 4096);   // a mark past the size reads as untouched
  EXPECT_STREQ("> loop: 0 of 4096 B used at most, 4096 B never touched (0 %)", out);
}

TEST(UpkeepStack, NoLoopTask) {
  char out[96];
  upkeepStackAnswer(out, sizeof(out), 0, 0);
  EXPECT_STREQ("Err - no loop task on this board", out);
}
