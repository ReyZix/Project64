#include <Arduino.h>
#include <cstring>

namespace {
// Change this to a free output pin on your ESP32 board.
constexpr uint8_t kServoPin = 18;
constexpr uint32_t kFrequencyHz = 50;
constexpr uint8_t kDutyBits = 14;
constexpr uint32_t kPeriodUs = 1000000 / kFrequencyHz;
constexpr uint32_t kMinPulseUs = 1400;
constexpr uint32_t kCenterPulseUs = 1500;
constexpr uint32_t kMaxPulseUs = 1600;

bool pwmAttached = false;
char line[24];
size_t length = 0;
bool overflow = false;

void stopPulses() {
  if (pwmAttached && !ledcDetach(kServoPin)) {
    Serial.println("Could not detach PWM. Disconnect servo power.");
    return;
  }
  pwmAttached = false;
  pinMode(kServoPin, OUTPUT);
  digitalWrite(kServoPin, LOW);
  Serial.println("PWM off. Servo power is still connected.");
}

void moveServo(uint32_t pulseUs) {
  if (!pwmAttached) {
    pwmAttached = ledcAttach(kServoPin, kFrequencyHz, kDutyBits);
    if (!pwmAttached) {
      Serial.println("PWM setup failed. Check the board and signal pin.");
      return;
    }
  }
  const uint32_t duty =
      (pulseUs * (1UL << kDutyBits) + kPeriodUs / 2) / kPeriodUs;
  if (!ledcWrite(kServoPin, duty)) {
    Serial.println("PWM write failed.");
    stopPulses();
    return;
  }
  Serial.printf("Commanded pulse: %lu us\n", static_cast<unsigned long>(pulseUs));
}

void printHelp() {
  Serial.printf("Commands: center, pulse <%lu..%lu>, off, help\n",
                static_cast<unsigned long>(kMinPulseUs),
                static_cast<unsigned long>(kMaxPulseUs));
}

void handleLine(const char* command) {
  if (std::strcmp(command, "center") == 0) {
    moveServo(kCenterPulseUs);
  } else if (std::strcmp(command, "off") == 0) {
    stopPulses();
  } else if (std::strcmp(command, "help") == 0) {
    printHelp();
  } else if (std::strncmp(command, "pulse ", 6) == 0 &&
             std::strlen(command + 6) == 4) {
    uint32_t pulseUs = 0;
    for (const char* digit = command + 6; *digit; ++digit) {
      if (*digit < '0' || *digit > '9') {
        printHelp();
        return;
      }
      pulseUs = 10 * pulseUs + (*digit - '0');
    }
    if (pulseUs < kMinPulseUs || pulseUs > kMaxPulseUs) {
      printHelp();
      return;
    }
    moveServo(pulseUs);
  } else {
    printHelp();
  }
}
}  // namespace

void setup() {
  pinMode(kServoPin, OUTPUT);
  digitalWrite(kServoPin, LOW);
  Serial.begin(115200);
  Serial.println("Project64 positional servo bench test. PWM starts off.");
  printHelp();
}

void loop() {
  while (Serial.available()) {
    const char input = static_cast<char>(Serial.read());
    if (input == '\n') {
      line[length] = '\0';
      if (overflow) Serial.println("Command too long or invalid. Type help.");
      else if (length) handleLine(line);
      length = 0;
      overflow = false;
    } else if (input != '\r') {
      if (length + 1 < sizeof(line) && input >= ' ' && input <= '~') {
        line[length++] = input;
      } else {
        overflow = true;
      }
    }
  }
  delay(1);
}
