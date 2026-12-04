#include <gtest/gtest.h>
#include <string>
#include "helpers/CompanionPower.h"

static const PowerFamily ESP = POWER_FAMILY_ESP32, NRF = POWER_FAMILY_NRF52, OTHER = POWER_FAMILY_OTHER;
static const uint16_t ESP_FOUR = POWER_SW_CPU | POWER_SW_BLE_SLEEP | POWER_SW_BLE_TUNE | POWER_SW_LIGHT;
static const uint16_t EXTRAS = POWER_SW_IDLE | POWER_SW_GPS | POWER_SW_LNA_OFF;
static const PowerConditions QUIET = { false, false, false };

static std::string shown(uint16_t stored, PowerFamily f) {
  char buf[160];
  powerFormat(stored, f, buf, sizeof(buf));
  return buf;
}

TEST(PowerProfiles, OffSwitchesNothingOn) {
  for (PowerFamily f : { ESP, NRF, OTHER }) EXPECT_EQ(0, powerProfileWord(POWER_OFF, f));
}

TEST(PowerProfiles, RecommendedOnEsp32IsTheFourProcessorAndBluetoothSwitchesAndNoRxSleep) {
  uint16_t w = powerProfileWord(POWER_RECOMMENDED, ESP);
  EXPECT_EQ(ESP_FOUR, w);
  EXPECT_EQ(POWER_RX_OFF, powerRxLevel(w));
}

TEST(PowerProfiles, RecommendedOnNrf52IsRxSleepAtTheLevelThatHearsEverySender) {
  uint16_t w = powerProfileWord(POWER_RECOMMENDED, NRF);
  EXPECT_EQ(POWER_RX_CAUTIOUS, powerRxLevel(w));
  EXPECT_EQ(0, w & POWER_SWITCH_BITS);
}

TEST(PowerProfiles, RecommendedOnAnUnknownFamilyIsNothing) {
  EXPECT_EQ(0, powerProfileWord(POWER_RECOMMENDED, OTHER));
}

TEST(PowerProfiles, ExtremeAddsDeepRxSleepIdleSleepGpsCycleAndAmplifierOff) {
  uint16_t e = powerProfileWord(POWER_EXTREME, ESP);
  EXPECT_EQ(ESP_FOUR | EXTRAS, e & POWER_SWITCH_BITS);
  EXPECT_EQ(POWER_RX_DEEP, powerRxLevel(e));
  uint16_t n = powerProfileWord(POWER_EXTREME, NRF);
  EXPECT_EQ(EXTRAS, n & POWER_SWITCH_BITS) << "an nRF52 has no ESP32 switches";
  EXPECT_EQ(POWER_RX_DEEP, powerRxLevel(n));
}

TEST(PowerProfiles, ExtremeHoldsAllOfRecommended) {
  for (PowerFamily f : { ESP, NRF, OTHER }) {
    uint16_t r = powerProfileWord(POWER_RECOMMENDED, f), e = powerProfileWord(POWER_EXTREME, f);
    EXPECT_EQ(r & POWER_SWITCH_BITS, e & r & POWER_SWITCH_BITS);
    EXPECT_GE(powerRxLevel(e), powerRxLevel(r));
  }
}

TEST(PowerStart, AnUntouchedRadioStartsOffUntilItsFamilyPassedTheBench) {
  // This suite is built without POWER_BENCHED_*: no family has passed yet.
  EXPECT_EQ(POWER_OFF, powerStartingProfile(ESP));
  EXPECT_EQ(POWER_OFF, powerStartingProfile(NRF));
  EXPECT_EQ(POWER_OFF, powerStartingProfile(OTHER));
  EXPECT_EQ(0, powerSwitches(0, ESP));
  EXPECT_EQ(POWER_OFF, powerProfileOf(0, NRF));
}

TEST(PowerStart, StoredBitsWithoutAChoiceDoNotCount) {
  EXPECT_EQ(0, powerSwitches(ESP_FOUR, ESP)) << "only a chosen word is the owner's";
  EXPECT_EQ(ESP_FOUR, powerSwitches(ESP_FOUR | POWER_CHOSEN, ESP));
}

