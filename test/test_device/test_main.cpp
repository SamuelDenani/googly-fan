// FanDevice against the loop it replaced: the same levels, commands and time must move the relays,
// report and save at the same moments.
#include <string.h>
#include <unity.h>

#include <initializer_list>

#include "fan_device.h"

using fan::FanDevice;

void setUp() {}
void tearDown() {}

namespace {

constexpr int kLow = 0;
constexpr int kHigh = 1;

struct Flash {
  uint8_t data[fan::kRecordSize] = {};
  size_t len = 0;
  int writes = 0;
};

// loop() and setup() of src/main.cpp as they were before FanDevice, with no board under them.
struct OldLoop {
  explicit OldLoop(Flash& f) : flash(f) {
    controller.request(memory.boot(flash.data, flash.len), 0);
    save();
  }
  void save() {
    uint8_t record[fan::kRecordSize];
    if (!memory.take(record)) return;
    if (flash.len != sizeof(record) || memcmp(flash.data, record, sizeof(record)) != 0) ++flash.writes;
    memcpy(flash.data, record, sizeof(record));
    flash.len = sizeof(record);
  }
  void command(int speed, uint32_t now) {
    controller.request(speed, now);
    memory.command(speed);
  }
  void loop(int buttonPin, int switchPin, int pendingSpeed, uint32_t now) {
    const fan::Press press = button.update(buttonPin == kLow, now);
    if (press == fan::Press::kShort) command((controller.target() + 1) % 3, now);
    const int switched = latch.update(switchPin == kLow, now);
    if (switched >= 0) command(switched, now);
    if (pendingSpeed >= 0) command(pendingSpeed, now);
    reported = controller.update(now);
    memory.update(now);
    save();
    held = press == fan::Press::kHold;
  }

  Flash& flash;
  fan::Controller controller;
  fan::Button button;
  fan::Switch latch;
  fan::Memory memory;
  bool reported = false;
  bool held = false;
};

// The board around a FanDevice: pins that remember what was written, and flash.
struct Board {
  explicit Board(Flash& f) : flash(f) {
    memcpy(saved.data, flash.data, flash.len);
    saved.length = flash.len;
    device.boot(saved, 0);
    carryOut();
  }
  void carryOut() {
    ew::Effect effect;
    while (device.next(effect)) {
      if (effect.type == ew::Effect::Type::SetPin) {
        relay[effect.pin] = static_cast<int>(effect.value);
        if (relay[0] == kLow && relay[1] == kLow) everBoth = true;
      } else if (effect.type == ew::Effect::Type::Save) {
        saved = *effect.saved;
        if (flash.len != saved.length || memcmp(flash.data, saved.data, saved.length) != 0) ++flash.writes;
        memcpy(flash.data, saved.data, saved.length);
        flash.len = saved.length;
      } else {
        ++published;
      }
    }
  }
  void loop(int buttonPin, int switchPin, int pendingSpeed, uint32_t now) {
    device.input(ew::Event::reading(FanDevice::kButton, buttonPin), now);
    device.input(ew::Event::reading(FanDevice::kSwitch, switchPin), now);
    if (pendingSpeed >= 0) command(pendingSpeed, now);
    device.tick(now);
    carryOut();
  }
  void command(int speed, uint32_t now) {
    const char value[] = {static_cast<char>('0' + speed), '\0'};
    device.input(ew::Event::command(FanDevice::kSpeedCommand, value), now);
  }
  int engaged() const { return relay[0] == kLow ? 1 : relay[1] == kLow ? 2 : 0; }

  Flash& flash;
  FanDevice device;
  ew::SavedState saved{};
  int relay[2] = {kHigh, kHigh};
  bool everBoth = false;
  int published = 0;
};

uint32_t seed = 1;
uint32_t roll(uint32_t below) {
  seed = seed * 1103515245u + 12345u;
  return (seed >> 16) % below;
}

}  // namespace

