/*
 * Project64 - concurrent motor, magnet, and sensor bench tests.
 * ESP32-WROOM-32. Serial Monitor: 115200 baud, Newline.
 *
 * Motor: starts automatically, ramps for 2000 pulses, then keeps rotating.
 * Magnet: original "mag on" / "mag off" commands; 10-second test pulse.
 * Sensors: original reset/status/help and two-square movement detection.
 * Original GPIO assignments, speed settings, and sensor rules are kept.
 *
 * There is one setup(), one loop(), and one shared Serial command reader.
 * Motor pulse/ramp timing uses micros() instead of blocking delays.
 * Sensors, magnet timeout, and commands are serviced during the ramp too.
 * Serial printing may add pulse jitter: this is a bench test, not a
 * precision gantry controller. No extra Arduino libraries are needed.
 * Added commands: motor off, motor on, stop (both outputs off).
 * reset still resets sensor tracking only; it does not stop outputs.
 *
 * This is three independent bench tests, NOT automatic chess movement.
 * No Bluetooth, homing, end stops, or automatic positioning are included.
 * Use only with the existing verified driver wiring and a free test motor.
 * Power down actuator supplies when changing wiring or uploading.
 * GPIO23 goes to the MOSFET input, not directly to the electromagnet.
 * Keep the sensors' separate 10k pull-ups to 3V3 and common ground.
 * The electromagnet's field can affect sensor readings.
 * Software stop is not a hardware emergency stop. GPIO boot states also
 * require appropriate hardware pull resistors on driver inputs as needed.
 */

#include <Arduino.h>
#include <cstring>

// Original motor settings.
const int STEP_PIN = 25;
const int DIR_PIN  = 26;
const int EN_PIN   = 13;
const int START_DELAY_US = 5000;
const int FAST_DELAY_US  = 500;
const int RAMP_PULSES = 2000;
bool motorRunning = false;
bool motorWaiting = false;
bool stepHigh = false;
uint32_t motorQueuedAt = 0;
uint32_t lastStepEdgeAt = 0;
uint32_t motorPulseCount = 0;
uint32_t motorDelayUs = START_DELAY_US;

// Original magnet settings.
constexpr uint8_t MAGNET_PIN = 23;
constexpr uint32_t TEST_PULSE_MS = 10000;
bool magnetOn = false;
uint32_t switchedOnAt = 0;

// Original sensor settings.
constexpr bool USE_REAL_SENSORS = true;
constexpr uint8_t SENSOR_E2 = 32;
constexpr uint8_t SENSOR_E3 = 33;
constexpr uint32_t STABLE_TIME_MS = 100;

uint8_t simulatedState = 1;
uint8_t candidateState = 255;
uint8_t stableState = 255;
uint32_t candidateSince = 0;
int lastSquare = -1;
bool pieceLifted = false;
bool invalidState = false;
unsigned int moveCount = 0;
const char* squareNames[] = {"e2", "e3"};

// One buffer serves both sets of Serial commands.
char commandLine[40];
size_t commandLength = 0;
bool commandOverflow = false;

// Motor timing does not block the other tests.
void stopMotor() {
  digitalWrite(EN_PIN, HIGH);
  digitalWrite(STEP_PIN, LOW);
  motorRunning = false;
  motorWaiting = false;
  stepHigh = false;
}

void startMotor() {
  if (motorRunning || motorWaiting) {
    Serial.println("Motor already starting or running.");
    return;
  }
  digitalWrite(EN_PIN, HIGH);
  digitalWrite(STEP_PIN, LOW);
  digitalWrite(DIR_PIN, HIGH);
  stepHigh = false;
  motorPulseCount = 0;
  motorDelayUs = START_DELAY_US;
  motorQueuedAt = millis();
  motorWaiting = true;
  Serial.println("Motor will start in 1 second, ramp up, and keep rotating.");
}