TEST(PowerStart, AChoiceOfOffIsAChoice) {
  uint16_t stored = 0;
  ASSERT_TRUE(powerSetProfile("off", ESP, &stored));
  EXPECT_EQ(POWER_CHOSEN, stored);
  EXPECT_EQ(POWER_OFF, powerProfileOf(stored, ESP));
}

TEST(PowerNames, EachProfileIsRecognisedFromItsSwitches) {
  for (PowerFamily f : { ESP, NRF }) {
    for (PowerProfile p : { POWER_OFF, POWER_RECOMMENDED, POWER_EXTREME }) {
      EXPECT_EQ(p, powerProfileOf(powerProfileWord(p, f) | POWER_CHOSEN, f));
    }
  }
}

TEST(PowerNames, OneSwitchChangedByHandIsCustom) {
  uint16_t stored = 0;
  ASSERT_TRUE(powerSetProfile("recommended", ESP, &stored));
  ASSERT_EQ(0, powerSetSwitch("light", "off", ESP, &stored));
  EXPECT_EQ(POWER_CUSTOM, powerProfileOf(stored, ESP));
  ASSERT_EQ(0, powerSetSwitch("light", "on", ESP, &stored));
  EXPECT_EQ(POWER_RECOMMENDED, powerProfileOf(stored, ESP)) << "back to the profile's set is the profile again";
}

TEST(PowerNames, BitsAFamilyLacksNeverMakeItCustom) {
  uint16_t stored = powerProfileWord(POWER_RECOMMENDED, NRF) | ESP_FOUR | POWER_CHOSEN;   // a file moved from an ESP32
  EXPECT_EQ(POWER_RECOMMENDED, powerProfileOf(stored, NRF));
  EXPECT_EQ(0, powerSwitches(stored, NRF) & ESP_FOUR);
}

TEST(PowerCommands, ProfileWords) {
  uint16_t stored = 0;
  EXPECT_TRUE(powerSetProfile("extreme", NRF, &stored));
  EXPECT_EQ(powerProfileWord(POWER_EXTREME, NRF) | POWER_CHOSEN, stored);
  uint16_t before = stored;
  EXPECT_FALSE(powerSetProfile("custom", NRF, &stored));
  EXPECT_FALSE(powerSetProfile("Extreme", NRF, &stored));
  EXPECT_FALSE(powerSetProfile("", NRF, &stored));
  EXPECT_EQ(before, stored) << "a refused word changes nothing";
}

TEST(PowerCommands, ASwitchOnAndOff) {
  uint16_t stored = POWER_CHOSEN;
  EXPECT_EQ(0, powerSetSwitch("gps", "on", ESP, &stored));
  EXPECT_EQ(POWER_SW_GPS | POWER_CHOSEN, stored);
  EXPECT_EQ(0, powerSetSwitch("gps", "off", ESP, &stored));
  EXPECT_EQ(POWER_CHOSEN, stored);
  for (int i = 0; i < POWER_SWITCH_COUNT; i++) {
    uint16_t one = POWER_CHOSEN;
    EXPECT_EQ(0, powerSetSwitch(POWER_SWITCH_NAMES[i].name, "on", ESP, &one)) << POWER_SWITCH_NAMES[i].name;
    EXPECT_EQ(POWER_SWITCH_NAMES[i].bit | POWER_CHOSEN, one) << POWER_SWITCH_NAMES[i].name;
  }
}

TEST(PowerCommands, RxSleepHasThreeLevels) {
  uint16_t stored = POWER_CHOSEN | POWER_SW_GPS;
  EXPECT_EQ(0, powerSetSwitch("rx", "deep", NRF, &stored));
  EXPECT_EQ(POWER_RX_DEEP, powerRxLevel(stored));
  EXPECT_EQ(0, powerSetSwitch("rx", "on", NRF, &stored));
  EXPECT_EQ(POWER_RX_CAUTIOUS, powerRxLevel(stored));
  EXPECT_EQ(0, powerSetSwitch("rx", "off", NRF, &stored));
  EXPECT_EQ(POWER_RX_OFF, powerRxLevel(stored));
  EXPECT_EQ(POWER_SW_GPS | POWER_CHOSEN, stored) << "the other switches are left alone";
}

