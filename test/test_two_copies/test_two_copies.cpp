#include <gtest/gtest.h>
#include <algorithm>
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

TEST(WordInText, FoundAcrossPiecesAndNotWhenAbsent) {
  const char* text = "{companion:{auto_max:0,lou_pwr:0,lou_lowbatt:3400,tz_offset:1}}";
  for (int piece = 1; piece <= 64; piece++) {
    WordInText w("lou_lowbatt");
    for (int i = 0; i < (int)strlen(text); i += piece)
      w.feed((const uint8_t*)text + i, (int)std::min<size_t>(piece, strlen(text) - i));
    EXPECT_TRUE(w.seen) << "pieces of " << piece;
  }
  WordInText stock("lou_lowbatt");
  const char* stock_text = "{companion:{auto_max:0,lou_pwr:0,tz_offset:1}}";   // a near miss
  stock.feed((const uint8_t*)stock_text, (int)strlen(stock_text));
  EXPECT_FALSE(stock.seen);
  WordInText restart("lou_lowbatt");
  const char* t2 = "lou_lou_lowbatt";
  restart.feed((const uint8_t*)t2, (int)strlen(t2));
  EXPECT_TRUE(restart.seen) << "a partial match followed by the word";
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