void updateMotor() {
  if (motorWaiting) {
    if (static_cast<uint32_t>(millis() - motorQueuedAt) < 1000) return;
    digitalWrite(EN_PIN, LOW);
    motorWaiting = false;
    motorRunning = true;
    lastStepEdgeAt = micros();
    Serial.println("Starting continuous motor rotation");
  }
  if (!motorRunning) return;

  uint32_t now = micros();
  if (static_cast<uint32_t>(now - lastStepEdgeAt) < motorDelayUs) return;
  // Avoid bursts of catch-up pulses if another operation delayed the loop.
  lastStepEdgeAt = now;
  stepHigh = !stepHigh;
  digitalWrite(STEP_PIN, stepHigh ? HIGH : LOW);
  if (!stepHigh) {
    ++motorPulseCount;
    if (motorPulseCount < static_cast<uint32_t>(RAMP_PULSES)) {
      motorDelayUs = map(motorPulseCount, 0, RAMP_PULSES - 1,
                         START_DELAY_US, FAST_DELAY_US);
    } else {
      motorDelayUs = FAST_DELAY_US;
      if (motorPulseCount == static_cast<uint32_t>(RAMP_PULSES)) {
        Serial.println("Maximum speed reached");
      }
    }
  }
}

// Magnet test.
void switchOffMagnet() {
  digitalWrite(MAGNET_PIN, LOW);
  magnetOn = false;
}

void handleCommand(const char* line) {
  if (strcmp(line, "mag off") == 0) {
    switchOffMagnet();
    Serial.println("Magnet output off.");
  } else if (strcmp(line, "mag on") == 0) {
    if (magnetOn) return;
    switchedOnAt = millis();
    digitalWrite(MAGNET_PIN, HIGH);
    magnetOn = true;
    Serial.println("Magnet output on for 10 seconds.");
  } else {
    Serial.println("Use: mag on or mag off");
  }
}

void checkPulseTimeout() {
  if (magnetOn && static_cast<uint32_t>(millis() - switchedOnAt) >= TEST_PULSE_MS) {
    switchOffMagnet();
    Serial.println("Magnet output off (test pulse finished).");
  }
}

// Sensor test.
uint8_t readSquares() {
  if (!USE_REAL_SENSORS) return simulatedState;
  uint8_t state = 0;
  if (digitalRead(SENSOR_E2) == LOW) state |= 1;
  if (digitalRead(SENSOR_E3) == LOW) state |= 2;
  return state;
}

void printState(uint8_t state) {
  Serial.print("STATE: e2=");
  Serial.print((state & 1) ? "1" : "0");
  Serial.print(" e3=");
  Serial.println((state & 2) ? "1" : "0");
}

void processStableState(uint8_t state) {
  printState(state);

  if (state == 3) {
    invalidState = true;
    pieceLifted = false;
    Serial.println("ERROR: both squares occupied. Fix the setup, then type reset.");
    return;
  }
  if (invalidState) {
    Serial.println("Tracking paused. Type reset after fixing the setup.");
    return;
  }

  if (state == 0) {
    if (lastSquare < 0) {
      Serial.println("WAIT: place one piece on e2 or e3 to set the starting position.");
    } else {
      pieceLifted = true;
      Serial.print("LIFTED: ");
      Serial.println(squareNames[lastSquare]);
    }
    return;
  }

  int currentSquare = (state == 1) ? 0 : 1;
  if (lastSquare < 0) {
    lastSquare = currentSquare;
    Serial.print("READY: starting piece on ");
    Serial.println(squareNames[currentSquare]);
  } else if (currentSquare == lastSquare) {
    if (pieceLifted) Serial.println("CANCELLED: piece returned to its original square.");
  } else {
    Serial.print("MOVE: ");
    Serial.print(squareNames[lastSquare]);
    Serial.println(squareNames[currentSquare]);
    ++moveCount;
    lastSquare = currentSquare;
  }
  pieceLifted = false;
}

void updateSensors() {
  uint8_t reading = readSquares();
  uint32_t now = millis();
  if (reading != candidateState) {
    candidateState = reading;
    candidateSince = now;
  }
  if (candidateState != stableState &&
      static_cast<uint32_t>(now - candidateSince) >= STABLE_TIME_MS) {
    stableState = candidateState;
    processStableState(stableState);
  }
}

void resetTracking() {
  if (!USE_REAL_SENSORS) simulatedState = 1;
  candidateState = 255;
  stableState = 255;
  lastSquare = -1;
  pieceLifted = false;
  invalidState = false;
  moveCount = 0;
  Serial.println("RESET: move count cleared; establishing a new starting position.");
}

void printHelp() {
  Serial.println("Commands: state 10, state 00, state 01, state 11, reset, status, help");
  Serial.println("state digits: first=e2, second=e3. 1=occupied, 0=empty.");
  Serial.println("Enter one command at a time; wait for STATE before the next.");
  Serial.println("Magnet commands: mag on or mag off");
  Serial.println("Motor commands: motor on or motor off. stop turns BOTH outputs off.");
  Serial.println("reset clears sensor tracking only. Sensor moves do not drive the motor.");
}

