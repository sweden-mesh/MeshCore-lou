// Host tests for the transmit budgets carried across a plane-caused restart
// (src/helpers/TransmitBudgetState.h, L22-X35). Part of the test_mqtt_v3 suite.
#include <gtest/gtest.h>
#include "helpers/TransmitBudgetState.h"

namespace {

const uint32_t T0 = 1765200000UL;   // 2025-12-08, a plausible synced clock

struct Budgets {
  MqttCtrlBudget commands{MQTTCTRL_CMD_MAX, MQTTCTRL_CMD_WINDOW_SECS};
  MqttCtrlBudget triggers{MQTTCTRL_TRIGGER_MAX, MQTTCTRL_TRIGGER_WINDOW};
  MqttCtrlAirBudget answers;
  MqttCtrlRelayBudget relay;
  Mcc3Guests guests = {};
};

size_t save(Budgets& b, uint8_t* buf, size_t cap) {
  return transmitBudgetEncode(b.commands, b.triggers, b.answers, &b.relay, &b.guests, buf, cap);
}

bool restore(Budgets& b, const uint8_t* buf, size_t len) {
  return transmitBudgetDecode(buf, len, &b.commands, &b.triggers, &b.answers, &b.relay, &b.guests);
}

}  // namespace

TEST(TransmitBudgetState, the_restart_commands_the_plane_admits_are_recognised) {
  EXPECT_TRUE(transmitBudgetRestartCommand("reboot"));
  EXPECT_TRUE(transmitBudgetRestartCommand("clkreboot"));
  EXPECT_TRUE(transmitBudgetRestartCommand("ota update"));
  EXPECT_TRUE(transmitBudgetRestartCommand("  reboot"));
  EXPECT_FALSE(transmitBudgetRestartCommand("ota check"));
  EXPECT_FALSE(transmitBudgetRestartCommand("get relay"));
  EXPECT_FALSE(transmitBudgetRestartCommand("set reboot.x 1"));
  EXPECT_FALSE(transmitBudgetRestartCommand(NULL));
}

// The reason for the file: two triggers spent, a reboot, and the third is still refused.
TEST(TransmitBudgetState, a_restart_keeps_the_trigger_allowance_spent) {
  Budgets before;
  ASSERT_TRUE(before.triggers.allow(T0));
  ASSERT_TRUE(before.triggers.allow(T0 + 10));
  ASSERT_FALSE(before.triggers.allow(T0 + 20));
  uint8_t buf[TRANSMIT_BUDGET_MAX];
  const size_t n = save(before, buf, sizeof(buf));
  ASSERT_GT(n, 0u);
  Budgets after;                                   // what a fresh start has
  ASSERT_TRUE(after.triggers.allow(T0 + 30));      // ... which is the hole
  Budgets restored;
  ASSERT_TRUE(restore(restored, buf, n));
  EXPECT_FALSE(restored.triggers.allow(T0 + 30));
  EXPECT_TRUE(restored.triggers.allow(T0 + MQTTCTRL_TRIGGER_WINDOW + 1));
}

TEST(TransmitBudgetState, a_restart_keeps_the_command_count) {
  Budgets before;
  for (int i = 0; i < MQTTCTRL_CMD_MAX; i++) ASSERT_TRUE(before.commands.allow(T0 + i));
  uint8_t buf[TRANSMIT_BUDGET_MAX];
  const size_t n = save(before, buf, sizeof(buf));
  Budgets restored;
  ASSERT_TRUE(restore(restored, buf, n));
  EXPECT_FALSE(restored.commands.allow(T0 + 100));
}

TEST(TransmitBudgetState, a_restart_keeps_the_relays_floods_today_and_its_gap) {
  Budgets before;
  uint32_t now = T0;
  for (int i = 0; i < 5; i++) {
    ASSERT_TRUE(before.relay.allows(now, true, false));
    before.relay.spend(now, true, false, 500);
    now += MQTTCTRL_RELAY_FLOOD_COOL_GAP_SECS;
  }
  ASSERT_EQ(5, before.relay.floodsToday(now));
  uint8_t buf[TRANSMIT_BUDGET_MAX];
  const size_t n = save(before, buf, sizeof(buf));
  Budgets restored;
  ASSERT_TRUE(restore(restored, buf, n));
  EXPECT_EQ(5, restored.relay.floodsToday(now));
  // The gap since the last flood still holds right after the restart.
  const uint32_t last = now - MQTTCTRL_RELAY_FLOOD_COOL_GAP_SECS;
  EXPECT_FALSE(restored.relay.allows(last + 1, true, false));
  EXPECT_EQ(before.relay.air.spent_ms, restored.relay.air.spent_ms);
}

