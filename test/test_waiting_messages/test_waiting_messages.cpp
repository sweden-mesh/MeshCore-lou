#include <gtest/gtest.h>
#include <vector>
#include "helpers/WaitingMessages.h"

// A queue as the companion keeps it, driven the way MyMesh drives it.
struct Radio {
  std::vector<int> queue;       // message numbers, oldest first
  QueueHandover handover;
  bool link_up = true;
  std::vector<int> app_got;     // what reached the app

  // The app's "next message, please". Returns the message handed out, or 0 for "no more".
  int sync(bool write_ok = true) {
    if (handover.appAsksNext() && !queue.empty()) queue.erase(queue.begin());
    if (queue.empty()) return 0;
    handover.served(write_ok);
    if (write_ok && link_up) app_got.push_back(queue.front());
    return write_ok ? queue.front() : -1;
  }
};

TEST(Handover, AMessageLeavesTheQueueWhenTheAppAsksForTheNext) {
  Radio r;
  r.queue = { 1, 2 };
  EXPECT_EQ(1, r.sync());
  EXPECT_EQ(2u, r.queue.size()) << "still there: the app has not said it arrived";
  EXPECT_EQ(2, r.sync());
  EXPECT_EQ(1u, r.queue.size());
  EXPECT_EQ(0, r.sync());
  EXPECT_TRUE(r.queue.empty());
  EXPECT_EQ((std::vector<int>{ 1, 2 }), r.app_got);
}

TEST(Handover, ALinkThatDropsMidFetchLosesNothing) {
  Radio r;
  r.queue = { 1, 2, 3 };
  EXPECT_EQ(1, r.sync());
  r.link_up = false;
  EXPECT_EQ(2, r.sync()) << "written into a link that is going down";
  r.handover.linkLost();
  r.link_up = true;
  EXPECT_EQ(2, r.sync()) << "handed out again, not skipped";
  EXPECT_EQ(3, r.sync());
  EXPECT_EQ(0, r.sync());
  EXPECT_EQ((std::vector<int>{ 1, 2, 3 }), r.app_got);
}

TEST(Handover, AfterADropTheHeadIsNotTakenForArrived) {
  Radio r;
  r.queue = { 1, 2 };
  r.sync();
  r.handover.linkLost();
  EXPECT_EQ(1, r.sync()) << "the first ask after a drop removes nothing";
  EXPECT_EQ(2u, r.queue.size());
}

TEST(Handover, AWriteThatFailedIsNotTakenForArrived) {
  Radio r;
  r.queue = { 1, 2 };
  EXPECT_EQ(-1, r.sync(false));
  EXPECT_FALSE(r.handover.handed());
  EXPECT_EQ(1, r.sync()) << "the same message again";
  EXPECT_EQ(2, r.sync());
}

TEST(Handover, AnAppThatAsksOnAnEmptyQueueRemovesNothingLater) {
  Radio r;
  EXPECT_EQ(0, r.sync());
  r.queue = { 7 };
  EXPECT_EQ(7, r.sync());
  EXPECT_EQ(1u, r.queue.size());
}

TEST(Handover, AfterTheLastMessageArrivedANewOneIsNotTakenForArrived) {
  Radio r;
  r.queue = { 1 };
  EXPECT_EQ(1, r.sync());
  EXPECT_EQ(0, r.sync()) << "1 arrived; the queue is empty";
  r.queue = { 7 };                  // a message comes in later
  EXPECT_EQ(7, r.sync());
  EXPECT_EQ(1u, r.queue.size()) << "7 is handed out, not removed unseen";
  EXPECT_EQ(0, r.sync());
  EXPECT_EQ((std::vector<int>{ 1, 7 }), r.app_got);
}

TEST(Handover, WhenTheHandedOutHeadIsThrownOutToMakeRoomTheNewHeadIsNotRemoved) {
  Radio r;
  r.queue = { 1, 2 };
  r.sync();                         // 1 is handed out
  r.queue.erase(r.queue.begin());   // the queue was full: the oldest group message went
  r.handover.removed(0);
  EXPECT_EQ(2, r.sync()) << "2 was never handed out and must not be taken for arrived";
  EXPECT_EQ(1u, r.queue.size());
}

TEST(Handover, ThrowingOutAnotherMessageLeavesTheHeadHandedOut) {
  QueueHandover h;
  h.served(true);
  h.removed(3);
  EXPECT_TRUE(h.handed());
}

TEST(WaitingFile, TheHeaderNamesTheFileItsVersionAndTheCount) {
  uint8_t header[WAITING_HEADER_LEN];
  waitingHeader(header, 300);
  EXPECT_EQ('L', header[0]);
  EXPECT_EQ('W', header[1]);
  EXPECT_EQ(300, waitingHeaderCount(header));
  waitingHeader(header, 0);
  EXPECT_EQ(0, waitingHeaderCount(header));
}

