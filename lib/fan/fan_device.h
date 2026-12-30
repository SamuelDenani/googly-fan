// The whole fan as an Electrowright device: what goes in is pin levels, commands and time, what
// comes out is pin levels and what to save. The board (src/main.cpp) and the simulated one
// (server/sim) run this same code. Behaviour: docs/mqtt-contract.md.
#pragma once
#include "electrowright.h"
#include "fan.h"

namespace fan {

class FanDevice : public ew::Device {
 public:
  // Values are pin levels, as wired: the relay module is active LOW, and the button and the
  // switch pull their pin to GND.
  enum : uint8_t { kSpeed1Relay, kSpeed2Relay, kButton, kSwitch, kPinCount };

  // The only command. Its value is "0", "1" or "2"; anything else is ignored.
  static constexpr char kSpeedCommand[] = "speed";

  FanDevice();

  // Relay to engage right now: 0 means both off (also during the dead time).
  int engaged() const { return controller_.engaged(); }
  // True during the dead time.
  bool settling() const { return controller_.settling(); }
  // Restart loop: off until a new command.
  bool held() const { return memory_.held(); }
  // Last commanded speed, the one that survives a restart.
  int savedSpeed() const { return memory_.speed(); }

  // True once when the state has to be reported.
  bool takeReport();
  // True once when the button was held for kHoldMs.
  bool takeHold();

 protected:
  void onBoot(const ew::SavedState& saved) override;
  void onCommand(const char* name, const char* value) override;
  void onTick() override;

 private:
  // Every user command (app, MCP, button, switch) goes through here, so it gets saved.
  void command(int speed);
  void drive(int speed);
  void keep();

  Controller controller_;
  Button button_;
  Switch switch_;
  Memory memory_;
  int asked_ = -1;  // the last command since the previous tick
  bool report_ = false;
  bool hold_ = false;
};

}  // namespace fan
