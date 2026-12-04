#include <gtest/gtest.h>
#include <string.h>
#include <vector>
#include "helpers/AutoScope.h"
#include "helpers/AdvertDataHelpers.h"
#include "helpers/AdvertDataHelpers.cpp"   // built into this test, as upstream's suites do
#include "../../examples/simple_repeater/RateLimiter.h"

static RegionEntry region(uint16_t id, const char* name, uint8_t flags = 0) {
  RegionEntry r;
  memset(&r, 0, sizeof(r));
  r.id = id;
  r.flags = flags;
  strncpy(r.name, name, sizeof(r.name) - 1);
  return r;
}

// ---- declaration -------------------------------------------------------------------------------

TEST(AutoScopeDeclaration, FloodAllowedRegionIsAccepted) {
  auto se = region(3, "se");
  EXPECT_EQ(AUTOSCOPE_OK, AutoScope::validateDeclaration(&se, "se"));
}

TEST(AutoScopeDeclaration, HashtagNameIsAccepted) {
  auto se = region(3, "#se");
  EXPECT_EQ(AUTOSCOPE_OK, AutoScope::validateDeclaration(&se, "#se"));
}

TEST(AutoScopeDeclaration, UnknownRegionIsRefused) {
  EXPECT_EQ(AUTOSCOPE_UNKNOWN, AutoScope::validateDeclaration(NULL, "se"));
}

TEST(AutoScopeDeclaration, FloodDeniedRegionIsRefused) {
  auto se = region(3, "se", REGION_DENY_FLOOD);
  EXPECT_EQ(AUTOSCOPE_NOT_FLOOD_ALLOWED, AutoScope::validateDeclaration(&se, "se"));
}

TEST(AutoScopeDeclaration, PrivateRegionIsRefused) {
  auto p = region(4, "$club");
  EXPECT_EQ(AUTOSCOPE_PRIVATE, AutoScope::validateDeclaration(&p, "$club"));
}

TEST(AutoScopeDeclaration, WildcardIsRefused) {
  auto w = region(0, "*");
  EXPECT_EQ(AUTOSCOPE_WILDCARD, AutoScope::validateDeclaration(&w, "*"));
}

TEST(AutoScopeDeclaration, NameOverThirtyIsRefused) {
  const char* n31 = "abcdefghijklmnopqrstuvwxyz01234";
  ASSERT_EQ(31u, strlen(n31));
  EXPECT_EQ(AUTOSCOPE_TOO_LONG, AutoScope::validateDeclaration(NULL, n31));
  auto r30 = region(5, "abcdefghijklmnopqrstuvwxyz0123");
  EXPECT_EQ(AUTOSCOPE_OK, AutoScope::validateDeclaration(&r30, r30.name));
}

TEST(AutoScopeDeclaration, CheckIsAnOrdinaryRegionName) {
  RegionEntry c = region(9, "check");
  EXPECT_EQ(AUTOSCOPE_OK, AutoScope::validateDeclaration(&c, "check"));
  EXPECT_STRNE("check", AUTOSCOPE_CHECK_WORD);
}

TEST(AutoScopeDeclaration, CheckWordCanNeverBeARegionName) {
  const char* w = AUTOSCOPE_CHECK_WORD;
  bool all_name_chars = true;
  for (const char* p = w; *p; p++) all_name_chars = all_name_chars && region_is_name_char((uint8_t)*p);
  EXPECT_FALSE(all_name_chars);
}

TEST(AutoScopeDeclaration, EffectiveOnlyWhileValid) {
  auto se = region(3, "se");
  EXPECT_EQ(&se, AutoScope::effective(&se));
  se.flags |= REGION_DENY_FLOOD;   // region denyf se, or a region load that denies it
  EXPECT_EQ(NULL, AutoScope::effective(&se));
  EXPECT_EQ(NULL, AutoScope::effective(NULL));   // removed, or dropped by a region load
  auto p = region(4, "$club");
  EXPECT_EQ(NULL, AutoScope::effective(&p));
  auto w = region(0, "*");
  EXPECT_EQ(NULL, AutoScope::effective(&w));
}

// ---- the advert's name room (the warning in 'region client-default') -----------------------

TEST(AutoScopeAdvert, FingerprintCostsTwoNameBytes) {
  EXPECT_EQ(23, AutoScope::advertNameRoom(true, false));
  EXPECT_EQ(21, AutoScope::advertNameRoom(true, true));
  EXPECT_EQ(31, AutoScope::advertNameRoom(false, false));
  EXPECT_EQ(29, AutoScope::advertNameRoom(false, true));
}

// ---- the fingerprint in ADV_FEAT2 --------------------------------------------------------------

// sha256("#se")[0:16]; the host SHA256 is a mock, so the key is given rather than hashed
static const uint8_t KEY_SE[16] = { 0xb3, 0x05, 0x0a, 0x70, 0x04, 0x94, 0x59, 0xf8,
                                    0xc9, 0xa0, 0xbe, 0xd7, 0xf0, 0xdc, 0x0f, 0x1a };

TEST(AutoScopeAdvert, FingerprintIsTheKeysFirstTwoBytes) {
  EXPECT_EQ(0x05b3, AutoScope::fingerprint(KEY_SE));
}