TEST(WaitingFile, AnythingElseIsNoHeader) {
  uint8_t header[WAITING_HEADER_LEN];
  waitingHeader(header, 3);
  header[0] = 'X';
  EXPECT_EQ(-1, waitingHeaderCount(header));
  waitingHeader(header, 3);
  header[2] = WAITING_FILE_VERSION + 1;
  EXPECT_EQ(-1, waitingHeaderCount(header)) << "a later version is not guessed at";
}

TEST(WaitingFile, EverythingIsSavedWhenItFits) {
  uint8_t lens[] = { 50, 60, 70 };
  EXPECT_EQ(0, waitingFirstToSave(lens, 3));
  EXPECT_EQ(0, waitingFirstToSave(lens, 0));
}

TEST(WaitingFile, OverTheCapTheNewestAreKept) {
  uint8_t lens[] = { 100, 100, 100, 100 };
  // header 5, each record 101: three fit in 308, four need 409.
  EXPECT_EQ(1, waitingFirstToSave(lens, 4, 308));
  EXPECT_EQ(1, waitingFirstToSave(lens, 4, 408));
  EXPECT_EQ(0, waitingFirstToSave(lens, 4, 409));
  EXPECT_EQ(4, waitingFirstToSave(lens, 4, 100)) << "not even one fits: none is saved";
}

TEST(WaitingFile, AFullQueueOfLongMessagesStaysUnderTheCap) {
  std::vector<uint8_t> lens(256, 172);
  int first = waitingFirstToSave(lens.data(), 256);
  uint32_t bytes = WAITING_HEADER_LEN + (256 - first) * 173u;
  EXPECT_LE(bytes, (uint32_t)WAITING_FILE_CAP);
  EXPECT_GT(256 - first, 90) << "more than ninety long messages are kept";
}

TEST(WaitingFile, ARecordsLength) {
  EXPECT_FALSE(waitingLengthOk(0, 172));
  EXPECT_TRUE(waitingLengthOk(1, 172));
  EXPECT_TRUE(waitingLengthOk(172, 172));
  EXPECT_FALSE(waitingLengthOk(173, 172));
}

TEST(WaitingLazySave, OffNeverSaves) {
  WaitingLazySave w;
  w.changed(0, 0);
  EXPECT_FALSE(w.saveNow(10UL * 60000UL, 0));
}

TEST(WaitingLazySave, OnceAfterTheWaitAndOnlyWhenChanged) {
  WaitingLazySave w;
  EXPECT_FALSE(w.saveNow(0, 5)) << "nothing changed";
  w.changed(1000, 5);
  w.changed(2UL * 60000UL, 5);                       // rides along, does not move the wait
  EXPECT_FALSE(w.saveNow(5UL * 60000UL, 5)) << "4 min 59 s after the first change";
  EXPECT_TRUE(w.saveNow(5UL * 60000UL + 1000, 5));
  EXPECT_FALSE(w.saveNow(6UL * 60000UL, 5)) << "once per wait";
  w.changed(6UL * 60000UL, 5);
  EXPECT_FALSE(w.saveNow(10UL * 60000UL, 5));
  EXPECT_TRUE(w.saveNow(11UL * 60000UL, 5));
}

TEST(WaitingLazySave, AcrossTheMillisWrap) {
  WaitingLazySave w;
  w.changed(0xFFFFFFFFUL - 30000UL, 1);
  EXPECT_FALSE(w.saveNow(0xFFFFFFFFUL, 1));
  EXPECT_TRUE(w.saveNow(30001UL, 1));
}

TEST(WaitingLazySave, TheSettingIsOffOrOneToSixtyMinutes) {
  EXPECT_TRUE(waitingSaveSettingOk(0));
  EXPECT_TRUE(waitingSaveSettingOk(60));
  EXPECT_FALSE(waitingSaveSettingOk(61));
  EXPECT_FALSE(waitingSaveSettingOk(-1));
}

TEST(WaitingFile, AfterTheStartItIsEmptiedOnlyWhenItHeldSomethingAndTheLazySaveIsOff) {
  EXPECT_TRUE(waitingEmptyAfterLoad(3, 0)) << "read once, not given again at the next start";
  EXPECT_TRUE(waitingEmptyAfterLoad(-1, 0)) << "unreadable: written empty once";
  EXPECT_FALSE(waitingEmptyAfterLoad(0, 0)) << "already empty: no write at every start";
  EXPECT_FALSE(waitingEmptyAfterLoad(3, 5)) << "the lazy save keeps it as the fallback";
  EXPECT_FALSE(waitingEmptyAfterLoad(-1, 5));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
