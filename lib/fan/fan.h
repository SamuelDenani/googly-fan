// Hardware-free fan and button logic. Behaviour is specified in docs/mqtt-contract.md.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace fan {

constexpr uint32_t kDeadTimeMs = 500;
constexpr uint32_t kDebounceMs = 30;
constexpr uint32_t kHoldMs = 5000;
constexpr uint32_t kStableMs = 60000;
constexpr uint8_t kMaxUnstableBoots = 3;
constexpr size_t kRecordSize = 4;

// Returns 0, 1 or 2; -1 for anything else.
int parseSpeed(const char* payload, size_t len);

// Same, for a message on the command topic: retained ones are never obeyed.
int parseCommand(bool retained, const char* payload, size_t len);

class Controller {
 public:
  void request(int speed, uint32_t now);
  void next(uint32_t now) { request((target_ + 1) % 3, now); }
  // Call every loop. True once when the state has to be reported.
  bool update(uint32_t now);
  // Relay to engage right now: 0 means both off (also during the dead time).
  int engaged() const { return engaged_; }
  // Speed last asked for, engaged or not yet.
  int target() const { return target_; }
  // True during the dead time, while engaged() is not yet the target.
  bool settling() const { return waiting_; }

 private:
  int target_ = 0;
  int engaged_ = 0;
  bool waiting_ = false;
  bool report_ = false;
  uint32_t since_ = 0;
};

// What survives a restart: the last commanded speed and the boots in a row that did not
// stay up for kStableMs. The caller stores the record from take(), replacing the old one
// atomically.
class Memory {
 public:
  // Call once, with what flash holds (len 0: nothing). Returns the speed to restore.
  int boot(const uint8_t* data, size_t len);
  // User commands only: an off forced by the firmware must not come here.
  void command(int speed);
  // Call every loop with the time since boot.
  void update(uint32_t uptime);
  // True when flash is out of date; fills the record to store.
  bool take(uint8_t (&record)[kRecordSize]);
  // Restart loop: the saved speed is not being restored.
  bool held() const { return held_; }
  // Last commanded speed.
  int speed() const { return speed_; }

 private:
  uint8_t speed_ = 0;
  uint8_t boots_ = 0;
  bool held_ = false;
  bool stable_ = false;
  bool dirty_ = false;
};

// Port typed in a form: 1..65535, digits only. 0 means invalid.
int parsePort(const char* text);

// CSRF check: no Origin (not a browser form) or exactly this board.
bool sameOrigin(const char* origin, const char* host);

enum class Press { kNone, kShort, kHold };

class Button {
 public:
  // kShort fires on release, kHold fires once while still held.
  Press update(bool down, uint32_t now);

 private:
  bool raw_ = false;
  bool down_ = false;
  bool held_ = false;
  uint32_t changedAt_ = 0;
  uint32_t downAt_ = 0;
};

// Latching switch. Only a change of position commands anything, so the app, MCP and
// the button win in between, and the position found at power-up is ignored.
class Switch {
 public:
  // Speed requested by a change (closed: 1, opened: 0), or -1. Change the two values here.
  int update(bool closed, uint32_t now);

 private:
  bool started_ = false;
  bool raw_ = false;
  bool closed_ = false;
  uint32_t changedAt_ = 0;
};

}  // namespace fan
