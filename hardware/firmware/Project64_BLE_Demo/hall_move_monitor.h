#pragma once

#include <Arduino.h>

class HallMoveMonitor {
 public:
  // Active-low inputs, each with an external pull-up to 3.3 V.
  const char* update(int e2Pin, int e3Pin) {
    const uint8_t reading = (digitalRead(e2Pin) == LOW ? 1 : 0) |
                            (digitalRead(e3Pin) == LOW ? 2 : 0);
    const uint32_t now = millis();
    if (reading != candidate_) {
      candidate_ = reading;
      candidateSince_ = now;
    }
    if (reading == stable_ || now - candidateSince_ < 100) return nullptr;
    stable_ = reading;
    Serial.printf("HALL e2=%u e3=%u\n", (reading & 1) ? 1u : 0u, (reading & 2) ? 1u : 0u);

    if (reading == 3) {
      lastSquare_ = 0;
      Serial.println("HALL both squares occupied. Leave one magnetic piece on the test squares.");
      return nullptr;
    }
    if (reading == 0) {
      if (lastSquare_) Serial.printf("HALL lifted: %s\n", lastSquare_ == 1 ? "e2" : "e3");
      return nullptr;
    }

    const char* move = nullptr;
    if (!lastSquare_) {
      Serial.printf("HALL ready: %s\n", reading == 1 ? "e2" : "e3");
    } else if (reading != lastSquare_) {
      move = reading == 2 ? "e2e3" : "e3e2";
      Serial.printf("HALL move detected: %s\n", move);
    }
    lastSquare_ = reading;
    return move;
  }

 private:
  uint8_t candidate_ = 255;
  uint8_t stable_ = 255;
  uint8_t lastSquare_ = 0;
  uint32_t candidateSince_ = 0;
};