TEST(PowerCommands, Refusals) {
  uint16_t stored = POWER_CHOSEN | POWER_SW_GPS;
  EXPECT_EQ(1, powerSetSwitch("turbo", "on", ESP, &stored));
  EXPECT_EQ(2, powerSetSwitch("gps", "yes", ESP, &stored));
  EXPECT_EQ(2, powerSetSwitch("rx", "max", ESP, &stored));
  EXPECT_EQ(3, powerSetSwitch("light", "on", NRF, &stored)) << "an nRF52 has no light-sleep switch";
  EXPECT_EQ(POWER_CHOSEN | POWER_SW_GPS, stored);
}

TEST(PowerCommands, TheFirstSingleChangeMarksTheWordAsChosen) {
  uint16_t stored = 0;
  EXPECT_EQ(0, powerSetSwitch("idle", "on", NRF, &stored));
  EXPECT_EQ(POWER_SW_IDLE | POWER_CHOSEN, stored);
}

TEST(PowerShown, TheLineNamesTheProfileAndOnlyTheFamilysSwitches) {
  uint16_t stored = 0;
  powerSetProfile("recommended", ESP, &stored);
  EXPECT_EQ("profile=recommended cpu=1 ble.sleep=1 ble.tune=1 light=1 idle=0 gps=0 lna.off=0 rx=off", shown(stored, ESP));
  powerSetProfile("extreme", NRF, &stored);
  EXPECT_EQ("profile=extreme idle=1 gps=1 lna.off=1 rx=deep", shown(stored, NRF));
  EXPECT_EQ("profile=off idle=0 gps=0 lna.off=0 rx=off", shown(0, NRF));
  stored = POWER_CHOSEN;
  powerSetSwitch("rx", "on", ESP, &stored);
  EXPECT_EQ("profile=custom cpu=0 ble.sleep=0 ble.tune=0 light=0 idle=0 gps=0 lna.off=0 rx=on", shown(stored, ESP));
}

TEST(PowerShown, AShortBufferIsCutAndStillEnds) {
  char buf[12];
  memset(buf, 'x', sizeof(buf));
  int n = powerFormat(POWER_CHOSEN | ESP_FOUR, ESP, buf, sizeof(buf));
  EXPECT_EQ(11, n);
  EXPECT_EQ(0, buf[11]);
  EXPECT_EQ(0, powerFormat(0, ESP, buf, 0));
}

TEST(PowerInForce, WifiSuspendsEverything) {
  uint16_t stored = powerProfileWord(POWER_EXTREME, ESP) | POWER_CHOSEN;
  PowerConditions wifi = { true, false, false };
  EXPECT_EQ(0, powerInForce(stored, ESP, wifi));
  EXPECT_TRUE(powerSuspended(stored, ESP, wifi));
  EXPECT_FALSE(powerSuspended(stored, ESP, QUIET));
  EXPECT_FALSE(powerSuspended(POWER_CHOSEN, ESP, wifi)) << "nothing was on: nothing is suspended";
}

TEST(PowerInForce, ARepeatingCompanionHearsEverything) {
  uint16_t stored = powerProfileWord(POWER_EXTREME, NRF) | POWER_CHOSEN;
  PowerConditions repeating = { false, true, false };
  uint16_t now = powerInForce(stored, NRF, repeating);
  EXPECT_EQ(POWER_RX_OFF, powerRxLevel(now));
  EXPECT_EQ(EXTRAS, now & POWER_SWITCH_BITS) << "the rest stays";
}

TEST(PowerInForce, APcOnTheUsbPortHoldsTheSleepsOff) {
  uint16_t stored = powerProfileWord(POWER_EXTREME, ESP) | POWER_CHOSEN;
  PowerConditions usb = { false, false, true };
  uint16_t now = powerInForce(stored, ESP, usb);
  EXPECT_EQ(0, now & (POWER_SW_LIGHT | POWER_SW_IDLE));
  EXPECT_EQ(POWER_SW_CPU | POWER_SW_BLE_SLEEP | POWER_SW_BLE_TUNE | POWER_SW_GPS | POWER_SW_LNA_OFF, now & POWER_SWITCH_BITS);
  EXPECT_EQ(POWER_RX_DEEP, powerRxLevel(now));
}

