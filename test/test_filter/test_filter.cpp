// The forwarding filter (src/helpers/FilterLogic.h): the rule language, what a rule matches,
// dry run against on, and /filter.
#include <gtest/gtest.h>
#include <string.h>
#include <string>

#include "helpers/FilterLogic.h"

static FilterRule rule(const char* text) {
  FilterRule r;
  EXPECT_TRUE(filterParse(text, &r)) << text;
  return r;
}

static std::string text(const FilterRule& r) {
  char out[FILTER_TEXT_MAX];
  filterFormat(&r, out, sizeof(out));
  return out;
}

static FilterFacts facts(uint8_t type, bool flood, uint8_t hops) {
  FilterFacts f = {};
  f.type = type;
  f.flood = flood;
  f.hops = hops;
  return f;
}

TEST(FilterParse, EveryConditionAndBackAgain) {
  EXPECT_EQ("type=advert hops>3", text(rule("type=advert hops>3")));
  EXPECT_EQ("type=grp route=flood unscoped", text(rule("  unscoped route=flood type=grp ")));
  EXPECT_EQ("from=4AC6", text(rule("from=4ac6")));
  EXPECT_EQ("route=direct reserve=300", text(rule("reserve=300 route=direct")));
  EXPECT_EQ("type=raw", text(rule("type=15")));
  EXPECT_EQ("type=13", text(rule("type=13")));
  FilterRule r = rule("type=txt");
  EXPECT_TRUE(r.used);
  EXPECT_FALSE(r.active);                            // a new rule is a dry run
}

TEST(FilterParse, AnythingElseIsRefused) {
  FilterRule r;
  for (const char* t : { "", "   ", "type=", "type=bogus", "type=16", "hops>", "hops>64", "hops>x",
                         "from=4", "from=A1B", "from=A1B2C3D400", "from=zz", "reserve=0", "reserve=1001",
                         "route=both", "unscoped unscoped", "type=txt type=ack", "everything", "hops>2x" }) {
    EXPECT_FALSE(filterParse(t, &r)) << t;
  }
  EXPECT_FALSE(filterParse(NULL, &r));
}

TEST(FilterMatch, AllConditionsMustHold) {
  FilterRule r = rule("type=advert route=flood hops>2");
  FilterFacts f = facts(4, true, 3);
  EXPECT_TRUE(filterRuleMatches(&r, &f));
  f = facts(4, true, 2);
  EXPECT_FALSE(filterRuleMatches(&r, &f));            // two hops is not more than two
  f = facts(5, true, 9);
  EXPECT_FALSE(filterRuleMatches(&r, &f));
  f = facts(4, false, 9);
  EXPECT_FALSE(filterRuleMatches(&r, &f));
}

TEST(FilterMatch, UnscopedIsAFloodWithoutATransportCode) {
  FilterRule r = rule("unscoped");
  FilterFacts f = facts(5, true, 1);
  EXPECT_TRUE(filterRuleMatches(&r, &f));
  f.scoped = true;
  EXPECT_FALSE(filterRuleMatches(&r, &f));
  f = facts(5, false, 1);
  EXPECT_FALSE(filterRuleMatches(&r, &f));            // a direct packet is not a flood at all
}

TEST(FilterMatch, FromIsAPrefixOfTheOrigin) {
  FilterRule r = rule("from=4AC6");
  const uint8_t key[] = { 0x4A, 0xC6, 0x1A, 0x7F }, other[] = { 0x4A, 0xC7 }, short_hash[] = { 0x4A };
  FilterFacts f = facts(4, true, 1);
  EXPECT_FALSE(filterRuleMatches(&r, &f));            // no origin known
  f.origin = key; f.origin_len = 4;
  EXPECT_TRUE(filterRuleMatches(&r, &f));
  f.origin = other; f.origin_len = 2;
  EXPECT_FALSE(filterRuleMatches(&r, &f));
  f.origin = short_hash; f.origin_len = 1;            // a one-byte path hash cannot say
  EXPECT_FALSE(filterRuleMatches(&r, &f));
}

TEST(FilterMatch, AReserveHoldsOnlyWhenBusyAndOutsideTheHome) {
  FilterRule r = rule("reserve=300");
  FilterFacts f = facts(5, true, 1);
  f.load_permille = 299;
  EXPECT_FALSE(filterRuleMatches(&r, &f));
  f.load_permille = 300;
  EXPECT_TRUE(filterRuleMatches(&r, &f));
  f.in_home = true;
  EXPECT_FALSE(filterRuleMatches(&r, &f));
}

TEST(FilterDrops, ADryRunCountsAndDropsNothingAnActiveOneDrops) {
  FilterRule rules[FILTER_RULES] = {};
  rules[0] = rule("type=advert");
  rules[2] = rule("hops>5");
  FilterFacts f = facts(4, true, 7);
  EXPECT_FALSE(filterDrops(rules, FILTER_RULES, &f));
  EXPECT_EQ(1u, rules[0].matched);
  EXPECT_EQ(1u, rules[2].matched);
  rules[2].active = true;
  EXPECT_TRUE(filterDrops(rules, FILTER_RULES, &f));
  EXPECT_EQ(2u, rules[0].matched);                    // every match counts, the dry one too
  f = facts(2, false, 0);
  EXPECT_FALSE(filterDrops(rules, FILTER_RULES, &f));
}

TEST(FilterConfig, RoundTripAndDamage) {
  FilterRule rules[FILTER_RULES] = {};
  rules[0] = rule("type=advert hops>3");
  rules[0].active = true;
  rules[3] = rule("from=0102 reserve=250");
  rules[3].matched = 99;
  uint8_t buf[FILTER_CONFIG_BYTES];
  ASSERT_EQ((size_t)FILTER_CONFIG_BYTES, filterEncode(rules, buf, sizeof(buf)));
  FilterRule back[FILTER_RULES];
  filterDecode(buf, sizeof(buf), back);
  EXPECT_TRUE(back[0].active);
  EXPECT_EQ("type=advert hops>3", text(back[0]));
  EXPECT_FALSE(back[1].used);
  EXPECT_EQ("from=0102 reserve=250", text(back[3]));
  EXPECT_EQ(0u, back[3].matched);                     // counts are since boot
  EXPECT_EQ(1, filterFree(back));
  buf[1 + 3 * FILTER_RULE_BYTES + 11] = 0xFF;         // a reserve beyond 1000, nothing else: dropped
  buf[1 + 3 * FILTER_RULE_BYTES + 12] = 0xFF;
  buf[1 + 3 * FILTER_RULE_BYTES + 6] = 0;
  filterDecode(buf, sizeof(buf), back);
  EXPECT_FALSE(back[3].used);
  filterDecode(buf, sizeof(buf) - 1, back);
  EXPECT_FALSE(back[0].used);
  buf[0] = 2;
  filterDecode(buf, sizeof(buf), back);
  EXPECT_FALSE(back[0].used);
  EXPECT_EQ(0u, filterEncode(rules, buf, sizeof(buf) - 1));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
