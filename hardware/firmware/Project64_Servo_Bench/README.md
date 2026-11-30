# ESP32 positional servo bench test

This sketch uses the ESP32's hardware PWM (LEDC) to command one ordinary
three-wire **positional RC servo** over USB Serial. It assumes the servo supports
50 Hz, accepts an ESP32 3.3 V control signal, and accepts a 1500 µs center
pulse. Check the servo datasheet first. A continuous-rotation servo interprets
the pulse as speed and direction, so this position test does not apply to it.

The Project64 gantry design calls for steppers on X and Y and an electromagnet
on the carriage. This test is useful for a proposed servo-operated latch,
gripper, or lift. The BLE demo continues to simulate motion.

## Wiring and setup

1. With power off, leave the servo unloaded and disconnected from any linkage.
2. Wire servo signal to **GPIO 18** on an ESP32 board where that pin is free and
   exposed. For another board or pin, change `kServoPin` to a free output GPIO.
   Verify the servo wire order on its datasheet.
3. Connect servo power to a separate regulated supply at the servo's rated voltage
   with sufficient current. Connect servo ground, supply ground, and ESP32 ground
   together. Keep the ESP32 powered by USB and keep the supply positive separate
   from the ESP32 power rails. A GPIO supplies only the control signal.
4. In Arduino IDE, select your ESP32 board and port with **Arduino-ESP32 3.x
   or 4.x** installed. Open `Project64_Servo_Bench.ino`, verify, and upload it.
   The sketch compiled for `esp32:esp32:esp32` with Arduino-ESP32 4.0.0. No
   extra servo library is required. Uploading this sketch replaces the running
   firmware on that board. Re-upload the BLE demo to restore the BLE test.
5. Open Serial Monitor at **115200 baud**, with **Newline** or **Both NL & CR**.

| Command | Result |
|---|---|
| `center` | Sends a 1500 µs pulse every 20 ms |
| `pulse 1450` | Commands a small displacement to one side |
| `pulse 1550` | Commands a small displacement to the other side |
| `off` | Turns off control pulses |
| `help` | Lists the available commands |

PWM starts off. The sketch limits requests to 1400–1600 µs for initial testing.
These limits are starting values, not calibrated end positions. If the servo
buzzes, stalls, or binds, disconnect servo power and check the wiring and load.
`off` leaves the power supply connected and holding torque may be lost. The
serial response confirms the commanded pulse. It cannot measure shaft position.

## Integrating a servo into Project64

Once the actuator and mechanism are chosen, calibrate its allowed positions
and define what happens on stop or loss of connection. Add the actuator to the
firmware motion executor and invoke it only for the relevant planner action.
Use a nonblocking motion sequence so firmware can process stop commands during
movement. Then verify the physical action and the app's status updates together.
