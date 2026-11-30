#include <Arduino.h>
#include <BLE2902.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <atomic>
#include <cstdlib>
#include <cstring>

#include "gantry_config.h"
#include "hall_move_monitor.h"
#include "movement_planner.hpp"

using namespace project64;

enum GantryStatus : uint8_t { IDLE = 0, MOVING = 1, HOMING = 2, ERROR_STATE = 3 };
enum class MoveSource { BLE, USB, USB_JOG };

struct Request {
  uint8_t opcode; // Zero for a UCI move, 1–3 for CB04, 255 for invalid data.
  char uci[6];
};

struct Segment {
  int targetX, targetY;
  int dx, dy, count;
  int done = 0, errorX = 0, errorY = 0;
  uint32_t nextPulse;
  int hallPin;
  bool hallArmed = false;
  bool hallPending = false;
  uint32_t hallSince = 0;
  unsigned cruiseUs;
};

constexpr char kService[] = "0000cb00-0000-1000-8000-00805f9b34fb";
constexpr char kBoard[]   = "0000cb01-0000-1000-8000-00805f9b34fb";
constexpr char kMove[]    = "0000cb02-0000-1000-8000-00805f9b34fb";
constexpr char kStatus[]  = "0000cb03-0000-1000-8000-00805f9b34fb";
constexpr char kCommand[] = "0000cb04-0000-1000-8000-00805f9b34fb";

QueueHandle_t requests;
BLECharacteristic* statusCharacteristic;
std::atomic<bool> connected{false}, disconnected{false}, stopRequested{false}, queueFault{false};
GantryStatus status = HOMING;
bool needsBoardReset = true;
std::vector<PieceState> pieces, nextPieces;
std::vector<GantryCommand> commands;
size_t commandIndex;
GridCoord enPassant{-99, -99}, nextEnPassant;
int xSteps, ySteps;
Segment segment{};
bool stepping = false, magnetOn = false;
bool benchMagnetOn = false, servoPwmAttached = false, hallWatching = false;
uint32_t benchMagnetStarted;
HallMoveMonitor hallMonitor;
MoveSource moveSource = MoveSource::BLE;
uint32_t moveStarted, magnetStarted, settleUntil;
MovementPlanner planner;

void publishStatus(GantryStatus next) {
  status = next;
  uint8_t value = next;
  statusCharacteristic->setValue(&value, 1);
  if (connected.load()) statusCharacteristic->notify();
}

bool validMove(const char* uci, size_t size) {
  if (size != 4 && size != 5) return false;
  for (int offset : {0, 2}) {
    if (uci[offset] < 'a' || uci[offset] > 'h' ||
        uci[offset + 1] < '1' || uci[offset + 1] > '8') return false;
  }
  return std::memcmp(uci, uci + 2, 2) != 0 &&
         (size == 4 || (uci[4] && std::strchr("qrbn", uci[4])));
}

class ConnectionCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer*) override { connected.store(true); }
  void onDisconnect(BLEServer*) override {
    connected.store(false);
    disconnected.store(true);
  }
};

class WriteCallbacks : public BLECharacteristicCallbacks {
 public:
  explicit WriteCallbacks(bool move) : move_(move) {}

  void onWrite(BLECharacteristic* characteristic) override {
    const auto value = characteristic->getValue();
    Request request{};
    request.opcode = 255;
    if (move_ && validMove(value.c_str(), value.length())) {
      request.opcode = 0;
      std::memcpy(request.uci, value.c_str(), value.length());
    } else if (!move_ && value.length() == 1 && value[0] >= 1 && value[0] <= 3) {
      request.opcode = static_cast<uint8_t>(value[0]);
    }
    if (request.opcode == 2) {
      stopRequested.store(true);
    } else if (xQueueSend(requests, &request, 0) != pdTRUE) {
      queueFault.store(true);
    }
  }

 private:
  bool move_;
};

bool stopServoPwm() {
  if (!servoPwmAttached) return true;
  ledcWrite(kServoPin, 0);
  if (!ledcDetach(kServoPin)) {
    Serial.println("Could not detach servo PWM. Disconnect servo power.");
    return false;
  }
  servoPwmAttached = false;
  pinMode(kServoPin, OUTPUT);
  digitalWrite(kServoPin, LOW);
  return true;
}

