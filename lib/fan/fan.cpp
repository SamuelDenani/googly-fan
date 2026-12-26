#include "fan.h"

#include <string.h>

namespace fan {

int parseSpeed(const char* payload, size_t len) {
  if (len != 1 || payload[0] < '0' || payload[0] > '2') return -1;
  return payload[0] - '0';
}

int parsePort(const char* text) {
  long port = 0;
  for (const char* c = text; *c; ++c) {
    if (*c < '0' || *c > '9') return 0;
    port = port * 10 + (*c - '0');
    if (port > 65535) return 0;
  }
  return port;
}

bool sameOrigin(const char* origin, const char* host) {
  if (origin[0] == '\0') return true;
  return strncmp(origin, "http://", 7) == 0 && strcmp(origin + 7, host) == 0;
}

void Controller::request(int speed, uint32_t now) {
  if (speed < 0 || speed > 2) return;
  if (speed == target_) {
    if (!waiting_) report_ = true;  // confirm, without touching the relays
    return;
  }
  target_ = speed;
  engaged_ = 0;
  waiting_ = true;
  since_ = now;
}

bool Controller::update(uint32_t now) {
  if (waiting_ && now - since_ >= kDeadTimeMs) {
    waiting_ = false;
    engaged_ = target_;
    report_ = true;
  }
  const bool report = report_;
  report_ = false;
  return report;
}

Press Button::update(bool down, uint32_t now) {
  if (down != raw_) {
    raw_ = down;
    changedAt_ = now;
  }
  if (raw_ != down_ && now - changedAt_ >= kDebounceMs) {
    down_ = raw_;
    if (down_) {
      downAt_ = now;
      held_ = false;
    } else if (!held_) {
      return Press::kShort;
    }
  }
  if (down_ && !held_ && now - downAt_ >= kHoldMs) {
    held_ = true;
    return Press::kHold;
  }
  return Press::kNone;
}

int Switch::update(bool closed, uint32_t now) {
  if (!started_) {
    started_ = true;
    raw_ = closed_ = closed;
    return -1;
  }
  if (closed != raw_) {
    raw_ = closed;
    changedAt_ = now;
  }
  if (raw_ == closed_ || now - changedAt_ < kDebounceMs) return -1;
  closed_ = raw_;
  return closed_ ? 1 : 0;
}

}  // namespace fan
