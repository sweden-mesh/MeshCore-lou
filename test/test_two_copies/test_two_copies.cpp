#include <gtest/gtest.h>
#include <string.h>
#include "helpers/TwoCopies.h"

TEST(TwoCopies, BothSoundAndAlikeNothingIsWritten) {
  EXPECT_EQ(TWO_COPIES_USE_FIRST, twoCopies(true, true, true));
}

TEST(TwoCopies, ASoundFirstCopyIsTheTruthAndTheSecondFollows) {
  EXPECT_EQ(TWO_COPIES_REFRESH_SECOND, twoCopies(true, false, false)) << "no second copy yet, or a damaged one";
  EXPECT_EQ(TWO_COPIES_REFRESH_SECOND, twoCopies(true, true, false)) << "the owner changed it since the last start";
  EXPECT_EQ(TWO_COPIES_REFRESH_SECOND, twoCopies(true, false, true));
}

TEST(TwoCopies, ABadFirstCopyComesBackFromASoundSecond) {
  EXPECT_EQ(TWO_COPIES_RESTORE_FIRST, twoCopies(false, true, false));
  EXPECT_EQ(TWO_COPIES_RESTORE_FIRST, twoCopies(false, true, true));
}

TEST(TwoCopies, WithBothBadThereIsNothingToRestore) {
  EXPECT_EQ(TWO_COPIES_NOTHING, twoCopies(false, false, false));
  EXPECT_EQ(TWO_COPIES_NOTHING, twoCopies(false, false, true));
}

TEST(TwoCopies, ASoundFirstCopyIsNeverOverwritten) {
  for (bool second : { false, true }) {
    for (bool alike : { false, true }) {
      EXPECT_NE(TWO_COPIES_RESTORE_FIRST, twoCopies(true, second, alike));
    }
  }
}

TEST(KeyBytes, ErasedFlashAndACutOffFileAreNoKey) {
  uint8_t key[32];
  memset(key, 0xFF, sizeof(key));
  EXPECT_FALSE(keyBytesPlausible(key, sizeof(key)));
  memset(key, 0x00, sizeof(key));
  EXPECT_FALSE(keyBytesPlausible(key, sizeof(key)));
  EXPECT_FALSE(keyBytesPlausible(key, 0));
}

TEST(KeyBytes, AnythingElseMayBeAKey) {
  uint8_t key[32];
  memset(key, 0x00, sizeof(key));
  key[31] = 1;
  EXPECT_TRUE(keyBytesPlausible(key, sizeof(key)));
  memset(key, 0xFF, sizeof(key));
  key[0] = 0xFE;
  EXPECT_TRUE(keyBytesPlausible(key, sizeof(key)));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
