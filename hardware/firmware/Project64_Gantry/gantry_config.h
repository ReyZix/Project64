#pragma once

// ESP32-WROOM-32 with STEP/DIR drivers and an active-high magnet switch.
// Enter the measured values and verify both Y motors move together before arming.
constexpr bool kHardwareConfigured = false;
constexpr float kXStepsPerSquare = 0;
constexpr float kYStepsPerSquare = 0;
constexpr float kSquareSizeMm = 50;
constexpr float kJogDistanceMm = 2;
constexpr float kLongJogDistanceMm = 50.8f;
constexpr float kLargestPieceRadiusMm = 18; // Measure the widest base.
constexpr bool kHaveSideLanes = false;     // Enable only with both graveyards and transit lanes.
constexpr bool kHaveBoardHall = false;     // Manual piece detection during the USB bench test.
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

constexpr bool kHaveBenchMagnet = false;  // Enable after wiring the coil switch.
constexpr unsigned kBenchMagnetPulseMs = 1000;
constexpr bool kHaveBenchServo = false;   // Positional RC servo, powered separately.
constexpr int kServoPin = 18;
constexpr unsigned kServoMinUs = 1400;
constexpr unsigned kServoCenterUs = 1500;
constexpr unsigned kServoMaxUs = 1600;
constexpr unsigned kServoStrokeStartUs = 0; // Set both endpoints after measuring linkage travel.
constexpr unsigned kServoStrokeEndUs = 0;

static_assert(kSquareSizeMm > 0, "Set a positive square size.");
static_assert(kBenchMagnetPulseMs > 0 && kBenchMagnetPulseMs <= kMagnetTimeoutMs,
              "Bench magnet pulse must fit the configured coil limit.");
static_assert(kServoMinUs > 0 && kServoMinUs <= kServoCenterUs && kServoCenterUs <= kServoMaxUs &&
              kServoMaxUs < 20000, "Servo pulse limits must fit the 50 Hz period.");
static_assert((kServoStrokeStartUs == 0 && kServoStrokeEndUs == 0) ||
              (kServoMinUs <= kServoStrokeStartUs && kServoStrokeStartUs <= kServoMaxUs &&
               kServoMinUs <= kServoStrokeEndUs && kServoStrokeEndUs <= kServoMaxUs &&
               kServoStrokeStartUs != kServoStrokeEndUs),
              "Set two distinct servo stroke endpoints within the calibrated pulse limits.");