TEST(PowerInForce, WithNothingSpecialItIsTheSwitches) {
  uint16_t stored = powerProfileWord(POWER_RECOMMENDED, ESP) | POWER_CHOSEN;
  EXPECT_EQ(ESP_FOUR, powerInForce(stored, ESP, QUIET));
  EXPECT_EQ(0, powerInForce(0, ESP, QUIET)) << "untouched and not benched: off";
}

TEST(PowerRx, OffAsksNothingOfTheRadio) {
  EXPECT_FALSE(powerRxPlan(POWER_RX_OFF).enabled);
}

TEST(PowerRx, OnListensForTheSixteenSymbolPreambleEverySenderHas) {
  PowerRxPlan plan = powerRxPlan(POWER_RX_CAUTIOUS);
  EXPECT_TRUE(plan.enabled);
  EXPECT_EQ(16, plan.preamble);
  EXPECT_EQ(6, plan.level);
}

TEST(PowerRx, DeepListensForThirtyTwoSymbols) {
  PowerRxPlan plan = powerRxPlan(POWER_RX_DEEP);
  EXPECT_TRUE(plan.enabled);
  EXPECT_EQ(32, plan.preamble);
  EXPECT_EQ(6, plan.level);
}

TEST(PowerRx, TheLevelInForceIsWhatTheRadioGets) {
  uint16_t extreme = powerProfileWord(POWER_EXTREME, POWER_FAMILY_NRF52) | POWER_CHOSEN;
  PowerConditions repeating = { false, true, false }, quiet = { false, false, false };
  EXPECT_EQ(32, powerRxPlan(powerRxLevel(powerInForce(extreme, POWER_FAMILY_NRF52, quiet))).preamble);
  EXPECT_FALSE(powerRxPlan(powerRxLevel(powerInForce(extreme, POWER_FAMILY_NRF52, repeating))).enabled) << "a repeating companion hears everything";
}

TEST(PowerGps, OffIsTheOwnersOwnPeriod) {
  EXPECT_EQ(0u, powerGpsPeriod(0, false));
  EXPECT_EQ(120u, powerGpsPeriod(120, false));
}

TEST(PowerGps, OnGivesAContinuousGpsHalfAnHourBetweenFixes) {
  EXPECT_EQ(1800u, powerGpsPeriod(0, true));
}

TEST(PowerGps, OnNeverShortensWhatTheOwnerChose) {
  EXPECT_EQ(1800u, powerGpsPeriod(600, true)) << "a shorter period is lengthened";
  EXPECT_EQ(1800u, powerGpsPeriod(1800, true));
  EXPECT_EQ(7200u, powerGpsPeriod(7200, true)) << "a longer one is kept";
}

TEST(PowerLna, TheSwitchTurnsAnAmplifierOffAndRemembersThatItWasOn) {
  uint16_t stored = POWER_CHOSEN | POWER_SW_LNA_OFF;
  EXPECT_EQ(POWER_LNA_TURN_OFF, powerLnaStep(true, true, &stored));
  EXPECT_TRUE(stored & POWER_LNA_RESTORE);
  EXPECT_EQ(POWER_LNA_LEAVE, powerLnaStep(true, false, &stored)) << "it is off now: nothing more to do";
  EXPECT_TRUE(stored & POWER_LNA_RESTORE);
}

TEST(PowerLna, AnAmplifierTheOwnerHadOffIsNotOwedBack) {
  uint16_t stored = POWER_CHOSEN | POWER_SW_LNA_OFF;
  EXPECT_EQ(POWER_LNA_LEAVE, powerLnaStep(true, false, &stored));
  EXPECT_FALSE(stored & POWER_LNA_RESTORE);
  stored &= (uint16_t)~POWER_SW_LNA_OFF;
  EXPECT_EQ(POWER_LNA_LEAVE, powerLnaStep(false, false, &stored)) << "it stays off when the switch goes off";
}

TEST(PowerLna, LeavingTheSwitchGivesTheAmplifierBackOnce) {
  uint16_t stored = POWER_CHOSEN | POWER_LNA_RESTORE;
  EXPECT_EQ(POWER_LNA_TURN_ON, powerLnaStep(false, false, &stored));
  EXPECT_FALSE(stored & POWER_LNA_RESTORE);
  EXPECT_EQ(POWER_LNA_LEAVE, powerLnaStep(false, true, &stored));
  EXPECT_EQ(POWER_LNA_LEAVE, powerLnaStep(false, false, &stored)) << "the owner may switch it off afterwards";
}

