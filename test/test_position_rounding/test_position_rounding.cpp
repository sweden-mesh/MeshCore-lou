#include <gtest/gtest.h>
#include "helpers/PositionRounding.h"

// Invented places, none of them anybody's.
static const double LAT = 57.123456, LON = 14.654321;

static double metresApart(double lat1, double lon1, double lat2, double lon2) {
  double dy = (lat1 - lat2) * POS_METRES_PER_DEGREE;
  double dx = (lon1 - lon2) * POS_METRES_PER_DEGREE * cos(lat1 * 0.017453292519943295);
  return sqrt(dx * dx + dy * dy);
}

TEST(PositionRounding, OffLeavesThePositionAsItIs) {
  double lat = LAT, lon = LON;
  roundPosition(POS_ROUND_OFF, &lat, &lon);
  EXPECT_EQ(LAT, lat);
  EXPECT_EQ(LON, lon);
}

TEST(PositionRounding, OnlyTheThreeSizes) {
  EXPECT_TRUE(positionRoundingOk(0));
  EXPECT_TRUE(positionRoundingOk(100));
  EXPECT_TRUE(positionRoundingOk(500));
  EXPECT_TRUE(positionRoundingOk(1000));
  EXPECT_FALSE(positionRoundingOk(1));
  EXPECT_FALSE(positionRoundingOk(250));
  EXPECT_FALSE(positionRoundingOk(65536 + 100));
  double lat = LAT, lon = LON;
  roundPosition(250, &lat, &lon);
  EXPECT_EQ(LAT, lat) << "a size that is none of them changes nothing";
}

TEST(PositionRounding, ThePositionMovesAndNeverFartherThanHalfTheSquaresDiagonal) {
  for (uint16_t metres : { 100, 500, 1000 }) {
    double lat = LAT, lon = LON;
    roundPosition(metres, &lat, &lon);
    double moved = metresApart(LAT, LON, lat, lon);
    EXPECT_GT(moved, 0.0) << metres;
    EXPECT_LE(moved, metres * 0.7072) << metres;
  }
}

TEST(PositionRounding, EveryPositionInOneSquareGetsTheSameCentre) {
  double lat1 = LAT, lon1 = LON;
  roundPosition(500, &lat1, &lon1);
  // 30 m away in each direction from the centre is inside the same 500 m square
  double lat2 = lat1 + 30.0 / POS_METRES_PER_DEGREE, lon2 = lon1 - 30.0 / POS_METRES_PER_DEGREE;
  roundPosition(500, &lat2, &lon2);
  EXPECT_DOUBLE_EQ(lat1, lat2);
  EXPECT_DOUBLE_EQ(lon1, lon2);
}

TEST(PositionRounding, ItIsTheCentreOfTheSquareNotACorner) {
  double step = 1000.0 / POS_METRES_PER_DEGREE;
  double row = floor(57.1 / step);
  double lat = row * step + 0.0000001, lon = LON;   // just inside the square's southern edge
  roundPosition(1000, &lat, &lon);
  EXPECT_NEAR((row + 0.5) * step, lat, 1e-9);
}

TEST(PositionRounding, RoundingARoundedPositionChangesNothing) {
  double lat = LAT, lon = LON;
  roundPosition(1000, &lat, &lon);
  double lat2 = lat, lon2 = lon;
  roundPosition(1000, &lat2, &lon2);
  EXPECT_DOUBLE_EQ(lat, lat2);
  EXPECT_DOUBLE_EQ(lon, lon2);
}

TEST(PositionRounding, TheNextSquareHasAnotherCentreOneSquareAway) {
  double lat1 = LAT, lon1 = LON;
  roundPosition(100, &lat1, &lon1);
  double lat2 = lat1 + 100.0 / POS_METRES_PER_DEGREE, lon2 = lon1;
  roundPosition(100, &lat2, &lon2);
  EXPECT_NEAR(100.0, (lat2 - lat1) * POS_METRES_PER_DEGREE, 0.001);
  // the columns of that row are a little narrower, so its centre may sit up to half a square aside
  EXPECT_LE(metresApart(lat1, lon1, lat2, lon2), 112.0);
}

TEST(PositionRounding, TheSquareIsAsWideAsItIsHighAlsoFarNorth) {
  // at 68 degrees north a degree of longitude is 0.37 of one at the equator
  double lat1 = 68.4, lon1 = 20.2;
  roundPosition(1000, &lat1, &lon1);
  double lat2 = lat1, lon2 = lon1 + 1000.0 / (POS_METRES_PER_DEGREE * cos(lat1 * 0.017453292519943295));
  roundPosition(1000, &lat2, &lon2);
  EXPECT_NEAR(1000.0, metresApart(lat1, lon1, lat2, lon2), 5.0);
}

TEST(PositionRounding, SouthAndWestOfZeroWorkTheSame) {
  double lat = -33.9, lon = -70.6;
  roundPosition(500, &lat, &lon);
  double moved = metresApart(-33.9, -70.6, lat, lon);
  EXPECT_GT(moved, 0.0);
  EXPECT_LE(moved, 500 * 0.7072);
}

TEST(PositionRounding, NoPositionStaysNoPosition) {
  double lat = 0.0, lon = 0.0;
  roundPosition(1000, &lat, &lon);
  EXPECT_EQ(0.0, lat) << "0, 0 is how MeshCore says it has no position";
  EXPECT_EQ(0.0, lon);
}

TEST(PositionRounding, AtThePoleNothingIsDividedByZero) {
  double lat = 89.9999, lon = 10.0;
  roundPosition(1000, &lat, &lon);
  EXPECT_TRUE(std::isfinite(lat));
  EXPECT_TRUE(std::isfinite(lon));
}

TEST(TelemetryPosition, AChosenContactGetsItExactAndEveryoneGetsItRounded) {
  EXPECT_TRUE(telemetryPositionRounded(500, true));
  EXPECT_FALSE(telemetryPositionRounded(500, false));
  EXPECT_FALSE(telemetryPositionRounded(POS_ROUND_OFF, true));
}

TEST(PositionCos, WithinAFewTenthsOfAPerCentOfCosAtEveryWholeDegree) {
  for (int d = -89; d <= 89; d++) {
    const double want = cos(d * 0.017453292519943295);
    EXPECT_NEAR(want, positionCosLatitude(d), 0.0040) << d << " degrees";
  }
  EXPECT_DOUBLE_EQ(1.0, positionCosLatitude(0));
  EXPECT_DOUBLE_EQ(0.0, positionCosLatitude(90));
  EXPECT_DOUBLE_EQ(0.0, positionCosLatitude(-95)) << "beyond the pole: no width, the caller's floor holds";
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