TEST(AutoScopeAdvert, ZeroFingerprintIsSentAsOne) {
  uint8_t key[16] = { 0 };
  key[2] = 0x55;
  EXPECT_EQ(1, AutoScope::fingerprint(key));
  key[0] = 1;
  EXPECT_EQ(1, AutoScope::fingerprint(key));
  key[0] = 0; key[1] = 1;
  EXPECT_EQ(0x0100, AutoScope::fingerprint(key));
}

TEST(AutoScopeAdvert, ParserKeepsTheNameWholeAndReadsTheFingerprint) {
  const char* name = "SE-JKG-Hovslatt";
  uint16_t fp = AutoScope::fingerprint(KEY_SE);
  AdvertDataBuilder builder(ADV_TYPE_REPEATER, name, 57.78, 14.16);
  builder.setFeat2(fp);
  uint8_t app_data[MAX_ADVERT_DATA_SIZE];
  uint8_t len = builder.encodeTo(app_data);
  ASSERT_EQ(1 + 8 + 2 + strlen(name), len);
  EXPECT_TRUE(app_data[0] & ADV_FEAT2_MASK);

  AdvertDataParser parser(app_data, len);
  ASSERT_TRUE(parser.isValid());
  EXPECT_STREQ(name, parser.getName());
  EXPECT_EQ(fp, parser.getFeat2());
  EXPECT_EQ(ADV_TYPE_REPEATER, parser.getType());
  EXPECT_TRUE(parser.hasLatLon());
}

TEST(AutoScopeAdvert, NoDeclarationSendsNoField) {
  AdvertDataBuilder builder(ADV_TYPE_REPEATER, "rpt");
  builder.setFeat2(0);
  uint8_t app_data[MAX_ADVERT_DATA_SIZE];
  uint8_t len = builder.encodeTo(app_data);
  EXPECT_EQ(4, len);
  EXPECT_FALSE(app_data[0] & ADV_FEAT2_MASK);
}

TEST(AutoScopeAdvert, LongNameIsCutToTheRoomLeft) {
  const char* name = "SE-JKG-Lekeryd-Repeater-XYZ";   // 27 bytes
  AdvertDataBuilder builder(ADV_TYPE_REPEATER, name, 57.78, 14.16);
  builder.setFeat2(0x05b3);
  uint8_t app_data[MAX_ADVERT_DATA_SIZE];
  uint8_t len = builder.encodeTo(app_data);
  EXPECT_EQ(MAX_ADVERT_DATA_SIZE, len);
  AdvertDataParser parser(app_data, len);
  EXPECT_EQ((size_t) AutoScope::advertNameRoom(true, true), strlen(parser.getName()));
  EXPECT_EQ(0, strncmp(name, parser.getName(), 21));
}

// ---- the exchange: request and reply frames --------------------------------------------------

static const uint8_t PREFIX[4] = { 0xA1, 0xB2, 0xC3, 0xD4 };

TEST(AutoScopeWire, RequestLayout) {
  uint8_t buf[16];
  ASSERT_EQ(5, AutoScope::buildRequest(0x04030201, buf, sizeof(buf)));
  const uint8_t expect[] = { 0xC0, 0x01, 0x02, 0x03, 0x04 };
  EXPECT_EQ(0, memcmp(expect, buf, sizeof(expect)));
  EXPECT_EQ(0, AutoScope::buildRequest(1, buf, 4));
  uint32_t tag = 0;
  ASSERT_TRUE(AutoScope::parseRequest(buf, 5, &tag));
  EXPECT_EQ(0x04030201u, tag);
}

TEST(AutoScopeWire, ReplyLayout) {
  uint8_t buf[AUTOSCOPE_RESP_MAX];
  int len = AutoScope::buildReply(0x04030201, PREFIX, 0x05b3, "#se", buf, sizeof(buf));
  const uint8_t expect[] = { 0xD0, 0x01, 0x02, 0x03, 0x04, 0xA1, 0xB2, 0xC3, 0xD4, 0xb3, 0x05, 2, 's', 'e' };
  ASSERT_EQ((int) sizeof(expect), len);
  EXPECT_EQ(0, memcmp(expect, buf, sizeof(expect)));

  AutoScopeReply r;
  ASSERT_TRUE(AutoScope::parseReply(buf, len, r));
  EXPECT_EQ(0x04030201u, r.tag);
  EXPECT_EQ(0, memcmp(PREFIX, r.key_prefix, 4));
  EXPECT_EQ(0x05b3, r.fp);
  EXPECT_STREQ("se", r.name);
}

TEST(AutoScopeWire, ReplyCarriesThirtyCharacters) {
  uint8_t buf[AUTOSCOPE_RESP_MAX];
  const char* n30 = "abcdefghijklmnopqrstuvwxyz0123";
  ASSERT_EQ(AUTOSCOPE_RESP_MAX, AutoScope::buildReply(7, PREFIX, 9, n30, buf, sizeof(buf)));
  AutoScopeReply r;
  ASSERT_TRUE(AutoScope::parseReply(buf, AUTOSCOPE_RESP_MAX, r));
  EXPECT_STREQ(n30, r.name);
  EXPECT_EQ(0, AutoScope::buildReply(7, PREFIX, 9, n30, buf, AUTOSCOPE_RESP_MAX - 1));   // no room
}

