#include <gtest/gtest.h>
#include <string>
#include "helpers/BlockList.h"

// Invented keys: bytes that count up from a first byte.
static void key(uint8_t first, uint8_t out[32]) { for (int i = 0; i < 32; i++) out[i] = (uint8_t)(first + i); }

TEST(BlockList, AnEmptyListBlocksNobody) {
  BlockList list;
  uint8_t k[32];
  key(0x10, k);
  EXPECT_EQ(0, list.count());
  EXPECT_FALSE(list.blocksKey(k, 32));
  EXPECT_FALSE(list.blocksGroupText("Ada: hello"));
}

TEST(BlockList, AKeyBlocksThePrivateMessagesOfTheContactItBelongsTo) {
  BlockList list;
  uint8_t k[32], other[32];
  key(0x10, k);
  key(0x80, other);
  ASSERT_EQ(0, list.add(BLOCK_KIND_KEY, k, 6)) << "the six bytes an app shows are enough";
  EXPECT_TRUE(list.blocksKey(k, 32));
  EXPECT_FALSE(list.blocksKey(other, 32));
  EXPECT_FALSE(list.blocksGroupText("Ada: hello")) << "a key says nothing about a name";
}

TEST(BlockList, AWholeKeyBlocksOnlyThatKey) {
  BlockList list;
  uint8_t k[32], near[32];
  key(0x10, k);
  key(0x10, near);
  near[31] ^= 1;
  ASSERT_EQ(0, list.add(BLOCK_KIND_KEY, k, 32));
  EXPECT_TRUE(list.blocksKey(k, 32));
  EXPECT_FALSE(list.blocksKey(near, 32));
  EXPECT_FALSE(list.blocksKey(k, 6)) << "less of a key than the entry holds cannot be judged by it";
}

TEST(BlockList, ANameBlocksGroupMessagesWrittenUnderIt) {
  BlockList list;
  ASSERT_EQ(0, list.addName("Ada"));
  EXPECT_TRUE(list.blocksGroupText("Ada: hello"));
  EXPECT_TRUE(list.blocksGroupText("Ada: "));
  EXPECT_FALSE(list.blocksGroupText("Adam: hello")) << "another name that starts the same";
  EXPECT_FALSE(list.blocksGroupText("ada: hello")) << "exactly as written";
  EXPECT_FALSE(list.blocksGroupText("Bo: Ada: hello")) << "only the name in front";
  EXPECT_FALSE(list.blocksGroupText("hello there")) << "a text with no name is nobody's";
  EXPECT_FALSE(list.blocksGroupText(": hello"));
  EXPECT_FALSE(list.blocksGroupText("Ada:hello")) << "MeshCore writes a colon and a space";
}

TEST(BlockList, ANameMayHaveSpacesAndOtherLetters) {
  BlockList list;
  ASSERT_EQ(0, list.addName("Sjöstugan nord 🏡"));
  EXPECT_TRUE(list.blocksGroupText("Sjöstugan nord 🏡: hej"));
}

TEST(BlockList, WhatCannotBeAnEntry) {
  BlockList list;
  uint8_t k[40];
  memset(k, 7, sizeof(k));
  EXPECT_EQ(3, list.add(BLOCK_KIND_KEY, k, 5)) << "five bytes fit too many radios";
  EXPECT_EQ(3, list.add(BLOCK_KIND_KEY, k, 33));
  EXPECT_EQ(3, list.addName(""));
  EXPECT_EQ(3, list.addName("123456789012345678901234567890123")) << "33 bytes";
  EXPECT_EQ(3, list.add(0, k, 8));
  EXPECT_EQ(3, list.add(9, k, 8));
  EXPECT_EQ(0, list.count());
}

TEST(BlockList, TheSameSenderIsNotListedTwice) {
  BlockList list;
  EXPECT_EQ(0, list.addName("Ada"));
  EXPECT_EQ(1, list.addName("Ada"));
  EXPECT_EQ(1, list.count());
}

TEST(BlockList, EightFitAndTheNinthIsRefused) {
  BlockList list;
  for (int i = 0; i < 8; i++) {
    char name[8];
    snprintf(name, sizeof(name), "n%d", i);
    EXPECT_EQ(0, list.addName(name));
  }
  EXPECT_EQ(2, list.addName("one more"));
  EXPECT_EQ(8, list.count());
  EXPECT_TRUE(list.blocksGroupText("n7: hi"));
}