void outputsOff() {
  digitalWrite(kMagnetPin, LOW);
  magnetOn = false;
  benchMagnetOn = false;
  stopServoPwm();
  for (const auto motor : {kX, kYLeft, kYRight}) {
    digitalWrite(motor.enable, HIGH);
    digitalWrite(motor.step, LOW);
  }
  stepping = false;
}

void fault(const char* reason) {
  if (status == MOVING) needsBoardReset = true;
  hallWatching = false;
  outputsOff();
  commands.clear();
  nextPieces.clear();
  xQueueReset(requests);
  Serial.println(reason);
  publishStatus(ERROR_STATE);
}

void resetPieces() {
  pieces.clear();
  constexpr PieceType backRank[] = {
    PieceType::ROOK, PieceType::KNIGHT, PieceType::BISHOP, PieceType::QUEEN,
    PieceType::KING, PieceType::BISHOP, PieceType::KNIGHT, PieceType::ROOK
  };
  for (int file = 0; file < 8; ++file) {
    for (int rank : {0, 1, 6, 7}) {
      GridCoord square{file, rank};
      PieceType type = (rank == 1 || rank == 6) ? PieceType::PAWN : backRank[file];
      pieces.push_back({static_cast<int>(pieces.size()), type,
                        rank < 2 ? Color::WHITE : Color::BLACK, square,
                        MovementPlanner::squareCenter(square), false});
    }
  }
  enPassant = {-99, -99};
}

const PieceState* pieceOn(GridCoord square) {
  for (const auto& piece : pieces) if (piece.square == square) return &piece;
  return nullptr;
}

bool describeMove(const char* uci, MoveRequest& move) {
  move.from = {uci[0] - 'a', uci[1] - '1'};
  move.to = {uci[2] - 'a', uci[3] - '1'};
  const PieceState* piece = pieceOn(move.from);
  if (!piece) return false;
  const PieceState* target = pieceOn(move.to);
  if (target && target->color == piece->color) return false;
  const int forward = piece->color == Color::WHITE ? 1 : -1;
  const int files = move.to.col - move.from.col;
  const int ranks = move.to.row - move.from.row;
  nextEnPassant = {-99, -99};
  if (target) {
    move.isCapture = true;
    move.capturedSquare = move.to;
  }
  if (piece->type == PieceType::PAWN) {
    if (files && !target) {
      move.capturedSquare = {move.to.col, move.from.row};
      const PieceState* captured = pieceOn(move.capturedSquare);
      if (move.to != enPassant || !captured || captured->type != PieceType::PAWN ||
          captured->color == piece->color) return false;
      move.isCapture = true;
    }
    if (ranks == 2 * forward) nextEnPassant = {move.from.col, move.from.row + forward};
    move.isPromotion = move.to.row == 0 || move.to.row == 7;
  }
  if (move.isPromotion != (uci[4] != '\0')) return false;
  if (move.isPromotion) {
    switch (uci[4]) {
      case 'q': move.promotionType = PieceType::QUEEN; break;
      case 'r': move.promotionType = PieceType::ROOK; break;
      case 'b': move.promotionType = PieceType::BISHOP; break;
      case 'n': move.promotionType = PieceType::KNIGHT; break;
    }
  }
  if (piece->type == PieceType::KING && std::abs(files) == 2) {
    move.isCastling = true;
    move.rookFrom = {files > 0 ? 7 : 0, move.from.row};
    move.rookTo = {files > 0 ? 5 : 3, move.from.row};
    const PieceState* rook = pieceOn(move.rookFrom);
    if (!rook || rook->type != PieceType::ROOK || rook->color != piece->color ||
        pieceOn(move.rookTo)) return false;
  }
  return true;
}

bool withinTravel(Point2D point) {
  const float margin = planner.getConfig().maxEdgeNudgeRatio;
  const float minX = kHaveSideLanes ? -1.5f : 0.5f - margin;
  const float maxX = kHaveSideLanes ? 9.5f : 7.5f + margin;
  const float minY = kHaveSideLanes ? -0.5f : 0.5f - margin;
  const float maxY = kHaveSideLanes ? 8.5f : 7.5f + margin;
  return point.x >= minX && point.x <= maxX && point.y >= minY && point.y <= maxY;
}