TEST(AutoScopeWire, BuildReplyRefusesBadNames) {
  uint8_t buf[64];
  EXPECT_EQ(0, AutoScope::buildReply(1, PREFIX, 1, NULL, buf, sizeof(buf)));
  EXPECT_EQ(0, AutoScope::buildReply(1, PREFIX, 1, "", buf, sizeof(buf)));
  EXPECT_EQ(0, AutoScope::buildReply(1, PREFIX, 1, "*", buf, sizeof(buf)));
  EXPECT_EQ(0, AutoScope::buildReply(1, PREFIX, 1, "$club", buf, sizeof(buf)));
  EXPECT_EQ(0, AutoScope::buildReply(1, PREFIX, 1, "a,b", buf, sizeof(buf)));
  EXPECT_EQ(0, AutoScope::buildReply(1, PREFIX, 1, "abcdefghijklmnopqrstuvwxyz01234", buf, sizeof(buf)));
}

TEST(AutoScopeWire, ReplyCutShortIsRefusedAtEveryLength) {
  // the buffer goes on with valid name bytes, so only the length check can refuse
  uint8_t buf[AUTOSCOPE_RESP_MAX];
  int len = AutoScope::buildReply(1, PREFIX, 1, "se-jkp", buf, sizeof(buf));
  AutoScopeReply r;
  for (int n = 0; n < len; n++) {
    EXPECT_FALSE(AutoScope::parseReply(buf, n, r)) << "len " << n;
  }
  EXPECT_TRUE(AutoScope::parseReply(buf, len, r));
}

// ---- the repeater's decision to answer -------------------------------------------------------

TEST(AutoScopeAnswer, FourPerTwoMinutes) {
  auto se = region(3, "se");
  RateLimiter lim(4, 120);
  for (int i = 0; i < 4; i++) EXPECT_TRUE(AutoScope::shouldAnswer(&se, false, lim, 1000 + i));
  EXPECT_FALSE(AutoScope::shouldAnswer(&se, false, lim, 1010));
  EXPECT_FALSE(AutoScope::shouldAnswer(&se, false, lim, 1119));
  EXPECT_TRUE(AutoScope::shouldAnswer(&se, false, lim, 1120));   // a new window
}

TEST(AutoScopeAnswer, SilentWithoutDeclaration) {
  RateLimiter lim(4, 120);
  EXPECT_FALSE(AutoScope::shouldAnswer(NULL, false, lim, 1000));
}

TEST(AutoScopeAnswer, SilentWithForwardingOff) {
  auto se = region(3, "se");
  RateLimiter lim(4, 120);
  EXPECT_FALSE(AutoScope::shouldAnswer(&se, true, lim, 1000));
}

TEST(AutoScopeAnswer, SilenceSpendsNoLimiterSlot) {
  auto se = region(3, "se");
  RateLimiter lim(4, 120);
  for (int i = 0; i < 10; i++) {
    AutoScope::shouldAnswer(NULL, false, lim, 1000);
    AutoScope::shouldAnswer(&se, true, lim, 1000);
  }
  for (int i = 0; i < 4; i++) EXPECT_TRUE(AutoScope::shouldAnswer(&se, false, lim, 1001)) << i;
}

// ---- the table of replies heard -------------------------------------------------------------

static AutoScopeReply reply(uint8_t who, const char* name, uint16_t fp) {
  AutoScopeReply r;
  memset(&r, 0, sizeof(r));
  r.tag = 0x1234;
  r.key_prefix[0] = who; r.key_prefix[1] = 0x10; r.key_prefix[2] = 0x20; r.key_prefix[3] = 0x30;
  r.fp = fp;
  strcpy(r.name, name);
  return r;
}

TEST(AutoScopeTableTest, OneEntryPerRepeater) {
  AutoScopeTable t;
  t.put(reply(1, "se", 0x05b3), 20, 100);
  t.put(reply(1, "se", 0x05b3), 24, 110);
  t.put(reply(2, "se", 0x05b3), -8, 120);
  ASSERT_EQ(2, t.count());
  auto e = t.find(reply(1, "", 0).key_prefix);
  ASSERT_TRUE(e != NULL);
  EXPECT_EQ(24, e->snr);
  EXPECT_EQ(110u, e->heard_at);
}

TEST(AutoScopeTableTest, NewerReplyReplacesTheDeclaration) {
  AutoScopeTable t;
  t.put(reply(1, "se", 0x05b3), 20, 100);
  t.put(reply(1, "se-jkp", 0x0cbf), 12, 200);
  ASSERT_EQ(1, t.count());
  EXPECT_STREQ("se-jkp", t.get(0).name);
  EXPECT_EQ(0x0cbf, t.get(0).fp);
  EXPECT_EQ(12, t.get(0).snr);
  EXPECT_EQ(200u, t.get(0).heard_at);
}

TEST(AutoScopeTableTest, PrefixMatchUsesAllFourBytes) {
  AutoScopeTable t;
  auto a = reply(1, "se", 1);
  auto b = reply(1, "se", 1);
  b.key_prefix[3] = 0x31;
  t.put(a, 0, 100);
  t.put(b, 0, 100);
  EXPECT_EQ(2, t.count());
}

