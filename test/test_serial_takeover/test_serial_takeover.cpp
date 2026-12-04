#include <gtest/gtest.h>
#include "helpers/SerialTakeover.h"

// Slots as a combined companion has them.
static const int BLE = 0, USB = 1, WIFI = 2;

TEST(SerialTakeover, NobodyIsThereAtStart) {
  SerialTakeover t;
  EXPECT_EQ(-1, t.active());
  t.seen(BLE, true, false);
  t.seen(USB, false, true);   // a serial port always says connected: that alone is nobody
  EXPECT_EQ(-1, t.active());
  EXPECT_FALSE(t.isActive(USB));
  EXPECT_FALSE(t.isActive(-1));
}

TEST(SerialTakeover, APhoneThatConnectsIsTalkedTo) {
  SerialTakeover t;
  t.seen(BLE, true, false);
  t.seen(BLE, true, true);
  EXPECT_EQ(BLE, t.active());
  t.seen(BLE, true, true);    // staying connected changes nothing
  EXPECT_EQ(BLE, t.active());
}

TEST(SerialTakeover, APhoneThatLeavesIsNobody) {
  SerialTakeover t;
  t.seen(BLE, true, true);
  t.seen(BLE, true, false);
  EXPECT_EQ(-1, t.active());
}

TEST(SerialTakeover, AFrameOnUsbTakesOverFromThePhone) {
  SerialTakeover t;
  t.seen(BLE, true, true);
  t.frameFrom(USB);
  EXPECT_EQ(USB, t.active());
  t.seen(BLE, true, true);    // the phone is still linked, and no longer the one
  EXPECT_EQ(USB, t.active());
}

TEST(SerialTakeover, ThePhoneTakesBackByTalking) {
  SerialTakeover t;
  t.seen(BLE, true, true);
  t.frameFrom(USB);
  t.frameFrom(BLE);
  EXPECT_EQ(BLE, t.active());
}

TEST(SerialTakeover, ThePhoneTakesBackByConnectingAgain) {
  SerialTakeover t;
  t.frameFrom(USB);
  t.seen(BLE, true, false);
  EXPECT_EQ(USB, t.active());
  t.seen(BLE, true, true);
  EXPECT_EQ(BLE, t.active());
}

TEST(SerialTakeover, APhoneLeavingWhileUsbIsTheOneChangesNothing) {
  SerialTakeover t;
  t.seen(BLE, true, true);
  t.frameFrom(USB);
  t.seen(BLE, true, false);
  EXPECT_EQ(USB, t.active());
}

TEST(SerialTakeover, UsbStaysTheOneUntilAnotherTakesOver) {
  SerialTakeover t;
  t.frameFrom(USB);
  for (int i = 0; i < 100; i++) t.seen(USB, false, true);
  EXPECT_EQ(USB, t.active());
  t.seen(WIFI, true, true);
  EXPECT_EQ(WIFI, t.active());
}

TEST(SerialTakeover, AConnectionSwitchedOffIsNobody) {
  SerialTakeover t;
  t.seen(WIFI, true, true);
  t.gone(WIFI);
  EXPECT_EQ(-1, t.active());
  t.seen(WIFI, true, true);   // and it can come back
  EXPECT_EQ(WIFI, t.active());
  t.frameFrom(USB);
  t.gone(WIFI);               // switching off another one leaves the active one alone
  EXPECT_EQ(USB, t.active());
}

TEST(SerialTakeover, SlotsOutOfRangeAreIgnored) {
  SerialTakeover t;
  t.frameFrom(SERIAL_TAKEOVER_MAX);
  t.frameFrom(-1);
  t.seen(SERIAL_TAKEOVER_MAX, true, true);
  t.gone(SERIAL_TAKEOVER_MAX);
  EXPECT_EQ(-1, t.active());
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