TEST(BlockList, RemovingOneFreesItsPlaceAndKeepsTheOthers) {
  BlockList list;
  list.addName("Ada");
  list.addName("Bo");
  list.addName("Cy");
  ASSERT_TRUE(list.remove(1));
  EXPECT_FALSE(list.blocksGroupText("Bo: hi"));
  EXPECT_TRUE(list.blocksGroupText("Ada: hi"));
  EXPECT_TRUE(list.blocksGroupText("Cy: hi"));
  EXPECT_EQ(2, list.count());
  EXPECT_FALSE(list.remove(2)) << "there is no third any more";
  EXPECT_EQ(0, list.addName("Di"));
  EXPECT_EQ(3, list.count());
}

TEST(BlockList, TheEntriesAreCountedInOrder) {
  BlockList list;
  list.addName("Ada");
  list.addName("Bo");
  list.remove(0);
  ASSERT_NE(nullptr, list.at(0));
  EXPECT_EQ(0, memcmp(list.at(0)->data, "Bo", 2));
  EXPECT_EQ(nullptr, list.at(1));
}

TEST(BlockFile, AListComesBackFromItsFileAsItWas) {
  BlockList list;
  uint8_t k[32];
  key(0x42, k);
  list.addName("Ada");
  list.add(BLOCK_KIND_KEY, k, 6);
  uint8_t file[BLOCK_FILE_LEN];
  list.toBytes(file);
  BlockList back;
  ASSERT_TRUE(back.fromBytes(file, sizeof(file)));
  EXPECT_EQ(2, back.count());
  EXPECT_TRUE(back.blocksGroupText("Ada: hi"));
  EXPECT_TRUE(back.blocksKey(k, 32));
}

TEST(BlockFile, AnythingElseIsAnEmptyList) {
  BlockList list;
  list.addName("Ada");
  uint8_t file[BLOCK_FILE_LEN];
  list.toBytes(file);
  BlockList back;
  back.addName("left over");
  EXPECT_FALSE(back.fromBytes(file, sizeof(file) - 1));
  EXPECT_EQ(0, back.count()) << "a refused file leaves nothing behind";
  file[2] = BLOCK_FILE_VERSION + 1;
  EXPECT_FALSE(back.fromBytes(file, sizeof(file)));
  file[2] = BLOCK_FILE_VERSION;
  file[0] = 'X';
  EXPECT_FALSE(back.fromBytes(file, sizeof(file)));
}

TEST(BlockFile, ASlotThatMakesNoSenseIsLeftEmpty) {
  BlockList list;
  list.addName("Ada");
  list.addName("Bo");
  uint8_t file[BLOCK_FILE_LEN];
  list.toBytes(file);
  file[3 + 1] = 200;   // the first slot's length, past its 32 bytes
  BlockList back;
  ASSERT_TRUE(back.fromBytes(file, sizeof(file)));
  EXPECT_EQ(1, back.count());
  EXPECT_TRUE(back.blocksGroupText("Bo: hi"));
}

TEST(BlockWords, AKeyTypedAsHex) {
  uint8_t out[32];
  EXPECT_EQ(6, blockHexToBytes("0a1B2c3D4e5F", out, 32));
  EXPECT_EQ(0x0a, out[0]);
  EXPECT_EQ(0x5f, out[5]);
  EXPECT_EQ(-1, blockHexToBytes("0a1", out, 32)) << "half a byte";
  EXPECT_EQ(-1, blockHexToBytes("0g", out, 32));
  EXPECT_EQ(-1, blockHexToBytes("", out, 32));
  EXPECT_EQ(-1, blockHexToBytes("00112233", out, 3)) << "does not fit";
}

TEST(BlockWords, AnEntryAsTheConsoleShowsIt) {
  BlockList list;
  uint8_t k[32];
  key(0x0a, k);
  list.add(BLOCK_KIND_KEY, k, 6);
  list.addName("Ada B");
  char line[64];
  blockFormat(0, *list.at(0), line, sizeof(line));
  EXPECT_STREQ("0 key 0a0b0c0d0e0f", line);
  blockFormat(1, *list.at(1), line, sizeof(line));
  EXPECT_STREQ("1 name Ada B", line);
  char tiny[8];
  blockFormat(1, *list.at(1), tiny, sizeof(tiny));
  EXPECT_EQ(0, tiny[7]);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