TEST(AutoScopeTableTest, FullTableDropsTheOldest) {
  AutoScopeTable t;
  for (int i = 0; i < AUTOSCOPE_TABLE_SIZE; i++) t.put(reply(10 + i, "se", 1), 0, 1000 - i);   // 17 heard first
  ASSERT_EQ(AUTOSCOPE_TABLE_SIZE, t.count());
  t.put(reply(99, "dk", 2), 0, 2000);
  EXPECT_EQ(AUTOSCOPE_TABLE_SIZE, t.count());
  EXPECT_TRUE(t.find(reply(99, "", 0).key_prefix) != NULL);
  EXPECT_TRUE(t.find(reply(17, "", 0).key_prefix) == NULL);
  for (int i = 0; i < AUTOSCOPE_TABLE_SIZE - 1; i++) {
    EXPECT_TRUE(t.find(reply(10 + i, "", 0).key_prefix) != NULL) << i;
  }
}

TEST(AutoScopeTableTest, OverheardRepliesAreKept) {
  // a reply to someone else's request (another tag) is as good as one to ours
  uint8_t buf[AUTOSCOPE_RESP_MAX];
  int len = AutoScope::buildReply(0xdeadbeef, PREFIX, 0x05b3, "se", buf, sizeof(buf));
  AutoScopeReply r;
  ASSERT_TRUE(AutoScope::parseReply(buf, len, r));
  AutoScopeTable t;
  t.put(r, 8, 100);
  ASSERT_EQ(1, t.count());
  EXPECT_EQ(0, memcmp(PREFIX, t.get(0).key_prefix, 4));
  EXPECT_STREQ("se", t.get(0).name);
}

// ---- adoption (design.md §4) -------------------------------------------------------------------

TEST(AutoScopeAdopt, NothingHeardKeepsTheLastValue) {
  AutoScopeTable t;
  EXPECT_EQ(NULL, AutoScope::chooseDomain(t, 0x05b3, 1000, 0));
  t.put(reply(1, "dk", 0x1111), 0, 100);   // only a stale reply
  EXPECT_EQ(NULL, AutoScope::chooseDomain(t, 0x05b3, 1000, 600));
}

TEST(AutoScopeAdopt, AgreementIsAdopted) {
  AutoScopeTable t;
  t.put(reply(1, "se", 0x05b3), 0, 100);
  t.put(reply(2, "se", 0x05b3), 0, 100);
  const AutoScopeHeard* e = AutoScope::chooseDomain(t, 0, 100, 0);
  ASSERT_NE((const AutoScopeHeard*) NULL, e);
  EXPECT_STREQ("se", e->name);
}

TEST(AutoScopeAdopt, MajorityOfRepeatersWinsNotSignal) {
  AutoScopeTable t;
  t.put(reply(1, "dk", 0x1111), 40, 100);   // one strong repeater
  t.put(reply(2, "se", 0x05b3), -20, 100);
  t.put(reply(3, "se", 0x05b3), -20, 100);
  EXPECT_EQ(0x05b3, AutoScope::chooseDomain(t, 0x1111, 100, 0)->fp);
}

TEST(AutoScopeAdopt, OneVotePerRepeater) {
  AutoScopeTable t;
  t.put(reply(1, "dk", 0x1111), 0, 100);
  t.put(reply(1, "dk", 0x1111), 0, 101);   // the same repeater again
  t.put(reply(2, "se", 0x05b3), 0, 100);
  t.put(reply(3, "se", 0x05b3), 0, 100);
  EXPECT_EQ(0x05b3, AutoScope::chooseDomain(t, 0, 101, 0)->fp);
}

TEST(AutoScopeAdopt, ATieKeepsTheCurrentValue) {
  AutoScopeTable t;
  t.put(reply(1, "dk", 0x1111), 40, 100);
  t.put(reply(2, "se", 0x05b3), -40, 100);
  EXPECT_EQ(0x05b3, AutoScope::chooseDomain(t, 0x05b3, 100, 0)->fp);
  EXPECT_EQ(0x1111, AutoScope::chooseDomain(t, 0x1111, 100, 0)->fp);
  AutoScopeTable u;   // the current value heard first, the other one louder
  u.put(reply(1, "se", 0x05b3), -40, 100);
  u.put(reply(2, "dk", 0x1111), 40, 100);
  EXPECT_EQ(0x05b3, AutoScope::chooseDomain(u, 0x05b3, 100, 0)->fp);
}

TEST(AutoScopeAdopt, AnotherTieGoesToSignalThenLowerFingerprint) {
  AutoScopeTable t;
  t.put(reply(1, "se", 0x05b3), -8, 100);
  t.put(reply(2, "dk", 0x1111), 12, 100);
  EXPECT_EQ(0x1111, AutoScope::chooseDomain(t, 0x2222, 100, 0)->fp);
  AutoScopeTable u;
  u.put(reply(1, "dk", 0x1111), 4, 100);
  u.put(reply(2, "se", 0x05b3), 4, 100);
  EXPECT_EQ(0x05b3, AutoScope::chooseDomain(u, 0, 100, 0)->fp);
}

TEST(AutoScopeAdopt, StaleRepliesDoNotVote) {
  AutoScopeTable t;
  t.put(reply(1, "dk", 0x1111), 0, 100);   // stale
  t.put(reply(2, "dk", 0x1111), 0, 100);   // stale
  t.put(reply(3, "se", 0x05b3), 0, 900);
  EXPECT_EQ(0x05b3, AutoScope::chooseDomain(t, 0x1111, 1000, 600)->fp);
  EXPECT_EQ(0x1111, AutoScope::chooseDomain(t, 0, 1000, 0)->fp);   // no age limit: all vote
}

