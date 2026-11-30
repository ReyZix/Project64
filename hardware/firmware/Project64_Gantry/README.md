# Project64 gantry firmware

The native game validates screen, Stockfish, and Lichess moves and sends UCI text such as `e2e3` over the existing Project64 BLE service. The ESP32 tracks the physical board, plans the sequence, travels to the piece, turns on the electromagnet, carries the piece, and releases it. It reports Moving at the start and Idle when the whole sequence finishes. The game commits the move after the BLE write succeeds and it receives Moving followed by Idle.

Optional Hall sensors mark e2 and e3. USB sensor watch logs hand moves between those squares. Destination sensing is a separate setting. During the final single-axis carry into either square, a fresh active-low transition pauses the steppers. A stable signal within the calibrated window finishes the segment and references that axis to the square center. An early stable signal stops the move with Error. The configured pulse count finishes the segment if the sensor never triggers. Other squares use pulse counts. Calibrate destination sensing with the electromagnet energized and verify that the intended piece triggers it at the marked center.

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
| Optional positional RC servo | 18 | PWM signal. Use a separate supply rated for the servo and connect its ground to ESP32 ground. |

Keep external pull-ups on the active-low driver enable lines and a pull-down on the magnet switch input. Confirm positive X moves from a toward h and both Y motors move together from rank 1 toward rank 8. Set the measured steps per square, direction inversions, square width, and largest piece radius in [gantry_config.h](gantry_config.h). The dual-Y test's 80 pulses per 2 mm assumes its GT2 pulley and driver settings. Match the pulse and magnet time settings to the actual drivers, mechanics, and coil duty rating. Set `kHardwareConfigured = true` with the gantry configured. For the A3144 sensors from the prototype, use their 5 V supply, shared ground, and a separate 10 kΩ pull-up from each output to 3.3 V. Enable `kHaveBoardHall` for the hand-move test. Enable `kHaveDestinationHall` once the sensors are also calibrated to stop a motorized carry.

Enable `kHaveSideLanes` only if the carriage can reach the two graveyard columns on each side and one transit lane beyond each end of the board. Captures require this extra travel. Promotions also need a matching piece already tracked in the graveyard, such as a captured piece. Firmware reports Error before motion if the planner cannot find a complete route with adequate clearance.

The firmware also checks each planned carry against the configured magnet on-time before starting. Check the longest intended carries during calibration, including trips to the graveyard. The app waits up to 180 seconds for BLE motion confirmation.

## Build and run

Stage the sketch from the repo root to include the shared movement planner and Hall monitor. Use a fresh destination each time to preserve any earlier calibrated copy.

```sh
p64_stage=$(mktemp -d)
hardware/firmware/Project64_Gantry/stage-sketch.sh "$p64_stage"
open "$p64_stage/Project64_Gantry/Project64_Gantry.ino"
```

In Arduino IDE, edit the staged `gantry_config.h` for your hardware. Select **ESP32 Dev Module** and the device's USB port, then click **Upload**. Open Serial Monitor at **115200 baud** with **Newline**. The sketch builds with Arduino-ESP32 3.3.0. You can also verify from the Mac terminal with `arduino-cli compile --fqbn esp32:esp32:esp32 "$p64_stage/Project64_Gantry"`. [Arduino CLI compile reference](https://docs.arduino.cc/arduino-cli/commands-reference/arduino-cli_compile)

## Demo over USB

Leave the Bluetooth app disconnected. Send each command on its own line. Type `help` anytime to list commands. Type `stop` to stop the steppers, switch off the magnet and servo PWM, and leave sensor watch.

### 1. Hall sensors by hand

With `kHaveBoardHall = true`, enter `sensor watch`. Place one magnetic piece on e2 and wait for `HALL ready: e2`. Lift it and put it on e3. The monitor prints `HALL move detected: e2e3` without another command. Move it back to e2 to see `e3e2`, then type `sensor off`. This bench test logs the reading. It leaves the tracked chess position alone.

### 2. Positional servo

With `kHaveBenchServo = true`, start with the horn unloaded. Send `servo center`, then `servo pulse 1450`, then `servo pulse 1550`, then `servo off`. The sketch prints the commanded pulse on GPIO 18. Verify that the horn turns to each side. Servo commands remain available before setting the gantry origin.

For a two-inch stroke, measure the actual linkage travel with a ruler and record the pulse widths at the two positions that are 50.8 mm apart. Set the servo pulse limits and `kServoStrokeStartUs` and `kServoStrokeEndUs` to the verified values and upload again. Run `servo start`, `servo end`, `servo start`, then `servo off`. These commands stay disabled until both endpoints are configured. Pulse width commands shaft position, and the linkage determines whether a two-inch stroke is possible. `servo off` disables PWM. The servo supply stays powered. [Arduino servo motor basics](https://docs.arduino.cc/learn/electronics/servo-motors)

### 3. Electromagnet

With `kHaveBenchMagnet = true` and the switch wired, send `mag pulse`. The coil output turns on briefly and automatically prints `Bench magnet off.` Send `mag off` to end the pulse early. Match the configured pulse time to the coil.

### 4. Gantry direction and two-inch travel

With the drivers disabled, put the carriage under a1. Enter `reset-board` and wait for `Idle. Carriage origin set to a1.` Send `jog x+`, `jog x-`, `jog y+`, and `jog y-`, waiting for `Jog complete.` each time. The short jogs move about 2 mm with the magnet off. Correct any reversed direction and reset the origin before doing the long jog.

With 50.8 mm of clear travel in the positive direction, send `jog x+ 2in`, then `jog x- 2in`. The same commands work on Y with `jog y+ 2in` and `jog y- 2in`. The firmware tracks the jogged position and checks that each target is inside the configured travel area. Measure actual travel to verify the step calibration.

### 5. Complete move from USB

Restore the 32 pieces to their starting squares, empty the graveyards, put the carriage at a1 with the drivers disabled, then enter `reset-board`. Enter `move e2e3`. Expect the carriage to travel empty to e2, engage the electromagnet, carry the pawn to e3, and release it. With destination sensing enabled and calibrated, the terminal can print `Destination reached by Hall sensor.` Otherwise it prints `Carry segment reached its step count.` Both paths should end with `Move complete.`

After completion, enter `move e7e5` to verify the step-count path and a second command. Use legal moves in turn order since USB bypasses the game's legality checks. The positional servo is a separate bench actuator. The gantry chess move uses the steppers and electromagnet.

## Demo with the native app

1. Restore the starting pieces and carriage at a1 and send `reset-board` in Serial Monitor again.
2. Open the native game in Pass and Play, choose Bluetooth in board connection settings, and connect to `Project64`. Wait for Idle.
3. Tap e2, then e3. Show the app's Moving status and locked input while the physical pawn moves. The displayed board updates and the next turn opens when the ESP32 reports Idle. Repeat with e7 to e5.

Restore the physical starting position, set a1, send `reset-board`, and choose New Game whenever you begin a new synchronized game. Confirm alignment in the app if prompted.

HOME requests manual homing. Reposition the carriage at a1 and send `origin` to preserve the tracked piece positions. The drivers disable between moves, so leave the carriage at rest to preserve its step reference.

Emergency stop and USB `stop` stop the motors and switch off the magnet. A BLE disconnect also stops a move initiated by the app. After an interruption during motion or a power cycle, restore the starting position and a1 and send `reset-board`. Start a new game in the app for the BLE demo. On a step-count-only move, Idle confirms the firmware issued the planned pulses. Check the physical result during calibration.
