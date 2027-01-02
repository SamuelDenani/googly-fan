// The servo arm that engages and frees the oscillation. Hardware-free, and apart from the fan on purpose:
// nothing here can reach a relay, the saved speed or the restart guard. Behaviour: docs/mqtt-contract.md.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace fan {

// Fixed limits, in degrees: no centre plus travel can pass kMaxAngle.
constexpr int kMaxCenter = 30;
constexpr int kMaxTravel = 60;
constexpr int kMaxAngle = kMaxCenter + kMaxTravel;
// The pulse for 0 degrees, and what each degree adds to it (SG90, about).
constexpr int kNeutralUs = 1500;
constexpr int kUsPerDegree = 10;
constexpr int kMinPulseUs = kNeutralUs - kMaxAngle * kUsPerDegree;
constexpr int kMaxPulseUs = kNeutralUs + kMaxAngle * kUsPerDegree;

constexpr uint32_t kArmStepMs = 20;  // one servo pulse
constexpr int kArmStepUs = 12;       // 60 degrees per second
constexpr uint32_t kArmSettleMs = 1000;
constexpr size_t kArmRecordSize = 8;

enum class Position : int8_t { kDown = -1, kCenter = 0, kUp = 1 };

struct Calibration {
  int center = 0;  // from the middle of the servo
  int up = 15;     // from the centre
  int down = 15;
  bool reverse = false;  // swaps the side that up and down turn to
  bool hold = false;     // keep the signal on after arriving
};

// "up", "center" or "down", and nothing when retained.
bool parsePosition(bool retained, const char* payload, size_t len, Position& out);
const char* positionName(Position position);
// "center,up,down,reverse,hold", and nothing when retained or outside the limits.
bool parseCalibration(bool retained, const char* payload, size_t len, Calibration& out);

class Arm {
 public:
  // Call once, with what flash holds (len 0: nothing). Never moves the arm.
  void boot(const uint8_t* data, size_t len);
  // Counts from the next command on. Refuses anything outside the limits.
  bool calibrate(const Calibration& calibration);
  void command(Position position, uint32_t now);
  // Call every loop. True once when the arm arrives, and position() has to be reported.
  bool update(uint32_t now);
  // Pulse to send right now, in microseconds. 0: no signal, the servo is loose.
  int pulse() const { return driving_ ? us_ : 0; }
  // Where it last arrived. Commanded, not measured: a hobby servo does not answer.
  Position position() const { return reached_; }
  const Calibration& calibration() const { return calibration_; }
  // True when flash is out of date; fills the record to store.
  bool take(uint8_t (&record)[kArmRecordSize]);

 private:
  int pulseFor(Position position) const;

  Calibration calibration_;
  Position target_ = Position::kCenter;
  Position reached_ = Position::kCenter;
  int us_ = kNeutralUs;
  int goal_ = kNeutralUs;
  bool driving_ = false;
  bool moving_ = false;
  bool dirty_ = false;
  uint32_t since_ = 0;
};

}  // namespace fan