TEST(AutoScopeAdopt, LearningOffAdoptsNothing) {
  AutoScopeTable t;
  t.put(reply(1, "se", 0x05b3), 0, 100);
  EXPECT_EQ(NULL, AutoScope::toAdopt(false, t, 0, 100));
  ASSERT_NE((const AutoScopeHeard*) NULL, AutoScope::toAdopt(true, t, 0, 100));
  EXPECT_STREQ("se", AutoScope::toAdopt(true, t, 0, 100)->name);
}

TEST(AutoScopeAdopt, WhatIsHeldIsNotAdoptedAgain) {
  AutoScopeTable t;
  t.put(reply(1, "se", 0x05b3), 0, 100);
  EXPECT_EQ(NULL, AutoScope::toAdopt(true, t, 0x05b3, 100));   // no change, no flash write
  t.put(reply(2, "dk", 0x1111), 0, 100);
  t.put(reply(3, "dk", 0x1111), 0, 100);
  EXPECT_EQ(0x1111, AutoScope::toAdopt(true, t, 0x05b3, 100)->fp);
}

TEST(AutoScopeAdopt, OnlyRepliesOfTheLastHalfHourVote) {
  AutoScopeTable t;
  t.put(reply(1, "dk", 0x1111), 0, 1000);
  EXPECT_NE((const AutoScopeHeard*) NULL, AutoScope::toAdopt(true, t, 0x05b3, 1000 + AUTOSCOPE_VOTE_SECS));
  EXPECT_EQ(NULL, AutoScope::toAdopt(true, t, 0x05b3, 1000 + AUTOSCOPE_VOTE_SECS + 1));   // keep the last value
}

TEST(AutoScopeAdopt, AfterABorderTheNewAreaWinsOnceTheOldVotesAge) {
  AutoScopeTable t;   // five repeaters of the area left behind, two of the new one
  for (int i = 1; i <= 5; i++) t.put(reply(i, "se-jkp", 0x1111), 0, 1000);
  t.put(reply(6, "se-got", 0x2222), 0, 2500);
  t.put(reply(7, "se-got", 0x2222), 0, 2600);
  EXPECT_EQ(NULL, AutoScope::toAdopt(true, t, 0x1111, 2600));   // the old area still outvotes
  EXPECT_EQ(0x2222, AutoScope::toAdopt(true, t, 0x1111, 1000 + AUTOSCOPE_VOTE_SECS + 1)->fp);
}

TEST(AutoScopeAdopt, ABlockedRegionIsNotTakenAgain) {
  AutoScopeTable t;
  t.put(reply(1, "se-jkp", 0x1111), 0, 100);
  EXPECT_EQ(NULL, AutoScope::toAdopt(true, t, 0, 100, 0x1111));
  EXPECT_EQ(0x1111, AutoScope::toAdopt(true, t, 0, 100, 0x2222)->fp);
  EXPECT_EQ(0x1111, AutoScope::toAdopt(true, t, 0, 100, 0)->fp);
}

TEST(AutoScopeLearning, AnUntouchedCompanionLearns) {
  EXPECT_TRUE(AutoScope::learningActive(false, AUTOSCOPE_DEFS_PINNED));   // the upgrade case: no name, byte 0
  EXPECT_FALSE(AutoScope::learningActive(true, AUTOSCOPE_DEFS_PINNED));   // the owner's name is never replaced
  EXPECT_TRUE(AutoScope::learningActive(true, AUTOSCOPE_DEFS_LEARNED));
  EXPECT_TRUE(AutoScope::learningActive(false, AUTOSCOPE_DEFS_LEARNED));
  EXPECT_FALSE(AutoScope::learningActive(false, AUTOSCOPE_DEFS_OFF));     // cleared by the owner
  EXPECT_FALSE(AutoScope::learningActive(true, AUTOSCOPE_DEFS_OFF));
}

TEST(AutoScopeLearning, SilenceDropsAfterThreeHours) {
  EXPECT_FALSE(AutoScope::silent(1000 + AUTOSCOPE_SILENCE_SECS - 1, 1000));
  EXPECT_TRUE(AutoScope::silent(1000 + AUTOSCOPE_SILENCE_SECS, 1000));
  EXPECT_TRUE(AutoScope::silent(10, 1000));   // the clock wrapped
}

TEST(AutoScopeLearning, TwoMissesDropOnlyWhileRelayingIsHeard) {
  uint32_t now = 5000;
  EXPECT_FALSE(AutoScope::missDrop(1, now, now - 10));
  EXPECT_TRUE(AutoScope::missDrop(2, now, now - 10));
  EXPECT_TRUE(AutoScope::missDrop(3, now, now));
  EXPECT_TRUE(AutoScope::missDrop(2, now, now - AUTOSCOPE_RELAY_RECENT_SECS));
  EXPECT_FALSE(AutoScope::missDrop(2, now, now - AUTOSCOPE_RELAY_RECENT_SECS - 1));   // nobody relays here
  EXPECT_FALSE(AutoScope::missDrop(2, now, 0));                                      // never heard a relay
  EXPECT_FALSE(AutoScope::missDrop(2, 300, 0));                                      // ... also just after boot
  EXPECT_FALSE(AutoScope::missDrop(2, now, now + 5));                                // a stamp from the future
}

// ---- the repeater's beacon ---------------------------------------------------------------------

