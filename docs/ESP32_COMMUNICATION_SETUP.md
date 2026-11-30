# ESP32 + app setup

For physical gantry motion with the native game, use the
[combined gantry firmware](../hardware/firmware/Project64_Gantry/README.md).

## Lichess round trip with the native iPhone app

Upload [Project64_BLE_Demo.ino](../hardware/firmware/Project64_BLE_Demo/Project64_BLE_Demo.ino)
as **ESP32 Dev Module**. Open Arduino Serial Monitor at **115200 baud** with
**Newline**. This sketch prints simulated motor motion and accepts a typed
sensor event. Use the [native app device build](../app/native/README.md#generate-and-open-the-native-xcode-project)
for the game.

1. For a USB-only rehearsal, leave the phone disconnected and type `move e2e4`.
   Expect a simulated motor line, status 1, and then status 0.
2. On the iPhone open **Play Game**, choose **Settings → Board connection →
   Bluetooth**, and connect to `Project64`. Select **Game mode → Online** and
   sign in with your [Lichess token](https://lichess.org/account/oauth/token)
   with `board:play` and `challenge:write`.
3. Have a teammate challenge your account to a standard casual 10+5 game
   and choose White. Accept in Project64 so the iPhone account plays Black.
4. Have White play e2 to e4 on Lichess. Arduino should print
   `App move received: e2e4`, the simulated motor sequence, and status 1
   followed by status 0.
5. Wait for **Idle** and Black's turn, then type `board e7e5` in Arduino Serial
   Monitor. It prints `SIMULATED sensor move sent over CB01: e7e5`. The iPhone
   validates the move and submits it to Lichess. Both screens should show the
   black pawn at e5. Expect no second motor action for the hand-moved piece.

On macOS, the same move sequence is covered by the native `NativeFlow` test
with a local Lichess fixture and a simulated board. Use the
[native test build commands](../app/native/README.md#build-and-test-the-c-core-on-macos).

For a physical stepper forward/reverse check, upload the
[combined gantry sketch](../hardware/firmware/Project64_Gantry/README.md#demo-over-usb)
and run `reset-board`, `jog x+`, then `jog x-` with calibration complete and
the carriage at a1. For a positional RC servo, use the separate
[servo bench sketch](../hardware/firmware/Project64_Servo_Bench/README.md) and
try `center`, `pulse 1450`, `pulse 1550`, then `off`.

## Read the real e2 and e3 Hall sensors

1. In `Project64_BLE_Demo.ino`, set `USE_REAL_HALL_SENSORS = true`. Use GPIO 32
   for e2 and GPIO 33 for e3. For the prototype's A3144 sensors, supply each from
   5 V with common ground and give each output its own 10 kΩ pull-up to 3.3 V.
   These are the BLE bench sketch pins. GPIO 32 and 33 drive the Y enables
   in the combined gantry sketch.
2. Upload the BLE demo and open Serial Monitor at **115200 baud**. Leave the
   phone disconnected for the terminal-only test. Start with one magnetic piece.
3. Set the piece on e2 and wait for `HALL ready: e2`. Lift it, then set it on e3.
   The terminal prints `HALL move detected: e2e3` after the sensor reading settles.
   There is no Serial command to enter. If a square does not register, check
   the magnet's orientation and its distance from the sensor.
4. To show the move in Project64 too, connect the app before moving the piece
   and wait for Idle. Start a fresh Pass and Play game or a Lichess game as
   White. The sketch sends the detected move as a board event, and the app
   checks the move against the current position and turn.

## Expo app setup

These are the steps I used to get the app talking to the ESP32. I tested it with an iPhone 15, Xcode 27.1, and Arduino-ESP32 3.3.x.

## Setting it up the first time 

1. Get the branch with these changes. From the repo's main folder:

```bash
cd app
npm ci
```

2. Check your Xcode and Swift versions:

```bash
xcodebuild -version
xcrun swift --version
```

Xcode 27.1 / Swift 6.4 worked for me. One dependency needs Swift 6.2 or newer, so Xcode 16.4 was too old. Your Xcode also needs to support your phone.

3. The app needs a native development build for Bluetooth, so use the installed Project 64 app instead of Expo Go. The shared package files should already include expo-dev-client. If it is missing:

```bash
npx expo install expo-dev-client
```

Make sure "expo-dev-client" is an entry in the existing plugins list in app.json, alongside the BLE plugin. Then apply the setup:

```bash
npx expo prebuild --platform ios
```

1. Connect your phone into your laptop. Unlock it and trust the computer if asked. On the phone, turn on Settings > Privacy & Security > Developer Mode and finish the restart/confirmation.

2. For signing, open the workspace:

```bash
open ios/Project64.xcworkspace
```

Click the Project64 target > Signing & Capabilities. Turn on automatic signing and choose your own Apple account/Personal Team. Under Xcode > Settings > Locations, select the newer Xcode Command Line Tools.

6. Back in the app terminal:

```bash
npx expo run:ios --device
```

Choose your actual phone. If it says Untrusted Developer, go to Settings > General > VPN & Device Management on the phone and trust your Apple Development profile. Allow Bluetooth and Local Network access when asked.

## Setting up the ESP32

1. Open hardware/firmware/Project64_BLE_Demo/Project64_BLE_Demo.ino in Arduino IDE.
2. Use the Espressif ESP32 board package. ESP32 Dev Module worked for my board.
3. Connect the ESP32 with a USB data cable and select its USB serial port.
4. Upload the sketch. Open Serial Monitor at 115200 baud and choose Newline.
5. You should see Project64 BLE ready and V2 ALIVE messages with increasing uptime.

## Running it again 

1. Plug in the ESP32. Keep it connected to a computer if you want serial logs or want to type simulated board moves.
2. Put the laptop and phone on the same Wi-Fi network for the Expo development server. Stockfish itself runs on the phone. From app, run:

```bash
npx expo start --dev-client --lan
```

3. Leave the terminal running and scan its current QR code with the iPhone Camera.
4. In Project 64, tap Play Game, then the app's Settings gear. The floating Tools button is Expo's menu.
5. Select BLE, enter Project64, and tap Connect. Wait for Idle.

If you installed the app before the on-device Stockfish update, rebuild it once with `npx expo run:ios --device` so the WebView native module is included. After that, the usual `npx expo start --dev-client --lan` command is enough for JavaScript changes.

To show ESP32 -> app: start a new game, then type this in ARDUINO SERIAL MONITOR, not the laptop terminal:

```text
board e2e4
```

White's pawn should move to e4 in the app. If the computer opponent is on, it should reply. Serial Monitor then prints App move received followed by that reply, status 1, and later status 0. The computer's move can be different each time.

You can also make a legal move by tapping the app's board and look for it in Serial Monitor.

Status values: 0 = Idle, 1 = Moving, 2 = Homing, 3 = Error.