int toSteps(float coordinate, float stepsPerSquare) {
  return std::lround((coordinate - 0.5f) * stepsPerSquare);
}

bool validatePlan() {
  int fromX = xSteps, fromY = ySteps;
  uint64_t carryBudgetMs = 0;
  for (const auto& command : commands) {
    if (!withinTravel(command.to)) {
      fault("Route exceeds the configured travel area.");
      return false;
    }
    const int toX = toSteps(command.to.x, kXStepsPerSquare);
    const int toY = toSteps(command.to.y, kYStepsPerSquare);
    if (command.action == CommandAction::MAGNET_ON) {
      carryBudgetMs = kMagnetSettleMs;
    } else if (command.action == CommandAction::MOVE_PIECE_STRAIGHT) {
      const int steps = std::max(std::abs(toX - fromX), std::abs(toY - fromY));
      // Round up to the loop's approximate 1 ms polling interval and budget for ramping.
      const unsigned cruiseMs = (kCarryStepUs + 999) / 1000;
      const unsigned startMs = (kStartStepUs + 999) / 1000;
      const unsigned ramp = std::min(static_cast<unsigned>(steps), 2 * kRampSteps);
      carryBudgetMs += 20ULL + steps * static_cast<uint64_t>(cruiseMs) +
                       ramp * static_cast<uint64_t>(startMs - cruiseMs);
      if (carryBudgetMs >= kMagnetTimeoutMs) {
        fault("Planned carry exceeds the configured magnet time limit.");
        return false;
      }
    }
    fromX = toX;
    fromY = toY;
  }
  return true;
}

void startMove(const char* uci, MoveSource source) {
  MoveRequest move{};
  if (!describeMove(uci, move)) {
    fault("Move does not match the tracked board.");
    return;
  }
  nextPieces = pieces;
  commands = planner.planMove(nextPieces, move);
  if (commands.empty()) {
    fault("No complete route or promotion piece available.");
    return;
  }
  if (!validatePlan()) return;
  Serial.printf("Moving %s (%u actions)\n", uci, static_cast<unsigned>(commands.size()));
  commandIndex = 0;
  moveSource = source;
  moveStarted = settleUntil = millis();
  publishStatus(MOVING);
}

void beginSegment(int targetX, int targetY, int hallPin) {
  const int dx = std::abs(targetX - xSteps), dy = std::abs(targetY - ySteps);
  if (!dx && !dy) return;
  // A single Hall pickup can reference position on a single moving axis.
  if (dx && dy) hallPin = -1;
  segment = {};
  segment.targetX = targetX;
  segment.targetY = targetY;
  segment.dx = dx;
  segment.dy = dy;
  segment.count = std::max(dx, dy);
  segment.hallPin = hallPin;
  segment.hallArmed = hallPin >= 0 && digitalRead(hallPin) == HIGH;
  segment.cruiseUs = magnetOn ? kCarryStepUs : kTravelStepUs;
  digitalWrite(kX.direction, (targetX > xSteps) != kX.invert);
  digitalWrite(kYLeft.direction, (targetY > ySteps) != kYLeft.invert);
  digitalWrite(kYRight.direction, (targetY > ySteps) != kYRight.invert);
  // Keep enabled drivers holding through direction changes and magnet settling.
  if (dx) digitalWrite(kX.enable, LOW);
  if (dy) {
    digitalWrite(kYLeft.enable, LOW);
    digitalWrite(kYRight.enable, LOW);
  }
  segment.nextPulse = micros() + 20000;
  stepping = true;
}

bool checkHall() {
  if (segment.hallPin < 0) return false;
  if (digitalRead(segment.hallPin) == HIGH) {
    segment.hallArmed = true;
    segment.hallPending = false;
    return false;
  }
  if (!segment.hallArmed) return false;
  if (!segment.hallPending) {
    segment.hallPending = true;
    segment.hallSince = millis();
  }
  // Pause while qualifying the transition so we do not pass the sensor.
  if (millis() - segment.hallSince < kHallSettleMs) return true;
  if (segment.count - segment.done > kHallWindowSteps) {
    fault("Destination Hall sensor triggered outside its calibrated window.");
    return true;
  }
  xSteps = segment.targetX;
  ySteps = segment.targetY;
  stepping = false;
  Serial.println("Destination reached by Hall sensor.");
  return true;
}