TEST(AutoScopeBeacon, IntervalIsOffOrFiveToADay) {
  EXPECT_TRUE(AutoScope::validBeaconMins(0));
  EXPECT_FALSE(AutoScope::validBeaconMins(AUTOSCOPE_BEACON_MIN_MINS - 1));
  EXPECT_TRUE(AutoScope::validBeaconMins(AUTOSCOPE_BEACON_MIN_MINS));
  EXPECT_TRUE(AutoScope::validBeaconMins(AUTOSCOPE_BEACON_MINS));
  EXPECT_TRUE(AutoScope::validBeaconMins(AUTOSCOPE_BEACON_MAX_MINS));
  EXPECT_FALSE(AutoScope::validBeaconMins(AUTOSCOPE_BEACON_MAX_MINS + 1));
  EXPECT_FALSE(AutoScope::validBeaconMins(-1));
}

TEST(AutoScopeBeacon, FiresInTheSecondHalfOfItsInterval) {
  for (uint16_t mins : { (uint16_t) 5, (uint16_t) 10, (uint16_t) 1440 }) {
    uint32_t whole = (uint32_t) mins * 60000UL;
    for (uint32_t rnd : { 0u, 1u, 12345u, whole / 2, whole / 2 + 1, 0xFFFFFFFFu }) {
      uint32_t at = AutoScope::beaconAtMillis(mins, rnd);
      EXPECT_GE(at, whole / 2) << mins << " " << rnd;
      EXPECT_LE(at, whole) << mins << " " << rnd;
    }
    EXPECT_EQ(whole, AutoScope::beaconAtMillis(mins, whole / 2));   // the far end is reachable
  }
}

TEST(AutoScopeBeacon, TwoOthersHeardSkipTheTurn) {
  EXPECT_FALSE(AutoScope::beaconSuppressed(0));
  EXPECT_FALSE(AutoScope::beaconSuppressed(1));
  EXPECT_TRUE(AutoScope::beaconSuppressed(2));
  EXPECT_TRUE(AutoScope::beaconSuppressed(3));
}

TEST(AutoScopeAdopt, TheAutoWordIsNeverARegionName) {
  EXPECT_FALSE(AutoScope::isValidName(AUTOSCOPE_AUTO_WORD, strlen(AUTOSCOPE_AUTO_WORD)));
}

// ---- the mismatch report ----------------------------------------------------------------------

TEST(AutoScopeMismatch, SameDomainIsSilent) {
  AutoScopeTable t;
  t.put(reply(1, "se", 0x05b3), 0, 100);
  t.put(reply(2, "se", 0x05b3), 0, 100);
  char buf[150];
  EXPECT_EQ(0, AutoScope::formatMismatch(t, 0x05b3, buf, sizeof(buf)));
  EXPECT_STREQ("", buf);
  AutoScopeTable empty;
  EXPECT_EQ(0, AutoScope::formatMismatch(empty, 0x05b3, buf, sizeof(buf)));
}

TEST(AutoScopeMismatch, DifferentDomainIsReported) {
  AutoScopeTable t;
  t.put(reply(1, "se-jkp", 0x0cbf), 0, 100);
  t.put(reply(2, "se", 0x05b3), 0, 100);
  t.put(reply(3, "se-jkp", 0x0cbf), 0, 100);
  t.put(reply(4, "dk", 0x1111), 0, 100);
  char buf[150];
  int len = AutoScope::formatMismatch(t, 0x05b3, buf, sizeof(buf));
  EXPECT_STREQ("2 neighbours declare se-jkp, 1 neighbour declares dk", buf);
  EXPECT_EQ((int) strlen(buf), len);
}

TEST(AutoScopeMismatch, NoOwnDeclarationReportsEveryNeighbour) {
  AutoScopeTable t;
  t.put(reply(1, "se", 0x05b3), 0, 100);
  char buf[150];
  AutoScope::formatMismatch(t, 0, buf, sizeof(buf));
  EXPECT_STREQ("1 neighbour declares se", buf);
}

TEST(AutoScopeMismatch, AnOldReplyIsForgotten) {
  AutoScopeTable t;
  t.put(reply(1, "dk", 0x1111), 0, 1000);
  t.put(reply(2, "dk", 0x1111), 0, 1000 + AUTOSCOPE_MISMATCH_SECS);
  char buf[96];
  AutoScope::formatMismatch(t, 0x05b3, buf, sizeof(buf), 1000 + AUTOSCOPE_MISMATCH_SECS, AUTOSCOPE_MISMATCH_SECS);
  EXPECT_STREQ("2 neighbours declare dk", buf);   // both fresh at the edge
  AutoScope::formatMismatch(t, 0x05b3, buf, sizeof(buf), 1001 + AUTOSCOPE_MISMATCH_SECS, AUTOSCOPE_MISMATCH_SECS);
  EXPECT_STREQ("1 neighbour declares dk", buf);
  EXPECT_EQ(0, AutoScope::formatMismatch(t, 0x05b3, buf, sizeof(buf), 1001 + 2 * AUTOSCOPE_MISMATCH_SECS, AUTOSCOPE_MISMATCH_SECS));

  AutoScopeTable u;   // a fresh reply first, a stale one of the same domain after it
  u.put(reply(1, "dk", 0x1111), 0, 5000);
  u.put(reply(2, "dk", 0x1111), 0, 100);
  AutoScope::formatMismatch(u, 0x05b3, buf, sizeof(buf), 5000, AUTOSCOPE_MISMATCH_SECS);
  EXPECT_STREQ("1 neighbour declares dk", buf);
}

