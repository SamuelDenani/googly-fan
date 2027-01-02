#include "arm.h"

namespace fan {

namespace {

constexpr uint8_t kArmMagic = 0xA6;
constexpr Position kPositions[] = {Position::kDown, Position::kCenter, Position::kUp};

bool within(int value, int low, int high) { return value >= low && value <= high; }

bool valid(const Calibration& c) {
  return within(c.center, -kMaxCenter, kMaxCenter) && within(c.up, 0, kMaxTravel) &&
         within(c.down, 0, kMaxTravel);
}

// Never zero for an empty record, so erased or half-written flash does not pass.
uint8_t armCheck(const uint8_t* data) {
  uint8_t sum = 0x5A;
  for (size_t i = 0; i + 1 < kArmRecordSize; ++i) sum = static_cast<uint8_t>(sum * 31 + data[i]);
  return sum;
}

bool same(const char* name, const char* payload, size_t len) {
  size_t i = 0;
  while (i < len && name[i] != '\0' && name[i] == payload[i]) ++i;
  return i == len && name[i] == '\0';
}

}  // namespace

const char* positionName(Position position) {
  return position == Position::kUp ? "up" : position == Position::kDown ? "down" : "center";
}

bool parsePosition(bool retained, const char* payload, size_t len, Position& out) {
  if (retained) return false;
  for (const Position position : kPositions) {
    if (!same(positionName(position), payload, len)) continue;
    out = position;
    return true;
  }
  return false;
}

bool parseCalibration(bool retained, const char* payload, size_t len, Calibration& out) {
  if (retained) return false;
  int fields[5];
  size_t at = 0;
  for (int i = 0; i < 5; ++i) {
    if (i > 0 && (at >= len || payload[at++] != ',')) return false;
    const bool negative = at < len && payload[at] == '-';
    if (negative) ++at;
    const size_t first = at;
    int value = 0;
    while (at < len && at - first < 2 && within(payload[at], '0', '9')) value = value * 10 + (payload[at++] - '0');
    if (at == first) return false;
    fields[i] = negative ? -value : value;
  }
  if (at != len || !within(fields[3], 0, 1) || !within(fields[4], 0, 1)) return false;
  Calibration read;
  read.center = fields[0];
  read.up = fields[1];
  read.down = fields[2];
  read.reverse = fields[3] == 1;
  read.hold = fields[4] == 1;
  if (!valid(read)) return false;
  out = read;
  return true;
}

void Arm::boot(const uint8_t* data, size_t len) {
  *this = Arm();
  if (len != kArmRecordSize || data[0] != kArmMagic || data[7] != armCheck(data)) return;
  Calibration saved;
  saved.center = data[1] - kMaxCenter;
  saved.up = data[2];
  saved.down = data[3];
  saved.reverse = (data[4] & 1) != 0;
  saved.hold = (data[4] & 2) != 0;
  const int angle = data[6] - kMaxAngle;
  if (!valid(saved) || data[5] > 2 || !within(angle, -kMaxAngle, kMaxAngle)) return;
  calibration_ = saved;
  target_ = reached_ = kPositions[data[5]];
  us_ = goal_ = kNeutralUs + angle * kUsPerDegree;
}

bool Arm::calibrate(const Calibration& calibration) {
  if (!valid(calibration)) return false;
  calibration_ = calibration;
  dirty_ = true;
  return true;
}

int Arm::pulseFor(Position position) const {
  int travel = position == Position::kUp ? calibration_.up : position == Position::kDown ? -calibration_.down : 0;
  if (calibration_.reverse) travel = -travel;
  return kNeutralUs + (calibration_.center + travel) * kUsPerDegree;
}

void Arm::command(Position position, uint32_t now) {
  const int goal = pulseFor(position);
  // Saved before it moves: after a power cut in between, the next move starts from the wrong place,
  // but never from further away than this one was.
  if (position != target_ || goal != goal_) dirty_ = true;
  target_ = position;
  goal_ = goal;
  if (!moving_) since_ = now;  // a burst of commands does not hold it still
  driving_ = moving_ = true;
}

bool Arm::update(uint32_t now) {
  if (!driving_) return false;
  if (!moving_) {
    if (!calibration_.hold && now - since_ >= kArmSettleMs) driving_ = false;
    return false;
  }
  if (now - since_ < kArmStepMs) return false;
  since_ = now;  // one step however late this is called: a stalled loop never makes it jump
  const int left = goal_ - us_;
  us_ += left > kArmStepUs ? kArmStepUs : left < -kArmStepUs ? -kArmStepUs : left;
  if (us_ != goal_) return false;
  moving_ = false;
  reached_ = target_;
  return true;
}

bool Arm::take(uint8_t (&record)[kArmRecordSize]) {
  if (!dirty_) return false;
  dirty_ = false;
  record[0] = kArmMagic;
  record[1] = static_cast<uint8_t>(calibration_.center + kMaxCenter);
  record[2] = static_cast<uint8_t>(calibration_.up);
  record[3] = static_cast<uint8_t>(calibration_.down);
  record[4] = static_cast<uint8_t>((calibration_.reverse ? 1 : 0) | (calibration_.hold ? 2 : 0));
  record[5] = static_cast<uint8_t>(static_cast<int>(target_) + 1);
  record[6] = static_cast<uint8_t>((goal_ - kNeutralUs) / kUsPerDegree + kMaxAngle);
  record[7] = armCheck(record);
  return true;
}

}  // namespace fan