void tickSegment() {
  if (checkHall()) return;
  if (segment.done == segment.count) {
    stepping = false;
    if (magnetOn) Serial.println("Carry segment reached its step count.");
    return;
  }
  if (static_cast<int32_t>(micros() - segment.nextPulse) < 0) return;
  segment.errorX += segment.dx;
  segment.errorY += segment.dy;
  const bool pulseX = segment.errorX >= segment.count;
  const bool pulseY = segment.errorY >= segment.count;
  if (pulseX) {
    digitalWrite(kX.step, HIGH);
    segment.errorX -= segment.count;
    xSteps += segment.targetX > xSteps ? 1 : -1;
  }
  if (pulseY) {
    digitalWrite(kYLeft.step, HIGH);
    digitalWrite(kYRight.step, HIGH);
    segment.errorY -= segment.count;
    ySteps += segment.targetY > ySteps ? 1 : -1;
  }
  delayMicroseconds(10);
  if (pulseX) digitalWrite(kX.step, LOW);
  if (pulseY) {
    digitalWrite(kYLeft.step, LOW);
    digitalWrite(kYRight.step, LOW);
  }
  ++segment.done;
  const unsigned ramp = std::min(kRampSteps, static_cast<unsigned>(
      std::min(segment.done, segment.count - segment.done)));
  const unsigned interval = kStartStepUs - (kStartStepUs - segment.cruiseUs) * ramp / kRampSteps;
  segment.nextPulse = micros() + interval;
}

int destinationHall(const GantryCommand& command) {
  if (!kHaveDestinationHall || command.action != CommandAction::MOVE_PIECE_STRAIGHT ||
      commandIndex == commands.size() ||
      commands[commandIndex].action != CommandAction::MAGNET_OFF ||
      command.to.x != 4.5f) return -1;
  if (command.to.y == 1.5f) return kHallE2;
  if (command.to.y == 2.5f) return kHallE3;
  return -1;
}

void tickMotion() {
  const uint32_t now = millis();
  if (now - moveStarted >= kMoveTimeoutMs ||
      (magnetOn && now - magnetStarted >= kMagnetTimeoutMs)) {
    fault("Motion or magnet time limit reached.");
    return;
  }
  if (stepping) {
    tickSegment();
    return;
  }
  if (moveSource == MoveSource::USB_JOG) {
    outputsOff();
    Serial.println("Jog complete.");
    publishStatus(IDLE);
    return;
  }
  if (static_cast<int32_t>(now - settleUntil) < 0) return;
  if (commandIndex == commands.size()) {
    outputsOff();
    pieces.swap(nextPieces);
    enPassant = nextEnPassant;
    Serial.println("Move complete.");
    publishStatus(IDLE);
    return;
  }
  const auto& command = commands[commandIndex++];
  switch (command.action) {
    case CommandAction::TRAVEL_MAGNET_OFF:
    case CommandAction::MOVE_PIECE_STRAIGHT:
      beginSegment(toSteps(command.to.x, kXStepsPerSquare),
                   toSteps(command.to.y, kYStepsPerSquare), destinationHall(command));
      break;
    case CommandAction::MAGNET_ON:
    case CommandAction::MAGNET_OFF:
      magnetOn = command.action == CommandAction::MAGNET_ON;
      digitalWrite(kMagnetPin, magnetOn ? HIGH : LOW);
      if (magnetOn) magnetStarted = now;
      settleUntil = now + kMagnetSettleMs;
      break;
  }
}

void processRequest(const Request& request) {
  if (request.opcode == 3) {
    outputsOff();
    ESP.restart();
  } else if (request.opcode == 1 && status != MOVING) {
    outputsOff();
    publishStatus(HOMING);
    Serial.println("Position the carriage at a1, then enter origin or reset-board.");
  } else if (request.opcode == 0 && status == IDLE) {
    if (servoPwmAttached || benchMagnetOn) fault("A bench actuator is still enabled.");
    else startMove(request.uci, MoveSource::BLE);
  } else if (request.opcode == 255) {
    fault("Invalid BLE message.");
  }
}

