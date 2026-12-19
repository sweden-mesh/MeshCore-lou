// Host tests for OtaUpdateMode.h: when the manifest is read only in update mode, the trigger
// that starts it, its deadline and the result it leaves for the owner. main() is
// test_ota_auto.cpp's.
#include <gtest/gtest.h>
#include "helpers/OtaUpdateMode.h"

TEST(OtaUpdateMode, NoManifestFetchBesideTwoSessionsWithoutPsram) {
  EXPECT_TRUE(otaDryRunNeedsUpdateMode(false, 2));
  EXPECT_TRUE(otaDryRunNeedsUpdateMode(false, 3));
  EXPECT_FALSE(otaDryRunNeedsUpdateMode(false, 1));    // one session leaves room
  EXPECT_FALSE(otaDryRunNeedsUpdateMode(false, 0));
  EXPECT_FALSE(otaDryRunNeedsUpdateMode(true, 2));     // PSRAM takes the sessions' buffers
  EXPECT_FALSE(otaDryRunNeedsUpdateMode(true, 5));
}
