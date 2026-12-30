#include "fan_device.h"

#include "ew_json.h"

namespace fan {

namespace {

constexpr float kLow = 0;
constexpr float kHigh = 1;

constexpr ew::Identity kIdentity = {"fan", "googly-fan", "esp8266-nodemcu", "1.1.0"};

constexpr ew::Pin kPins[FanDevice::kPinCount] = {
    {"D1", ew::Dir::Out, ew::Signal::Digital, kHigh, 0},
    {"D2", ew::Dir::Out, ew::Signal::Digital, kHigh, 0},
    {"D3", ew::Dir::In, ew::Signal::Digital, 0, 0},
    {"D5", ew::Dir::In, ew::Signal::Digital, 0, 0},
};

}  // namespace

FanDevice::FanDevice() : ew::Device(kIdentity, kPins, kPinCount) {}

void FanDevice::onBoot(const ew::SavedState& saved) {
  controller_ = Controller();
  button_ = Button();
  switch_ = Switch();
  memory_ = Memory();
  asked_ = -1;
  report_ = hold_ = false;
  // Asked for, not engaged: the relay waits for the dead time, and the shell saves this boot
  // before that, so it is on record when the motor can pull the supply down.
  controller_.request(memory_.boot(saved.data, saved.length), now());
  keep();
}

void FanDevice::onCommand(const char* name, const char* value) {
  if (!ew::equal(name, kSpeedCommand)) return;
  const int speed = parseSpeed(value, ew::length(value));
  if (speed >= 0) asked_ = speed;
}

void FanDevice::onTick() {
  const Press press = button_.update(known(kButton) && value(kButton) == kLow, now());
  if (press == Press::kShort) command((controller_.target() + 1) % 3);
  if (press == Press::kHold) hold_ = true;
  if (known(kSwitch)) {  // its first position is the one found at power-up
    const int switched = switch_.update(value(kSwitch) == kLow, now());
    if (switched >= 0) command(switched);
  }
  if (asked_ >= 0) command(asked_);
  asked_ = -1;
  if (controller_.update(now())) report_ = true;
  drive(controller_.engaged());
  memory_.update(now());
  keep();
}

void FanDevice::command(int speed) {
  controller_.request(speed, now());
  memory_.command(speed);
}

// Releases before engaging, so both are never on.
void FanDevice::drive(int speed) {
  if (speed != 1) set(kSpeed1Relay, kHigh);
  if (speed != 2) set(kSpeed2Relay, kHigh);
  if (speed == 1) set(kSpeed1Relay, kLow);
  if (speed == 2) set(kSpeed2Relay, kLow);
}

void FanDevice::keep() {
  uint8_t record[kRecordSize];
  if (memory_.take(record)) save(record, sizeof(record));
}

bool FanDevice::takeReport() {
  const bool report = report_;
  report_ = false;
  return report;
}

bool FanDevice::takeHold() {
  const bool hold = hold_;
  hold_ = false;
  return hold;
}

}  // namespace fan