TEST(TransmitBudgetState, a_restart_keeps_the_guests_floods_today) {
  Budgets before;
  mcc3GuestsToday(&before.guests, T0);
  before.guests.floods = 17;
  const uint8_t key[32] = {1, 2, 3, 4};
  Mcc3GuestCount* c = mcc3GuestCountOf(before.guests.key, &before.guests.key_next, key, true);
  c->floods = 9;
  uint8_t buf[TRANSMIT_BUDGET_MAX];
  const size_t n = save(before, buf, sizeof(buf));
  Budgets restored;
  ASSERT_TRUE(restore(restored, buf, n));
  mcc3GuestsToday(&restored.guests, T0 + 60);
  EXPECT_EQ(17, restored.guests.floods);
  Mcc3GuestCount* r = mcc3GuestCountOf(restored.guests.key, &restored.guests.key_next, key, false);
  ASSERT_NE(nullptr, r);
  EXPECT_EQ(9, r->floods);
}

// A clock that comes up behind the saved stamps must refuse, never allow: the budgets pull
// a remembered time later than now back to now, which costs a window, never mints one.
TEST(TransmitBudgetState, a_clock_behind_the_saved_stamps_refuses_rather_than_allows) {
  Budgets before;
  ASSERT_TRUE(before.triggers.allow(T0));
  ASSERT_TRUE(before.triggers.allow(T0));
  uint8_t buf[TRANSMIT_BUDGET_MAX];
  const size_t n = save(before, buf, sizeof(buf));
  Budgets restored;
  ASSERT_TRUE(restore(restored, buf, n));
  EXPECT_FALSE(restored.triggers.allow(T0 - 3600));
}

TEST(TransmitBudgetState, a_file_that_does_not_parse_changes_nothing) {
  Budgets before;
  ASSERT_TRUE(before.triggers.allow(T0));
  uint8_t buf[TRANSMIT_BUDGET_MAX];
  const size_t n = save(before, buf, sizeof(buf));
  Budgets fresh;
  // short, long, wrong version
  EXPECT_FALSE(restore(fresh, buf, n - 1));
  uint8_t longer[TRANSMIT_BUDGET_MAX + 1];
  memcpy(longer, buf, n);
  longer[n] = 0;
  EXPECT_FALSE(restore(fresh, longer, n + 1));
  buf[0] = TRANSMIT_BUDGET_VERSION + 1;
  EXPECT_FALSE(restore(fresh, buf, n));
  EXPECT_EQ(0, fresh.triggers.used);
}

// A well-formed file whose trigger count is over this build's maximum (another build's file,
// or a damaged one) is refused, not clamped.
TEST(TransmitBudgetState, a_count_over_the_budgets_maximum_is_refused) {
  Budgets other;
  MqttCtrlBudget wide_triggers(MQTTCTRL_CMD_MAX, MQTTCTRL_TRIGGER_WINDOW);
  for (int i = 0; i < MQTTCTRL_TRIGGER_MAX + 1; i++) ASSERT_TRUE(wide_triggers.allow(T0 + i));
  uint8_t buf[TRANSMIT_BUDGET_MAX];
  const size_t n = transmitBudgetEncode(other.commands, wide_triggers, other.answers, &other.relay,
                                        &other.guests, buf, sizeof(buf));
  ASSERT_GT(n, 0u);
  Budgets fresh;
  EXPECT_FALSE(restore(fresh, buf, n));
  EXPECT_EQ(0, fresh.triggers.used);
}

TEST(TransmitBudgetState, a_build_without_the_relay_does_not_read_one_with_it) {
  Budgets before;
  uint8_t buf[TRANSMIT_BUDGET_MAX];
  const size_t n = save(before, buf, sizeof(buf));
  Budgets fresh;
  EXPECT_FALSE(transmitBudgetDecode(buf, n, &fresh.commands, &fresh.triggers, &fresh.answers,
                                    NULL, NULL));
}

TEST(TransmitBudgetState, everything_fits_the_file_cap) {
  Budgets full;
  for (int i = 0; i < MQTTCTRL_CMD_MAX; i++) full.commands.allow(T0 + i);
  uint8_t buf[TRANSMIT_BUDGET_MAX];
  EXPECT_GT(save(full, buf, sizeof(buf)), 0u);
  EXPECT_EQ(0u, save(full, buf, 16));
}
