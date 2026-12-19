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

TEST(OtaUpdateMode, TheHeapGoesIntoTheReplyWhenItFitsWhole) {
  char reply[160] = "ERR: manifest HTTP -1";
  otaHeapAppend(reply, sizeof(reply), 41200, 16372);
  EXPECT_STREQ("ERR: manifest HTTP -1, largest block 16372 B of 41200 B free", reply);

  char small[32] = "ERR: manifest HTTP -1";          // no room: the reply stays as it was
  otaHeapAppend(small, sizeof(small), 41200, 16372);
  EXPECT_STREQ("ERR: manifest HTTP -1", small);

  char exact[61] = "ERR: manifest HTTP -1";          // 60 characters and the NUL: it fits
  otaHeapAppend(exact, sizeof(exact), 41200, 16372);
  EXPECT_EQ(60u, strlen(exact));
  char tight[60] = "ERR: manifest HTTP -1";          // one short: unchanged, never cut
  otaHeapAppend(tight, sizeof(tight), 41200, 16372);
  EXPECT_STREQ("ERR: manifest HTTP -1", tight);

  otaHeapAppend(NULL, 160, 1, 1);
  otaHeapAppend(reply, 0, 1, 1);
}
