#include <gtest/gtest.h>
#include <cmath>
#include "helpers/SosMessage.h"

static std::string alarm(bool has, double lat, double lon, int pct) {
  char out[SOS_TEXT_MAX];
  sosText(has, lat, lon, pct, out, sizeof(out));
  return out;
}

TEST(SosText, IsFieldMeshsTextToTheLetter) {
  EXPECT_EQ("!SOS 48.7758,9.1829 bat78%", alarm(true, 48.7758, 9.1829, 78));
  EXPECT_EQ("!SOS no GPS bat78%", alarm(false, 0, 0, 78));
}

TEST(SosText, FourDecimalsSouthAndWestToo) {
  EXPECT_EQ("!SOS -33.9000,-70.6123 bat5%", alarm(true, -33.9, -70.61234, 5));
}

TEST(SosText, APositionThatIsNoneIsNeverWritten) {
  EXPECT_EQ("!SOS no GPS bat50%", alarm(true, 0.0, 0.0, 50)) << "0, 0 is MeshCore's no position";
  EXPECT_EQ("!SOS no GPS bat50%", alarm(true, 91.0, 10.0, 50));
  EXPECT_EQ("!SOS no GPS bat50%", alarm(true, 10.0, 181.0, 50));
  EXPECT_EQ("!SOS no GPS bat50%", alarm(true, std::nan(""), 10.0, 50));
}

TEST(SosText, TheLongestFitsItsBuffer) {
  char out[SOS_TEXT_MAX];
  int n = sosText(true, -89.99999, -179.99999, 100, out, sizeof(out));
  EXPECT_LT(n, SOS_TEXT_MAX);
  EXPECT_EQ((int)strlen(out), n);
}

TEST(SosText, TheAllClearIsNoAlarmToAFieldMeshRadio) {
  char out[SOS_TEXT_MAX];
  sosAllClearText(64, out, sizeof(out));
  EXPECT_STREQ("!ALLCLEAR bat64%", out);
  EXPECT_EQ(nullptr, strstr(out, "!SOS")) << "FieldMesh sounds its alarm on any text with !SOS in it";
}

TEST(SosBattery, PercentBetweenEmptyAndFull) {
  EXPECT_EQ(0, sosBatteryPercent(3000, 3000, 4200));
  EXPECT_EQ(100, sosBatteryPercent(4200, 3000, 4200));
  EXPECT_EQ(50, sosBatteryPercent(3600, 3000, 4200));
  EXPECT_EQ(0, sosBatteryPercent(2500, 3000, 4200));
  EXPECT_EQ(100, sosBatteryPercent(5000, 3000, 4200));
  EXPECT_EQ(0, sosBatteryPercent(3600, 4200, 4200)) << "a board with no range";
}

TEST(SosPosition, AnAppHandsOverLatitudeCommaLongitude) {
  double lat = 0, lon = 0;
  ASSERT_TRUE(sosParsePosition("57.1234,14.5678", &lat, &lon));
  EXPECT_DOUBLE_EQ(57.1234, lat);
  EXPECT_DOUBLE_EQ(14.5678, lon);
  ASSERT_TRUE(sosParsePosition("-33.9,-70.6", &lat, &lon));
  EXPECT_DOUBLE_EQ(-33.9, lat);
  EXPECT_DOUBLE_EQ(-70.6, lon);
}

TEST(SosPosition, AnythingElseIsNoPosition) {
  double lat = 1, lon = 2;
  for (const char* bad : { "", "57.1", "57.1,", ",14.5", "57.1,14.5,3", "57.1 14.5", "north,east", "0,0",
                           "91,10", "10,181", "57.1,14.5x", "123456789012345678901,1" }) {
    EXPECT_FALSE(sosParsePosition(bad, &lat, &lon)) << "'" << bad << "'";
  }
  EXPECT_EQ(1, lat) << "a refused text changes nothing";
  EXPECT_EQ(2, lon);
}

TEST(SosLimiter, TheFirstAlarmGoesAtOnce) {
  SosLimiter limiter;
  EXPECT_EQ(0u, limiter.waitSeconds(0));
  EXPECT_EQ(0u, limiter.waitSeconds(123456));
}

TEST(SosLimiter, ASecondWithinTheMinuteWaits) {
  SosLimiter limiter;
  limiter.sent(1000);
  EXPECT_EQ(60u, limiter.waitSeconds(1000));
  EXPECT_EQ(60u, limiter.waitSeconds(1001)) << "rounded up: never 0 while it must wait";
  EXPECT_EQ(1u, limiter.waitSeconds(60999));
  EXPECT_EQ(0u, limiter.waitSeconds(61000));
  EXPECT_EQ(0u, limiter.waitSeconds(500000));
}

TEST(SosLimiter, AnAlarmSentAtTheClocksZeroStillCounts) {
  SosLimiter limiter;
  limiter.sent(0);
  EXPECT_EQ(60u, limiter.waitSeconds(0));
}

TEST(SosLimiter, TheMinuteIsRightAcrossTheClocksWrap) {
  SosLimiter limiter;
  limiter.sent(0xFFFFFF00u);
  EXPECT_GT(limiter.waitSeconds(0x00000100u), 0u);
  EXPECT_EQ(0u, limiter.waitSeconds(0xFFFFFF00u + 60000u));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