TEST(AutoScopeMismatch, StaysInsideTheBuffer) {
  AutoScopeTable t;
  t.put(reply(1, "abcdefghijklmnopqrstuvwxyz0123", 7), 0, 100);
  t.put(reply(2, "dk", 8), 0, 100);
  char buf[30];
  memset(buf, 'x', sizeof(buf));
  int len = AutoScope::formatMismatch(t, 1, buf, sizeof(buf));
  EXPECT_STREQ("1 neighbour declares dk", buf);   // the long group does not fit and is left out
  EXPECT_LT(len, (int) sizeof(buf));
}

TEST(AutoScopeMismatch, ExactFitNeedsRoomForTheTerminator) {
  AutoScopeTable t;
  t.put(reply(2, "dk", 8), 0, 100);
  const char* text = "1 neighbour declares dk";
  int n = strlen(text);
  char buf[64];
  memset(buf, 'x', sizeof(buf));
  EXPECT_EQ(0, AutoScope::formatMismatch(t, 1, buf, n));   // no room for the terminator
  EXPECT_EQ('x', buf[n]);
  EXPECT_EQ(n, AutoScope::formatMismatch(t, 1, buf, n + 1));
  EXPECT_STREQ(text, buf);
}

struct Frame { const char* why; std::vector<uint8_t> bytes; bool ok; };

TEST(AutoScopeWire, RequestFrames) {
  const Frame frames[] = {
    { "plain",                  { 0xC0, 1, 2, 3, 4 },          true },
    { "reserved bits ignored",  { 0xC5, 1, 2, 3, 4 },          true },
    { "trailing bytes ignored", { 0xC0, 1, 2, 3, 4, 9, 9 },    true },
    { "truncated",              { 0xC0, 1, 2, 3 },             false },
    { "empty",                  { },                           false },
    { "reply type",             { 0xD0, 1, 2, 3, 4 },          false },
    { "discover type",          { 0x80, 1, 2, 3, 4 },          false },
  };
  for (auto& f : frames) {
    uint32_t tag;
    EXPECT_EQ(f.ok, AutoScope::parseRequest(f.bytes.data(), f.bytes.size(), &tag)) << f.why;
  }
}

TEST(AutoScopeWire, ReplyFrames) {
  const std::vector<uint8_t> head = { 0xD0, 1, 2, 3, 4, 0xA1, 0xB2, 0xC3, 0xD4, 0xb3, 0x05 };
  auto frame = [&](std::vector<uint8_t> tail) { auto v = head; v.insert(v.end(), tail.begin(), tail.end()); return v; };
  auto typed = [&](uint8_t t) { auto v = frame({ 2, 's', 'e' }); v[0] = t; return v; };
  std::vector<uint8_t> n31 = { 31 };
  for (int i = 0; i < 31; i++) n31.push_back('a');
  std::vector<uint8_t> claims31 = n31;
  claims31.pop_back();   // a 30-char name that says 31

  const Frame frames[] = {
    { "plain",                   frame({ 2, 's', 'e' }),            true },
    { "reserved bits ignored",   typed(0xD3),                       true },
    { "trailing bytes ignored",  frame({ 2, 's', 'e', 0xff }),      true },
    { "name with digits/dash",   frame({ 6, 's', 'e', '-', 'j', 'k', 'p' }), true },
    { "request type",            typed(0xC0),                       false },
    { "discover reply type",     typed(0x92),                       false },
    { "no len byte",             head,                              false },
    { "len 0",                   frame({ 0 }),                      false },
    { "name truncated",          frame({ 3, 's', 'e' }),            false },
    { "len over 30",             frame(n31),                        false },
    { "len over 30, truncated",  frame(claims31),                   false },
    { "comma in name",           frame({ 3, 's', ',', 'e' }),       false },
    { "space in name",           frame({ 3, 's', ' ', 'e' }),       false },
    { "nul in name",             frame({ 2, 's', 0 }),              false },
    { "wildcard",                frame({ 1, '*' }),                 false },
    { "private",                 frame({ 3, '$', 'a', 'b' }),       false },
    { "header only",             std::vector<uint8_t>(head.begin(), head.begin() + 5), false },
  };
  for (auto& f : frames) {
    AutoScopeReply r;
    EXPECT_EQ(f.ok, AutoScope::parseReply(f.bytes.data(), f.bytes.size(), r)) << f.why;
  }
}

// ---- the /autoscope file -----------------------------------------------------------------------

TEST(AutoScopeFile, RoundTrip) {
  uint8_t buf[AUTOSCOPE_FILE_MAX];
  int len = AutoScope::encodeFile("se-jkp", 10, buf, sizeof(buf));
  ASSERT_EQ(10, len);
  EXPECT_EQ(AUTOSCOPE_FILE_VERSION, buf[0]);
  EXPECT_EQ(6, buf[1]);
  char name[AUTOSCOPE_MAX_NAME + 1];
  uint16_t mins = 0;
  ASSERT_TRUE(AutoScope::decodeFile(buf, len, name, &mins));
  EXPECT_STREQ("se-jkp", name);
}

