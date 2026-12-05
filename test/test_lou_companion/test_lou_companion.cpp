#include <gtest/gtest.h>
#include <string>
#include "helpers/LouCompanion.h"

static LouStatus plain(PowerFamily family = POWER_FAMILY_ESP32) {
  LouStatus s;
  s.family = family;
  s.power_stored = 0;
  s.pm_supported = true;
  s.wifi_active = s.usb_host = s.gps_fixing = s.repeating = false;
  s.region_state = 0;
  s.region_named = false;
  s.lowbatt_mv = 3300;
  s.has = "power,lowbatt,region,usb";
  return s;
}

static std::string line(const LouStatus& s) {
  char buf[166];
  louStatusLine(s, buf, sizeof(buf));
  return buf;
}

TEST(LouLine, AnUntouchedEsp32Companion) {
  EXPECT_EQ("lou=1 chip=esp32 has=power,lowbatt,region,usb power=off pm=1 held=- region=learning lowbatt=3300",
            line(plain()));
}

TEST(LouLine, AnNrf52HasNoPmKey) {
  EXPECT_EQ("lou=1 chip=nrf52 has=power,lowbatt,region,usb power=off held=- region=learning lowbatt=3300",
            line(plain(POWER_FAMILY_NRF52)));
}

TEST(LouLine, TheProfileIsNamed) {
  LouStatus s = plain();
  powerSetProfile("recommended", s.family, &s.power_stored);
  EXPECT_NE(std::string::npos, line(s).find(" power=recommended "));
  powerSetSwitch("gps", "on", s.family, &s.power_stored);
  EXPECT_NE(std::string::npos, line(s).find(" power=custom "));
}

TEST(LouLine, ACoreWithoutPowerManagementSaysSo) {
  LouStatus s = plain();
  s.pm_supported = false;
  EXPECT_NE(std::string::npos, line(s).find(" pm=0 "));
}

TEST(LouLine, TheRegionWord) {
  EXPECT_STREQ("learning", louRegionWord(0, false)) << "an untouched radio learns";
  EXPECT_STREQ("pinned", louRegionWord(0, true));
  EXPECT_STREQ("learned", louRegionWord(1, true)) << "learning, and a region already heard";
  EXPECT_STREQ("learning", louRegionWord(1, false));
  EXPECT_STREQ("off", louRegionWord(2, false));
  EXPECT_STREQ("off", louRegionWord(2, true));
}

TEST(LouLine, LowBatteryOffIsZero) {
  LouStatus s = plain();
  s.lowbatt_mv = 0;
  EXPECT_NE(std::string::npos, line(s).find(" lowbatt=0"));
}

TEST(LouHeld, NothingIsHeldWhenNothingIsSwitchedOn) {
  LouStatus s = plain();
  s.wifi_active = s.usb_host = s.gps_fixing = s.repeating = true;
  char held[24];
  louHeldWords(s, held, sizeof(held));
  EXPECT_STREQ("-", held) << "a reason that holds nothing back is not shown";
}

TEST(LouHeld, WifiHoldsAnythingThatIsOn) {
  LouStatus s = plain();
  powerSetSwitch("cpu", "on", s.family, &s.power_stored);
  s.wifi_active = true;
  char held[24];
  louHeldWords(s, held, sizeof(held));
  EXPECT_STREQ("wifi", held);
}

TEST(LouHeld, UsbAndGpsHoldOnlyTheSleeps) {
  LouStatus s = plain();
  powerSetSwitch("cpu", "on", s.family, &s.power_stored);
  s.usb_host = s.gps_fixing = true;
  char held[24];
  louHeldWords(s, held, sizeof(held));
  EXPECT_STREQ("-", held) << "scaling goes on with a PC attached";
  powerSetSwitch("light", "on", s.family, &s.power_stored);
  louHeldWords(s, held, sizeof(held));
  EXPECT_STREQ("usb+gps", held);
}

TEST(LouHeld, RepeatingHoldsOnlyRxSleep) {
  LouStatus s = plain(POWER_FAMILY_NRF52);
  powerSetSwitch("idle", "on", s.family, &s.power_stored);
  s.repeating = true;
  char held[24];
  louHeldWords(s, held, sizeof(held));
  EXPECT_STREQ("-", held);
  powerSetSwitch("rx", "on", s.family, &s.power_stored);
  louHeldWords(s, held, sizeof(held));
  EXPECT_STREQ("repeat", held);
}

TEST(LouHeld, EveryReasonAtOnceFits) {
  LouStatus s = plain();
  powerSetProfile("extreme", s.family, &s.power_stored);
  s.wifi_active = s.usb_host = s.gps_fixing = s.repeating = true;
  char held[24];
  louHeldWords(s, held, sizeof(held));
  EXPECT_STREQ("wifi+usb+gps+repeat", held);
}

TEST(LouLine, TheLongestLineFitsTheConsoleFramesReply) {
  LouStatus s = plain();
  s.has = "power,lowbatt,region,usb,block,privacy,sos,quiet,resend";
  powerSetProfile("recommended", s.family, &s.power_stored);
  s.wifi_active = s.usb_host = s.gps_fixing = s.repeating = true;
  powerSetSwitch("rx", "deep", s.family, &s.power_stored);
  s.region_state = 1;
  EXPECT_LT(line(s).size(), 165u) << "the companion's reply buffer is 166 bytes";
}

TEST(LouLine, AShortBufferIsCutAndStillEnds) {
  char buf[20];
  memset(buf, 'x', sizeof(buf));
  int n = louStatusLine(plain(), buf, sizeof(buf));
  EXPECT_EQ(19, n);
  EXPECT_EQ(0, buf[19]);
  EXPECT_EQ(0, louStatusLine(plain(), buf, 0));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