void processCommand(const char* line) {
  if (strcmp(line, "motor on") == 0) {
    startMotor();
  } else if (strcmp(line, "motor off") == 0) {
    stopMotor();
    Serial.println("Motor stopped; driver disabled.");
  } else if (strcmp(line, "stop") == 0) {
    stopMotor();
    switchOffMagnet();
    Serial.println("Motor and magnet outputs off.");
  } else if (strcmp(line, "mag on") == 0 || strcmp(line, "mag off") == 0) {
    handleCommand(line);
  } else if (strcmp(line, "reset") == 0) {
    resetTracking();
  } else if (strcmp(line, "help") == 0) {
    printHelp();
  } else if (strcmp(line, "status") == 0) {
    Serial.println(USE_REAL_SENSORS ? "MODE: REAL SENSORS" : "MODE: SIMULATION");
    if (stableState == 255) Serial.println("Waiting for a stable reading.");
    else printState(stableState);
    Serial.print("Completed moves since reset: ");
    Serial.println(moveCount);
    if (invalidState) Serial.println("Tracking paused: fix setup and type reset.");
    if (USE_REAL_SENSORS) {
      Serial.print("RAW GPIO32=");
      Serial.print(digitalRead(SENSOR_E2) == LOW ? "LOW" : "HIGH");
      Serial.print(" GPIO33=");
      Serial.println(digitalRead(SENSOR_E3) == LOW ? "LOW" : "HIGH");
    }
    Serial.print("Motor: ");
    Serial.println(motorWaiting ? "STARTING" : (motorRunning ? "RUNNING" : "OFF"));
    Serial.print("Magnet output: ");
    Serial.println(magnetOn ? "ON" : "OFF");
  } else if (strcmp(line, "state 10") == 0 || strcmp(line, "state 00") == 0 ||
             strcmp(line, "state 01") == 0 || strcmp(line, "state 11") == 0) {
    if (USE_REAL_SENSORS) {
      Serial.println("state commands are disabled in real-sensor mode.");
      return;
    }
    uint8_t nextState = (line[6] == '1' ? 1 : 0) | (line[7] == '1' ? 2 : 0);
    if (nextState == simulatedState) {
      Serial.println("Input unchanged; no additional move.");
      return;
    }
    simulatedState = nextState;
    Serial.println("Simulated input updated; waiting for a stable reading.");
  } else {
    Serial.println("Unknown command. Type help. State was not changed.");
  }
}

void readSerialCommands() {
  for (int count = 0; count < 32 && Serial.available() > 0; ++count) {
    updateMotor();
    checkPulseTimeout();
    char input = static_cast<char>(Serial.read());
    if (input == '\r') continue;
    if (input == '\n') {
      commandLine[commandLength] = '\0';
      if (commandOverflow) Serial.println("Invalid or overlong line; command discarded.");
      else if (commandLength > 0) processCommand(commandLine);
      commandLength = 0;
      commandOverflow = false;
    } else if (input < ' ' || input > '~' ||
               commandLength + 1 >= sizeof(commandLine)) {
      commandOverflow = true;
    } else if (!commandOverflow) {
      commandLine[commandLength++] = input;
    }
  }
}

void setup() {
  // Initialize output pins before printing or reading commands.
  pinMode(EN_PIN, OUTPUT);
  digitalWrite(EN_PIN, HIGH);
  pinMode(STEP_PIN, OUTPUT);
  digitalWrite(STEP_PIN, LOW);
  pinMode(DIR_PIN, OUTPUT);
  digitalWrite(DIR_PIN, HIGH);
  pinMode(MAGNET_PIN, OUTPUT);
  switchOffMagnet();
  Serial.begin(115200);
  Serial.println("Project64 magnet test ready. Use: mag on or mag off");

  if (USE_REAL_SENSORS) {
    pinMode(SENSOR_E2, INPUT);
    pinMode(SENSOR_E3, INPUT);
  }
  Serial.println("Project64 two-square sensor test.");
  Serial.println(USE_REAL_SENSORS ? "MODE: REAL SENSORS" : "MODE: SIMULATION");
  printHelp();
  resetTracking();

  startMotor();
}

void loop() {
  updateMotor();
  checkPulseTimeout();
  readSerialCommands();
  updateSensors();
  updateMotor();
  checkPulseTimeout();
}