TEST(AutoScopeFile, RoundTripStripsHashAndKeepsThirty) {
  uint8_t buf[AUTOSCOPE_FILE_MAX];
  char name[AUTOSCOPE_MAX_NAME + 1];
  uint16_t mins = 0;
  int len = AutoScope::encodeFile("#se", 10, buf, sizeof(buf));
  ASSERT_EQ(6, len);
  ASSERT_TRUE(AutoScope::decodeFile(buf, len, name, &mins));
  EXPECT_STREQ("se", name);

  len = AutoScope::encodeFile("abcdefghijklmnopqrstuvwxyz0123", 10, buf, sizeof(buf));
  ASSERT_EQ(AUTOSCOPE_FILE_MAX, len);
  ASSERT_TRUE(AutoScope::decodeFile(buf, len, name, &mins));
  EXPECT_STREQ("abcdefghijklmnopqrstuvwxyz0123", name);
}

TEST(AutoScopeFile, TheBeaconIntervalTravelsWithTheName) {
  uint8_t buf[AUTOSCOPE_FILE_MAX];
  char name[AUTOSCOPE_MAX_NAME + 1];
  uint16_t mins = 0;
  int len = AutoScope::encodeFile("se", 1440, buf, sizeof(buf));
  ASSERT_EQ(6, len);
  ASSERT_TRUE(AutoScope::decodeFile(buf, len, name, &mins));
  EXPECT_EQ(1440, mins);
  len = AutoScope::encodeFile("se", 0, buf, sizeof(buf));
  ASSERT_TRUE(AutoScope::decodeFile(buf, len, name, &mins));
  EXPECT_EQ(0, mins);
  EXPECT_EQ(0, AutoScope::encodeFile("se", 4, buf, sizeof(buf)));   // under the floor
  const uint8_t bad_mins[] = { 2, 2, 's', 'e', 3, 0 };
  EXPECT_FALSE(AutoScope::decodeFile(bad_mins, sizeof(bad_mins), name, &mins));
}

TEST(AutoScopeFile, AVersionOneFileReadsAsTheDefaultInterval) {
  char name[AUTOSCOPE_MAX_NAME + 1];
  uint16_t mins = 0;
  const uint8_t v1[] = { 1, 2, 's', 'e' };
  ASSERT_TRUE(AutoScope::decodeFile(v1, sizeof(v1), name, &mins));
  EXPECT_STREQ("se", name);
  EXPECT_EQ(AUTOSCOPE_BEACON_MINS, mins);
  const uint8_t v1_with_mins[] = { 1, 2, 's', 'e', 10, 0 };   // version 1 never had them
  EXPECT_FALSE(AutoScope::decodeFile(v1_with_mins, sizeof(v1_with_mins), name, &mins));
}

TEST(AutoScopeFile, EncodeRefusesBadNames) {
  uint8_t buf[64];
  EXPECT_EQ(0, AutoScope::encodeFile(NULL, 10, buf, sizeof(buf)));
  EXPECT_EQ(0, AutoScope::encodeFile("", 10, buf, sizeof(buf)));
  EXPECT_EQ(0, AutoScope::encodeFile("#", 10, buf, sizeof(buf)));
  EXPECT_EQ(0, AutoScope::encodeFile("*", 10, buf, sizeof(buf)));
  EXPECT_EQ(0, AutoScope::encodeFile("se jkp", 10, buf, sizeof(buf)));
  EXPECT_EQ(0, AutoScope::encodeFile("abcdefghijklmnopqrstuvwxyz01234", 10, buf, sizeof(buf)));
  EXPECT_EQ(0, AutoScope::encodeFile("se", 10, buf, 5));   // no room
}

TEST(AutoScopeFile, CorruptFilesAreRefused) {
  char name[AUTOSCOPE_MAX_NAME + 1];
  uint16_t mins = 0;
  const uint8_t good[] = { 1, 2, 's', 'e' };
  ASSERT_TRUE(AutoScope::decodeFile(good, sizeof(good), name, &mins));

  const uint8_t version[] = { 3, 2, 's', 'e', 10, 0 };
  EXPECT_FALSE(AutoScope::decodeFile(version, sizeof(version), name, &mins));
  EXPECT_STREQ("", name);
  const uint8_t short_file[] = { 1, 3, 's', 'e' };
  EXPECT_FALSE(AutoScope::decodeFile(short_file, sizeof(short_file), name, &mins));
  const uint8_t long_file[] = { 1, 1, 's', 'e' };
  EXPECT_FALSE(AutoScope::decodeFile(long_file, sizeof(long_file), name, &mins));
  const uint8_t empty_name[] = { 1, 0 };
  EXPECT_FALSE(AutoScope::decodeFile(empty_name, sizeof(empty_name), name, &mins));
  const uint8_t bad_char[] = { 1, 2, 's', ',' };
  EXPECT_FALSE(AutoScope::decodeFile(bad_char, sizeof(bad_char), name, &mins));
  const uint8_t nul_char[] = { 1, 2, 's', 0 };
  EXPECT_FALSE(AutoScope::decodeFile(nul_char, sizeof(nul_char), name, &mins));
  EXPECT_FALSE(AutoScope::decodeFile(good, 1, name, &mins));
  EXPECT_FALSE(AutoScope::decodeFile(good, 0, name, &mins));

  uint8_t too_long[2 + 31];
  too_long[0] = 1; too_long[1] = 31;
  memset(&too_long[2], 'a', 31);
  EXPECT_FALSE(AutoScope::decodeFile(too_long, sizeof(too_long), name, &mins));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
