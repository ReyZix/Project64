# Project64 gantry firmware

The native game validates screen, Stockfish, and Lichess moves and sends UCI text such as `e2e3` over the existing Project64 BLE service. The ESP32 tracks the physical board, plans the sequence, travels to the piece, turns on the electromagnet, carries the piece, and releases it. It reports Moving at the start and Idle when the whole sequence finishes. The game commits the move after the BLE write succeeds and it receives Moving followed by Idle.

Optional Hall sensors mark e2 and e3. During the final single-axis carry into either square, a fresh active-low transition pauses the steppers. A stable signal within the calibrated window finishes the segment and references that axis to the square center. An early stable signal stops the move with Error. The configured pulse count finishes the segment if the sensor never triggers. Other squares use pulse counts. Calibrate each sensor with the electromagnet energized and verify that the intended piece triggers it at the marked center. The Hall inputs are for destination sensing.

## Existing bench tests

| Branch or location | Sketch | Purpose |
|---|---|---|
| `feat/PortToC` | [Project64_BLE_Demo.ino](../Project64_BLE_Demo/Project64_BLE_Demo.ino) | Simulated BLE move and status loop |
| Current working tree | [Project64_Servo_Bench.ino](../Project64_Servo_Bench/Project64_Servo_Bench.ino) | Serial PWM test for a positional servo |
| `origin/main` | `Project64_BLE_Connection/Project64_BLE_Connection.ino` | BLE communication demo |
| `origin/main` | `Project64_Y_Jog/Project64_Y_Jog.ino` | Jog either Y motor or both together |
| `origin/main` | `Project64_Magnet_Test/Project64_Magnet_Test.ino` | Timed electromagnet pulse |
| `origin/main` | `Project64_Sensor_Testing/Project64_Sensor_Testing.ino` | Debounced Hall readings and e2/e3 piece tracking |
| `origin/main` | `Motor Test` | Single TMC2209 stepper test with a speed ramp |

All paths in the table are relative to `hardware/firmware/`.

## Wiring and calibration

| Device | ESP32 GPIO | Configuration |
|---|---|---|
| Left Y driver | STEP 25, DIR 26, EN 32 | Existing dual-Y jog wiring |
| Right Y driver | STEP 23, DIR 27, EN 33 | Existing dual-Y jog wiring |
| X driver | STEP 14, DIR 19, EN 13 | Proposed pins |
| Electromagnet switch | 21 | Active-high 3.3 V-compatible switch with flyback protection, a separate coil supply, and common ground |
| Optional e2 and e3 Hall outputs | 34 and 35 | External 10 kΩ pull-ups to 3.3 V. These input-only pins avoid the conflict with Y enable pins. |

Keep external pull-ups on the active-low driver enable lines and a pull-down on the magnet switch input. Confirm positive X moves from a toward h and both Y motors move together from rank 1 toward rank 8. Set the measured steps per square, direction inversions, square width, and largest piece radius in [gantry_config.h](gantry_config.h). The dual-Y test's 80 pulses per 2 mm assumes its GT2 pulley and driver settings. Match the pulse and magnet time settings to the actual drivers, mechanics, and coil duty rating. Set `kHardwareConfigured = true` after calibration. Enable `kHaveDestinationHall` when both Hall sensors are installed and calibrated.

Enable `kHaveSideLanes` only if the carriage can reach the two graveyard columns on each side and one transit lane beyond each end of the board. Captures require this extra travel. Promotions also need a matching piece already tracked in the graveyard, such as a captured piece. Firmware reports Error before motion if the planner cannot find a complete route with adequate clearance.

The firmware also checks each planned carry against the configured magnet on-time before starting. Check the longest intended carries during calibration, including trips to the graveyard. The app waits up to 180 seconds for BLE motion confirmation.

## Build and run

Stage the sketch from the repo root to include the shared C++ movement planner. Use a fresh destination each time to preserve any earlier calibrated copy.

```sh
p64_stage=$(mktemp -d)
hardware/firmware/Project64_Gantry/stage-sketch.sh "$p64_stage"
arduino-cli compile --fqbn esp32:esp32:esp32 "$p64_stage/Project64_Gantry"
```

Open the staged `Project64_Gantry.ino` in Arduino IDE, select **ESP32 Dev Module** and the device's USB port, and upload. The sketch builds with Arduino-ESP32 3.3.0. [Arduino CLI compile reference](https://docs.arduino.cc/arduino-cli/commands-reference/arduino-cli_compile)

## Demo over USB

1. Leave the Bluetooth app disconnected. Set up the 32 pieces in the standard starting position with empty graveyards.
2. With the drivers disabled, center the carriage under a1. In Serial Monitor at 115200 baud with Newline, enter `reset-board` and wait for `Idle. Carriage origin set to a1.`
3. Enter `jog x+` and wait for `Jog complete.` Enter `jog x-` to move back. Repeat with `jog y+` and `jog y-` to check both Y motors together. Each command jogs approximately 2 mm with the magnet off, within the configured travel area. Positive X moves toward h and positive Y toward rank 8. The firmware tracks the jogged position for the next move. If a direction is wrong, stop and correct the pin inversion, then set a1 again.
4. Enter `move e2e3`. Watch the carriage move empty to e2, pick up the pawn, move to e3, and release it. A working, calibrated e3 sensor prints `Destination reached by Hall sensor.` The fallback prints `Carry segment reached its step count.` Both paths should end with `Move complete.`
5. After completion, enter `move e7e5`. This move exercises the step-count path and shows the firmware can accept a second move. Use legal moves in turn order since USB bypasses the game's legality checks.

## Demo with the native app

1. Restore the starting pieces and carriage at a1 and send `reset-board` in Serial Monitor again.
2. Open the native game in Pass and Play, choose Bluetooth in board connection settings, and connect to `Project64`. Wait for Idle.
3. Tap e2, then e3. Show the app's Moving status and locked input while the physical pawn moves. The displayed board updates and the next turn opens when the ESP32 reports Idle. Repeat with e7 to e5.

Restore the physical starting position, set a1, send `reset-board`, and choose New Game whenever you begin a new synchronized game. Confirm alignment in the app if prompted.

HOME requests manual homing. Reposition the carriage at a1 and send `origin` to preserve the tracked piece positions. The drivers disable between moves, so leave the carriage at rest to preserve its step reference.

Emergency stop and USB `stop` stop the motors and switch off the magnet. A BLE disconnect also stops a move initiated by the app. After an interruption during motion or a power cycle, restore the starting position and a1 and send `reset-board`. Start a new game in the app for the BLE demo. On a step-count-only move, Idle confirms the firmware issued the planned pulses. Check the physical result during calibration.