TEST(PowerLna, AnAmplifierAlreadyBackOnOnlyClearsTheDebt) {
  uint16_t stored = POWER_CHOSEN | POWER_LNA_RESTORE;
  EXPECT_EQ(POWER_LNA_LEAVE, powerLnaStep(false, true, &stored));
  EXPECT_FALSE(stored & POWER_LNA_RESTORE);
}

TEST(PowerLna, SwitchedOnAgainByHandWhileInForceItGoesOffAgain) {
  uint16_t stored = POWER_CHOSEN | POWER_SW_LNA_OFF | POWER_LNA_RESTORE;
  EXPECT_EQ(POWER_LNA_TURN_OFF, powerLnaStep(true, true, &stored));
}

TEST(PowerLna, AProfileOrASwitchChangeKeepsTheDebt) {
  uint16_t stored = POWER_CHOSEN | POWER_SW_LNA_OFF | POWER_LNA_RESTORE;
  ASSERT_TRUE(powerSetProfile("off", POWER_FAMILY_ESP32, &stored));
  EXPECT_TRUE(stored & POWER_LNA_RESTORE) << "or the amplifier would stay off for good";
  ASSERT_EQ(0, powerSetSwitch("gps", "on", POWER_FAMILY_ESP32, &stored));
  EXPECT_TRUE(stored & POWER_LNA_RESTORE);
  ASSERT_EQ(0, powerSetSwitch("rx", "on", POWER_FAMILY_ESP32, &stored));
  EXPECT_TRUE(stored & POWER_LNA_RESTORE);
  EXPECT_EQ(POWER_CUSTOM, powerProfileOf(stored, POWER_FAMILY_ESP32)) << "the debt is no switch and does not change what is shown beyond the switches";
}

TEST(PowerLna, TheDebtIsNotASwitch) {
  uint16_t stored = powerProfileWord(POWER_RECOMMENDED, POWER_FAMILY_ESP32) | POWER_CHOSEN | POWER_LNA_RESTORE;
  EXPECT_EQ(POWER_RECOMMENDED, powerProfileOf(stored, POWER_FAMILY_ESP32));
  EXPECT_EQ(0, powerSwitches(stored, POWER_FAMILY_ESP32) & POWER_LNA_RESTORE);
}

TEST(PowerEsp32, NothingInForceLeavesTheChipAsItWas) {
  PowerEsp32Plan p = powerEsp32Plan(0, true, 240);
  EXPECT_EQ(240, p.max_mhz);
  EXPECT_EQ(240, p.min_mhz);
  EXPECT_FALSE(p.light_sleep);
  EXPECT_FALSE(p.bt_modem_sleep);
  EXPECT_FALSE(p.yield_when_idle);
}

TEST(PowerEsp32, ScalingRunsBetweenTenAndEighty) {
  PowerEsp32Plan p = powerEsp32Plan(POWER_SW_CPU, false, 240);
  EXPECT_EQ(80, p.max_mhz);
  EXPECT_EQ(10, p.min_mhz);
  EXPECT_TRUE(p.yield_when_idle);
  EXPECT_FALSE(p.light_sleep);
}

TEST(PowerEsp32, ScalingNeverRaisesABoardThatRunsSlower) {
  PowerEsp32Plan p = powerEsp32Plan(POWER_SW_CPU, false, 40);
  EXPECT_EQ(40, p.max_mhz);
  EXPECT_EQ(10, p.min_mhz);
}

TEST(PowerEsp32, LightSleepOnlyWhereTheUsbIsTheChipsOwn) {
  EXPECT_TRUE(powerEsp32Plan(POWER_SW_LIGHT, true, 80).light_sleep);
  PowerEsp32Plan bridge = powerEsp32Plan(POWER_SW_LIGHT, false, 80);
  EXPECT_FALSE(bridge.light_sleep);
  EXPECT_FALSE(bridge.yield_when_idle) << "nothing to yield for";
  PowerEsp32Plan alone = powerEsp32Plan(POWER_SW_LIGHT, true, 80);
  EXPECT_EQ(80, alone.max_mhz);
  EXPECT_EQ(80, alone.min_mhz) << "light sleep without scaling leaves the speed alone";
  EXPECT_TRUE(alone.yield_when_idle);
}