bool usbMotionReady() {
  if (connected.load() || status != IDLE) {
    Serial.println("USB motion requires an idle gantry and a disconnected Bluetooth app.");
    return false;
  }
  if (servoPwmAttached || benchMagnetOn || hallWatching) {
    Serial.println("Finish the bench test first: servo off, mag off, sensor off.");
    return false;
  }
  return true;
}

void jog(const char* direction) {
  const size_t length = std::strlen(direction);
  const bool longJog = length == 6 && std::strcmp(direction + 2, " 2in") == 0;
  if ((length != 2 && !longJog) ||
      (direction[0] != 'x' && direction[0] != 'y') ||
      (direction[1] != '+' && direction[1] != '-')) {
    Serial.println("Use jog x+, jog x-, jog y+, or jog y-. Add 2in for a two-inch jog.");
    return;
  }
  if (!usbMotionReady()) return;

  const int sign = direction[1] == '+' ? 1 : -1;
  const bool jogX = direction[0] == 'x';
  const float stepsPerSquare = jogX ? kXStepsPerSquare : kYStepsPerSquare;
  const float millimeters = longJog ? kLongJogDistanceMm : kJogDistanceMm;
  const int distance = std::max(1L, std::lround(millimeters * stepsPerSquare / kSquareSizeMm));
  const int targetX = xSteps + (jogX ? sign * distance : 0);
  const int targetY = ySteps + (jogX ? 0 : sign * distance);
  if (!withinTravel({0.5f + targetX / kXStepsPerSquare, 0.5f + targetY / kYStepsPerSquare})) {
    Serial.println("Jog rejected at the configured travel limit.");
    return;
  }
  Serial.printf("Jogging %.2s %.1f mm (%d steps, magnet off).\n", direction, millimeters, distance);
  moveSource = MoveSource::USB_JOG;
  moveStarted = millis();
  beginSegment(targetX, targetY, -1);
  publishStatus(MOVING);
}

bool benchActuatorReady() {
  if (!connected.load() && status != MOVING && status != ERROR_STATE && !hallWatching) return true;
  Serial.println("Bench output requires the app disconnected, sensor watch off, and no motion or error.");
  return false;
}

void benchServo(const char* command) {
  if (std::strcmp(command, "off") == 0) {
    if (stopServoPwm()) Serial.println("Servo PWM off. Servo power is still connected.");
    return;
  }
  if (!kHaveBenchServo) {
    Serial.println("Enable kHaveBenchServo in gantry_config.h.");
    return;
  }
  if (!benchActuatorReady()) return;
  if (benchMagnetOn) {
    Serial.println("Wait for the magnet pulse to finish or enter mag off.");
    return;
  }

  unsigned pulse = 0;
  if (std::strcmp(command, "center") == 0) {
    pulse = kServoCenterUs;
  } else if (std::strcmp(command, "start") == 0 || std::strcmp(command, "end") == 0) {
    pulse = command[0] == 's' ? kServoStrokeStartUs : kServoStrokeEndUs;
    if (!pulse) {
      Serial.println("Measure linkage travel and set both servo stroke endpoints in gantry_config.h.");
      return;
    }
  } else if (std::strncmp(command, "pulse ", 6) == 0) {
    const char* digits = command + 6;
    const size_t length = std::strlen(digits);
    if (length && length <= 5 && std::strspn(digits, "0123456789") == length) {
      pulse = std::strtoul(digits, nullptr, 10);
    }
  }
  if (pulse < kServoMinUs || pulse > kServoMaxUs) {
    Serial.printf("Use servo center, servo start, servo end, servo off, or servo pulse %u through %u.\n",
                  kServoMinUs, kServoMaxUs);
    return;
  }

  constexpr unsigned frequencyHz = 50, dutyBits = 14;
  constexpr unsigned periodUs = 1000000 / frequencyHz;
  if (!servoPwmAttached) servoPwmAttached = ledcAttach(kServoPin, frequencyHz, dutyBits);
  const unsigned duty = (pulse * (1UL << dutyBits) + periodUs / 2) / periodUs;
  if (!servoPwmAttached || !ledcWrite(kServoPin, duty)) {
    Serial.println("Servo PWM setup or write failed.");
    stopServoPwm();
    return;
  }
  Serial.printf("Servo pulse: %u us on GPIO %d.\n", pulse, kServoPin);
}

