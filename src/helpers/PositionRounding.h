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
  double shrink = cosf((float)(lat_centre * 0.017453292519943295));   // single precision is plenty for a width, and smaller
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