TEST(PowerEsp32, BluetoothModemSleepIsItsOwnSwitch) {
  PowerEsp32Plan p = powerEsp32Plan(POWER_SW_BLE_SLEEP, true, 80);
  EXPECT_TRUE(p.bt_modem_sleep);
  EXPECT_FALSE(p.yield_when_idle);
  EXPECT_FALSE(powerEsp32Plan(POWER_SW_CPU | POWER_SW_LIGHT, true, 80).bt_modem_sleep);
}

TEST(PowerEsp32, APlanIsAppliedOnlyWhenItChanges) {
  PowerEsp32Plan a = powerEsp32Plan(POWER_SW_CPU, true, 240), b = powerEsp32Plan(POWER_SW_CPU | POWER_SW_GPS, true, 240);
  EXPECT_TRUE(powerEsp32PlanSame(a, b)) << "a switch the chip does not serve changes nothing";
  EXPECT_FALSE(powerEsp32PlanSame(a, powerEsp32Plan(POWER_SW_CPU | POWER_SW_LIGHT, true, 240)));
  EXPECT_FALSE(powerEsp32PlanSame(a, powerEsp32Plan(POWER_SW_CPU | POWER_SW_BLE_SLEEP, true, 240)));
  EXPECT_FALSE(powerEsp32PlanSame(a, powerEsp32Plan(0, true, 240)));
}

TEST(PowerInForce, AGpsTakingAFixHoldsTheSleepsOffLikeAPc) {
  uint16_t stored = powerProfileWord(POWER_EXTREME, POWER_FAMILY_ESP32) | POWER_CHOSEN;
  PowerConditions fixing = { false, false, false, true };
  uint16_t now = powerInForce(stored, POWER_FAMILY_ESP32, fixing);
  EXPECT_EQ(0, now & (POWER_SW_LIGHT | POWER_SW_IDLE));
  EXPECT_TRUE(now & POWER_SW_CPU) << "the rest stays";
  EXPECT_TRUE(now & POWER_SW_GPS);
}

TEST(PowerEsp32Idle, WithNobodyConnectedABoardWithAUsbBridgeSleepsToo) {
  PowerEsp32Plan p = powerEsp32Plan(POWER_SW_IDLE, false, 80, true);
  EXPECT_TRUE(p.light_sleep);
  EXPECT_TRUE(p.uart_wakeup) << "a serial byte must wake it";
  EXPECT_TRUE(p.yield_when_idle);
  EXPECT_EQ(POWER_REST_IDLE_MS, p.rest_ms);
}

TEST(PowerEsp32Idle, NotWhileSomebodyIsConnectedAndNotWithoutTheSwitch) {
  PowerEsp32Plan connected = powerEsp32Plan(POWER_SW_IDLE, false, 80, false);
  EXPECT_FALSE(connected.light_sleep);
  EXPECT_FALSE(connected.uart_wakeup);
  EXPECT_EQ(POWER_REST_MS, connected.rest_ms);
  PowerEsp32Plan no_switch = powerEsp32Plan(POWER_SW_CPU, false, 80, true);
  EXPECT_FALSE(no_switch.light_sleep);
  EXPECT_EQ(POWER_REST_MS, no_switch.rest_ms);
}

TEST(PowerEsp32Idle, OnABoardWhoseUsbIsTheChipsOwnNoUartWakeupIsNeeded) {
  PowerEsp32Plan p = powerEsp32Plan(POWER_SW_IDLE, true, 80, true);
  EXPECT_TRUE(p.light_sleep) << "idle alone, without the light switch, also sleeps";
  EXPECT_FALSE(p.uart_wakeup);
  EXPECT_FALSE(powerEsp32Plan(POWER_SW_LIGHT, true, 80, false).uart_wakeup);
}

TEST(PowerEsp32Idle, GoingIdleIsAChangeToApply) {
  PowerEsp32Plan before = powerEsp32Plan(POWER_SW_IDLE, false, 80, false), after = powerEsp32Plan(POWER_SW_IDLE, false, 80, true);
  EXPECT_FALSE(powerEsp32PlanSame(before, after));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