void magnetBenchCommand(const char* command) {
  if (std::strcmp(command, "off") == 0 && benchMagnetOn) {
    digitalWrite(kMagnetPin, LOW);
    benchMagnetOn = false;
    Serial.println("Bench magnet off.");
  } else if (std::strcmp(command, "pulse") == 0) {
    if (!kHaveBenchMagnet) {
      Serial.println("Enable kHaveBenchMagnet in gantry_config.h.");
    } else if (benchActuatorReady() && !benchMagnetOn && !servoPwmAttached) {
      benchMagnetOn = true;
      benchMagnetStarted = millis();
      digitalWrite(kMagnetPin, HIGH);
      Serial.printf("Bench magnet on for %u ms.\n", kBenchMagnetPulseMs);
    } else if (benchMagnetOn || servoPwmAttached) {
      Serial.println("Finish the active magnet or servo test first.");
    }
  } else if (std::strcmp(command, "off") != 0) {
    Serial.println("Use mag pulse or mag off. For a moving gantry, enter stop.");
  }
}

void sensorBenchCommand(const char* command) {
  if (std::strcmp(command, "off") == 0) {
    hallWatching = false;
    Serial.println("Hall watch off.");
    return;
  }
  if (std::strcmp(command, "watch") != 0) {
    Serial.println("Use sensor watch or sensor off.");
    return;
  }
  if (!kHaveBoardHall) {
    Serial.println("Enable kHaveBoardHall in gantry_config.h.");
    return;
  }
  if (connected.load() || status == MOVING || servoPwmAttached || benchMagnetOn) {
    Serial.println("Disconnect the app and finish the active motor or magnet test first.");
    return;
  }
  hallMonitor = {};
  hallWatching = true;
  Serial.println("Hall watch on. Place one magnetic piece on e2, then move it to e3.");
}

void printBenchHelp() {
  Serial.println("Hall: sensor watch | sensor off");
  Serial.println("Servo: servo center | servo pulse 1450 | servo start | servo end | servo off");
  Serial.println("Magnet: mag pulse | mag off");
  Serial.println("Gantry: reset-board | origin | jog x+ | jog x- 2in | jog y+ | move e2e3 | stop");
  Serial.println("Jog x/y with + or -. Add 2in for a 50.8 mm jog.");
}

void processSerial(const char* line) {
  if (std::strcmp(line, "help") == 0) {
    printBenchHelp();
    return;
  }
  if (!std::strncmp(line, "sensor ", 7)) {
    sensorBenchCommand(line + 7);
    return;
  }
  if (!std::strncmp(line, "servo ", 6)) {
    benchServo(line + 6);
    return;
  }
  if (!std::strncmp(line, "mag ", 4)) {
    magnetBenchCommand(line + 4);
    return;
  }
  if (!std::strncmp(line, "jog ", 4)) {
    jog(line + 4);
    return;
  }
  if (!std::strncmp(line, "move ", 5)) {
    const char* uci = line + 5;
    if (!validMove(uci, std::strlen(uci))) {
      Serial.println("Use a legal UCI move, for example: move e2e3");
    } else if (usbMotionReady()) {
      startMove(uci, MoveSource::USB);
    }
    return;
  }
  if (!std::strcmp(line, "stop")) {
    fault("USB stop requested.");
    return;
  }
  const bool reset = !std::strcmp(line, "reset-board");
  if (!reset && std::strcmp(line, "origin")) {
    Serial.println("Unknown command. Type help.");
    return;
  }
  if (status == MOVING || servoPwmAttached || benchMagnetOn || hallWatching) {
    Serial.println("Wait for motion to finish and turn off bench tests before setting the origin.");
    return;
  }
  if (!kHardwareConfigured || kXStepsPerSquare <= 0 || kYStepsPerSquare <= 0) {
    Serial.println("Fill in gantry_config.h and enable kHardwareConfigured.");
    return;
  }
  if (needsBoardReset && !reset) {
    Serial.println("Restore starting pieces and a1, then enter reset-board.");
    return;
  }
  if (reset) resetPieces();
  needsBoardReset = false;
  xSteps = ySteps = 0;
  xQueueReset(requests);
  publishStatus(IDLE);
  Serial.println("Idle. Carriage origin set to a1.");
}

