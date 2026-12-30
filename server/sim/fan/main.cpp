// The fan's own logic for the simulated board. `npm run sim:build` turns it into ../fan.wasm.
#include "device.h"

// One file on purpose: the builder of Electrowright compiles only the main.cpp of a device.
#include "../../../lib/fan/fan.cpp"
#include "../../../lib/fan/fan_device.cpp"

EW_DEVICE(fan::FanDevice)

// For the topics in docs/mqtt-contract.md, which are the fan's and not Electrowright's.
EW_EXPORT(fan_take_report) int fan_take_report() { return device.takeReport(); }
EW_EXPORT(fan_settling) int fan_settling() { return device.settling(); }
EW_EXPORT(fan_saved_speed) int fan_saved_speed() { return device.savedSpeed(); }