// Thousands of boots, some too short to be stable, with presses, bounces, holds, the switch and
// commands at random moments.
void test_does_what_the_old_loop_did() {
  Flash oldFlash, newFlash;
  int moves = 0, holds = 0, guarded = 0;
  for (int boot = 0; boot < 3000; ++boot) {
    OldLoop before(oldFlash);
    Board after(newFlash);
    TEST_ASSERT_EQUAL(before.memory.held(), after.device.held());
    guarded += before.memory.held();
    int button = kHigh, latch = roll(2) ? kHigh : kLow;
    uint32_t now = 0;
    const uint32_t end = roll(3) ? roll(60000) : 60000 + roll(20000);
    uint32_t buttonAt = 200 + roll(3000), latchAt = roll(9000), commandAt = roll(9000);
    while (now < end) {
      now += 1 + roll(12);
      int pending = -1;
      if (now >= buttonAt) {
        button = !button;
        const uint32_t kind = roll(10);
        buttonAt = now + (kind < 3 ? roll(35) : kind < 9 ? roll(3000) : 5000 + roll(2000));
      }
      if (now >= latchAt) {
        latch = !latch;
        latchAt = now + (roll(3) ? roll(9000) : roll(40));
      }
      if (now >= commandAt) {
        pending = roll(3);
        commandAt = now + (roll(3) ? roll(9000) : roll(600));
      }
      const int engaged = before.controller.engaged();
      before.loop(button, latch, pending, now);
      after.loop(button, latch, pending, now);
      moves += engaged != before.controller.engaged();
      holds += before.held;
      TEST_ASSERT_EQUAL(before.controller.engaged(), after.engaged());
      TEST_ASSERT_EQUAL(before.controller.engaged(), after.device.engaged());
      TEST_ASSERT_EQUAL(before.controller.settling(), after.device.settling());
      TEST_ASSERT_EQUAL(before.reported, after.device.takeReport());
      TEST_ASSERT_EQUAL(before.held, after.device.takeHold());
      TEST_ASSERT_EQUAL(oldFlash.writes, newFlash.writes);
      TEST_ASSERT_EQUAL_MEMORY(oldFlash.data, newFlash.data, sizeof(oldFlash.data));
    }
    TEST_ASSERT_FALSE(after.everBoth);
  }
  // The walk went through what matters.
  TEST_ASSERT_GREATER_THAN(10000, moves);
  TEST_ASSERT_GREATER_THAN(100, holds);
  TEST_ASSERT_GREATER_THAN(20, guarded);
}

void test_a_new_command_replaces_one_not_yet_taken() {
  Flash flash;
  Board board(flash);
  board.command(1, 10);
  board.command(2, 10);
  board.loop(kHigh, kHigh, -1, 11);
  TEST_ASSERT_EQUAL(0, board.engaged());
  board.loop(kHigh, kHigh, -1, 511);
  TEST_ASSERT_EQUAL(2, board.engaged());
}

void test_other_commands_are_ignored() {
  Flash flash;
  Board board(flash);
  board.loop(kHigh, kHigh, -1, 1);
  board.device.takeReport();
  for (const char* value : {"", "3", "-", "12", "1\n", " 1", "on"}) {
    board.device.input(ew::Event::command(FanDevice::kSpeedCommand, value), 2);
  }
  board.device.input(ew::Event::command("light", "1"), 2);
  board.loop(kHigh, kHigh, -1, 3);
  TEST_ASSERT_FALSE(board.device.settling());
  TEST_ASSERT_FALSE(board.device.takeReport());
  TEST_ASSERT_EQUAL(0, board.device.savedSpeed());
}

void test_the_first_reading_commands_nothing() {
  Flash flash;
  Board board(flash);
  board.device.tick(1);  // before any pin was read
  for (uint32_t now = 2; now < 3000; now += 10) board.loop(kHigh, kLow, -1, now);
  TEST_ASSERT_EQUAL(0, board.engaged());
  board.loop(kHigh, kHigh, -1, 3000);
  board.loop(kHigh, kLow, -1, 3010);  // a bounce
  board.loop(kHigh, kLow, -1, 3100);
  TEST_ASSERT_EQUAL(0, board.device.savedSpeed());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_does_what_the_old_loop_did);
  RUN_TEST(test_a_new_command_replaces_one_not_yet_taken);
  RUN_TEST(test_other_commands_are_ignored);
  RUN_TEST(test_the_first_reading_commands_nothing);
  return UNITY_END();
}