void setup() {
  // External pull-ups on enable and a pull-down on the coil switch hold safe levels during reset.
  for (const auto motor : {kX, kYLeft, kYRight}) {
    pinMode(motor.enable, INPUT_PULLUP);
    digitalWrite(motor.enable, HIGH);
    pinMode(motor.enable, OUTPUT);
    pinMode(motor.step, OUTPUT);
    pinMode(motor.direction, OUTPUT);
  }
  pinMode(kMagnetPin, OUTPUT);
  outputsOff();
  Serial.begin(115200);
  if (kHaveDestinationHall || kHaveBoardHall) {
    pinMode(kHallE2, INPUT);
    pinMode(kHallE3, INPUT);
  }
  if (kHaveBenchServo) {
    pinMode(kServoPin, OUTPUT);
    digitalWrite(kServoPin, LOW);
  }
  DimensionsConfig dimensions;
  dimensions.squareSizeMm = kSquareSizeMm;
  dimensions.pieceRadiusMm = kLargestPieceRadiusMm;
  dimensions.useSideLanes = kHaveSideLanes;
  planner.setConfig(dimensions);

  requests = xQueueCreate(8, sizeof(Request));
  if (!requests) {
    Serial.println("BLE queue allocation failed.");
    return;
  }
  BLEDevice::init("Project64");
  auto* server = BLEDevice::createServer();
  server->setCallbacks(new ConnectionCallbacks());
  auto* service = server->createService(kService);
  auto* board = service->createCharacteristic(kBoard, BLECharacteristic::PROPERTY_READ |
                                                     BLECharacteristic::PROPERTY_NOTIFY);
  board->addDescriptor(new BLE2902());
  auto* move = service->createCharacteristic(kMove, BLECharacteristic::PROPERTY_WRITE);
  move->setCallbacks(new WriteCallbacks(true));
  statusCharacteristic = service->createCharacteristic(
      kStatus, BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
  statusCharacteristic->addDescriptor(new BLE2902());
  auto* command = service->createCharacteristic(kCommand, BLECharacteristic::PROPERTY_WRITE);
  command->setCallbacks(new WriteCallbacks(false));
  publishStatus(HOMING);
  service->start();
  auto* advertising = BLEDevice::getAdvertising();
  advertising->addServiceUUID(kService);
  advertising->setScanResponse(true);
  advertising->start();
  Serial.println("Project64 gantry. Set starting pieces and a1, then enter reset-board.");
  Serial.println("USB bench controls available. Type help.");
}

void loop() {
  if (!requests) {
    delay(20);
    return;
  }
  if (disconnected.exchange(false)) {
    xQueueReset(requests);
    if (status == MOVING && moveSource == MoveSource::BLE) {
      fault("Bluetooth disconnected during motion.");
    }
    if (!connected.load()) BLEDevice::startAdvertising();
  }
  if (stopRequested.exchange(false)) fault("Emergency stop requested.");
  if (queueFault.exchange(false)) fault("BLE request queue overflow.");
  if (connected.load()) {
    hallWatching = false;
    if (benchMagnetOn || servoPwmAttached) {
      outputsOff();
      if (servoPwmAttached) {
        fault("Could not disable bench servo for app control.");
      }
    }
  } else if (benchMagnetOn && millis() - benchMagnetStarted >= kBenchMagnetPulseMs) {
    magnetBenchCommand("off");
  }
  Request request{};
  while (connected.load() && xQueueReceive(requests, &request, 0) == pdTRUE) {
    processRequest(request);
  }

  static char line[24];
  static size_t length = 0;
  static bool overflow = false;
  for (int bytes = 0; bytes < 32 && Serial.available(); ++bytes) {
    const char c = Serial.read();
    if (c == '\n') {
      line[length] = '\0';
      if (!overflow && length) processSerial(line);
      length = 0;
      overflow = false;
    } else if (c != '\r') {
      if (length + 1 < sizeof(line)) line[length++] = c;
      else overflow = true;
    }
  }
  if (status == MOVING && (moveSource != MoveSource::BLE || connected.load())) tickMotion();
  if (hallWatching) hallMonitor.update(kHallE2, kHallE3);
  // Yield to the BLE/idle tasks between pulses, including while settling.
  delay(1);
}
