#pragma once

// ESP32-WROOM-32 with STEP/DIR drivers and an active-high magnet switch.
// Enter the measured values and verify both Y motors move together before arming.
constexpr bool kHardwareConfigured = false;
constexpr float kXStepsPerSquare = 0;
constexpr float kYStepsPerSquare = 0;
constexpr float kSquareSizeMm = 50;
constexpr float kJogDistanceMm = 2;
constexpr float kLargestPieceRadiusMm = 18; // Measure the widest base.
constexpr bool kHaveSideLanes = false;     // Enable only with both graveyards and transit lanes.
constexpr bool kHaveDestinationHall = false;
constexpr int kHallE2 = 34;
constexpr int kHallE3 = 35;
constexpr unsigned kHallSettleMs = 20;
constexpr int kHallWindowSteps = 30; // Calibrate around each marked square center.

// Allow the driver to settle, then ramp between these pulse intervals.
constexpr unsigned kStartStepUs = 3500;
constexpr unsigned kTravelStepUs = 1200;
constexpr unsigned kCarryStepUs = 1800;
constexpr unsigned kRampSteps = 250;
constexpr unsigned kMagnetSettleMs = 120;
constexpr unsigned kMoveTimeoutMs = 170000;
constexpr unsigned kMagnetTimeoutMs = 20000; // Check the coil's duty rating.
static_assert(kRampSteps > 0 && kStartStepUs >= kTravelStepUs && kStartStepUs >= kCarryStepUs,
              "Ramp must start at a pulse interval at least as long as cruise.");

struct MotorPins {
  int step;
  int direction;
  int enable;
  bool invert;
};
constexpr MotorPins kX{14, 19, 13, false}; // Verify the new X wiring.
constexpr MotorPins kYLeft{25, 26, 32, false};
constexpr MotorPins kYRight{23, 27, 33, false};
constexpr int kMagnetPin = 21;
