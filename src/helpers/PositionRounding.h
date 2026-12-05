#pragma once
#include <stdint.h>
#include <math.h>

// Position privacy for a companion (lou-22; after MeshCore-Solo). Pure; pinned by
// test/test_position_rounding.
//
// MeshCore already lets the owner leave the position out of adverts and choose who may ask for
// it. What this adds is the middle: a position that says roughly where, not which house. The
// position is moved to the centre of a square of 100 m, 500 m or 1 km, always the same centre for
// the same square. Nothing random is added: noise averages out over many adverts and gives the
// true position back; a fixed centre does not.

#define POS_ROUND_OFF     0
#define POS_ROUND_100M    100
#define POS_ROUND_500M    500
#define POS_ROUND_1KM     1000

#define POS_METRES_PER_DEGREE  111320.0   // one degree of latitude; of longitude at the equator

// cos(latitude) for a column's width, from a table every 10 degrees with straight lines between:
// within 0.4 % of cos at every latitude a person stands on, and no trigonometry linked in. A
// cosf here brought 3.7 KB of the C library's single-precision trigonometry into boards that
// link no other (backlog L22-X7, X32). Symmetric in the sign of the latitude.
static inline double positionCosLatitude(double lat_deg) {
  static const float table[10] = {1.0f, 0.98481f, 0.93969f, 0.86603f, 0.76604f,
                                  0.64279f, 0.5f, 0.34202f, 0.17365f, 0.0f};
  double a = lat_deg < 0 ? -lat_deg : lat_deg;
  if (a >= 90.0) return 0.0;
  int i = (int)(a / 10.0);
  double f = (a - i * 10.0) / 10.0;
  return table[i] + (table[i + 1] - table[i]) * f;
}

static inline bool positionRoundingOk(uint32_t metres) {
  return metres == POS_ROUND_OFF || metres == POS_ROUND_100M || metres == POS_ROUND_500M || metres == POS_ROUND_1KM;
}

// Moves [lat], [lon] (degrees) to the centre of their square. No position (0, 0) stays no position.
static inline void roundPosition(uint16_t metres, double* lat, double* lon) {
  if (!positionRoundingOk(metres) || metres == POS_ROUND_OFF) return;
  if (*lat == 0.0 && *lon == 0.0) return;
  double lat_step = metres / POS_METRES_PER_DEGREE;
  double lat_centre = (floor(*lat / lat_step) + 0.5) * lat_step;
  // A degree of longitude shrinks towards the poles. The width is taken at the square's own
  // centre, so every position in the square gets the same columns.
  double shrink = positionCosLatitude(lat_centre);
  if (shrink < 0.01) shrink = 0.01;   // at the poles: columns 100 times wider than asked, never a division by zero
  double lon_step = lat_step / shrink;
  *lat = lat_centre;
  *lon = (floor(*lon / lon_step) + 0.5) * lon_step;
}

// Who gets the exact position in a telemetry answer. A contact the owner allowed by name gets it
// exact: that is a person chosen. When the owner lets everyone ask, everyone gets the rounded one.
static inline bool telemetryPositionRounded(uint16_t metres, bool allowed_to_everyone) {
  return metres != POS_ROUND_OFF && allowed_to_everyone;
}
