// The fan's own logic for the simulated board. `npm run sim:build` turns it into ../fan.wasm.
#include "device.h"

// One file on purpose: the builder of Electrowright compiles only the main.cpp of a device.
#include "../../../lib/fan/arm.cpp"
#include "../../../lib/fan/fan.cpp"
#include "../../../lib/fan/fan_device.cpp"

EW_DEVICE(fan::FanDevice)

// For the topics in docs/mqtt-contract.md, which are the fan's and not Electrowright's.
EW_EXPORT(fan_take_report) int fan_take_report() { return device.takeReport(); }
EW_EXPORT(fan_settling) int fan_settling() { return device.settling(); }
EW_EXPORT(fan_saved_speed) int fan_saved_speed() { return device.savedSpeed(); }

// The servo arm, which is not part of the device either. Its record goes in and out byte by byte.
namespace {
fan::Arm arm;
uint8_t armRecord[fan::kArmRecordSize];
}  // namespace
EW_EXPORT(fan_arm_put) void fan_arm_put(int at, int byte) { armRecord[at] = static_cast<uint8_t>(byte); }
EW_EXPORT(fan_arm_get) int fan_arm_get(int at) { return armRecord[at]; }
EW_EXPORT(fan_arm_boot) void fan_arm_boot(int length) { arm.boot(armRecord, static_cast<size_t>(length)); }
EW_EXPORT(fan_arm_take) int fan_arm_take() { return arm.take(armRecord) ? static_cast<int>(fan::kArmRecordSize) : 0; }
EW_EXPORT(fan_arm_command) void fan_arm_command(int position, uint32_t now) {
  arm.command(static_cast<fan::Position>(position), now);
}
EW_EXPORT(fan_arm_calibrate) int fan_arm_calibrate(int center, int up, int down, int reverse, int hold) {
  fan::Calibration calibration;
  calibration.center = center;
  calibration.up = up;
  calibration.down = down;
  calibration.reverse = reverse != 0;
  calibration.hold = hold != 0;
  return arm.calibrate(calibration);
}
EW_EXPORT(fan_arm_update) int fan_arm_update(uint32_t now) { return arm.update(now); }
EW_EXPORT(fan_arm_pulse) int fan_arm_pulse() { return arm.pulse(); }
EW_EXPORT(fan_arm_position) int fan_arm_position() { return static_cast<int>(arm.position()); }
EW_EXPORT(fan_arm_calibration) int fan_arm_calibration(int field) {
  const fan::Calibration& c = arm.calibration();
  const int fields[] = {c.center, c.up, c.down, c.reverse, c.hold};
  return fields[field];
}
