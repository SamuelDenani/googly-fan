// The servo arm of docs/mqtt-contract.md: moves only when told, slowly, and never past the limits.
#include <string.h>
#include <unity.h>

#include <initializer_list>

#include "arm.h"

using fan::Arm;
using fan::Calibration;
using fan::Position;

void setUp() {}
void tearDown() {}

namespace {

// Runs the loop every 5 ms until the arm arrives, and checks each step on the way.
uint32_t arrive(Arm& arm, uint32_t now) {
  for (const uint32_t end = now + 5000; now < end; now += 5) {
    const int before = arm.pulse();
    const bool arrived = arm.update(now);
    TEST_ASSERT_INT_WITHIN(fan::kArmStepUs, before, arm.pulse());
    TEST_ASSERT_TRUE(arm.pulse() >= fan::kMinPulseUs && arm.pulse() <= fan::kMaxPulseUs);
    if (arrived) return now;
  }
  TEST_FAIL_MESSAGE("never arrived");
  return now;
}

Calibration calibration(int center, int up, int down, bool reverse = false, bool hold = false) {
  Calibration c;
  c.center = center;
  c.up = up;
  c.down = down;
  c.reverse = reverse;
  c.hold = hold;
  return c;
}

bool parse(const char* text, Calibration& out) { return fan::parseCalibration(false, text, strlen(text), out); }

}  // namespace

void test_sends_nothing_until_a_command() {
  Arm arm;
  arm.boot(nullptr, 0);
  TEST_ASSERT_TRUE(arm.calibrate(calibration(5, 20, 20, false, true)));
  for (uint32_t now = 0; now < 120000; now += 5) {
    TEST_ASSERT_FALSE(arm.update(now));
    TEST_ASSERT_EQUAL(0, arm.pulse());
  }
}

void test_ramps_up_and_down_around_the_center() {
  Arm arm;
  arm.boot(nullptr, 0);
  arm.command(Position::kUp, 1000);
  TEST_ASSERT_EQUAL(1500, arm.pulse());  // starts from where it is
  uint32_t now = arrive(arm, 1000);
  TEST_ASSERT_EQUAL(1650, arm.pulse());
  TEST_ASSERT_TRUE(arm.position() == Position::kUp);
  TEST_ASSERT_INT_WITHIN(30, 1260, now);  // 15 degrees at 60 per second

  arm.command(Position::kDown, now);
  TEST_ASSERT_TRUE(arm.position() == Position::kUp);  // until it arrives
  now = arrive(arm, now);
  TEST_ASSERT_EQUAL(1350, arm.pulse());
  arm.command(Position::kCenter, now);
  arrive(arm, now);
  TEST_ASSERT_EQUAL(1500, arm.pulse());
}

void test_reverse_swaps_the_sides() {
  Arm arm;
  arm.boot(nullptr, 0);
  arm.calibrate(calibration(10, 20, 5, true));
  arm.command(Position::kUp, 0);
  const uint32_t now = arrive(arm, 0);
  TEST_ASSERT_EQUAL(1400, arm.pulse());
  arm.command(Position::kDown, now);
  arrive(arm, now);
  TEST_ASSERT_EQUAL(1650, arm.pulse());
}

void test_signal_is_cut_after_arriving_unless_held() {
  Arm arm;
  arm.boot(nullptr, 0);
  arm.command(Position::kUp, 0);
  uint32_t now = arrive(arm, 0);
  arm.update(now + fan::kArmSettleMs - 1);
  TEST_ASSERT_EQUAL(1650, arm.pulse());
  arm.update(now + fan::kArmSettleMs);
  TEST_ASSERT_EQUAL(0, arm.pulse());

  arm.calibrate(calibration(0, 15, 15, false, true));
  arm.update(now += 5000);
  TEST_ASSERT_EQUAL(0, arm.pulse());  // turning hold on moves nothing by itself
  arm.command(Position::kUp, now);
  now = arrive(arm, now);
  arm.update(now += 600000);
  TEST_ASSERT_EQUAL(1650, arm.pulse());
  arm.calibrate(calibration(0, 15, 15));
  arm.update(now += 5);
  TEST_ASSERT_EQUAL(0, arm.pulse());
}

void test_calibration_counts_from_the_next_command() {
  Arm arm;
  arm.boot(nullptr, 0);
  arm.calibrate(calibration(0, 15, 15, false, true));
  arm.command(Position::kUp, 0);
  uint32_t now = arrive(arm, 0);
  arm.calibrate(calibration(0, 40, 15, false, true));
  arm.update(now += 1000);
  TEST_ASSERT_EQUAL(1650, arm.pulse());
  arm.command(Position::kUp, now);
  arrive(arm, now);
  TEST_ASSERT_EQUAL(1900, arm.pulse());
}

void test_a_new_command_on_the_way_turns_back_without_a_jump() {
  Arm arm;
  arm.boot(nullptr, 0);
  arm.calibrate(calibration(0, 60, 60));
  arm.command(Position::kUp, 0);
  uint32_t now = 0;
  for (; now < 400; now += 5) TEST_ASSERT_FALSE(arm.update(now));
  const int before = arm.pulse();
  TEST_ASSERT_TRUE(before > 1500 && before < 2100);
  arm.command(Position::kDown, now);
  TEST_ASSERT_EQUAL(before, arm.pulse());
  arrive(arm, now);
  TEST_ASSERT_EQUAL(900, arm.pulse());
}

void test_a_stalled_loop_and_a_burst_of_commands() {
  Arm arm;
  arm.boot(nullptr, 0);
  arm.command(Position::kUp, 0);
  arm.update(30000);
  TEST_ASSERT_EQUAL(1500 + fan::kArmStepUs, arm.pulse());
  uint32_t now = 30000;
  for (int i = 0; i < 400 && arm.position() != Position::kUp; ++i) {
    arm.command(Position::kUp, now += 5);
    arm.update(now);
  }
  TEST_ASSERT_TRUE(arm.position() == Position::kUp);
}

void test_survives_millis_rollover() {
  Arm arm;
  arm.boot(nullptr, 0);
  uint32_t now = UINT32_MAX - 60;
  arm.command(Position::kUp, now);
  bool arrived = false;
  for (int i = 0; i < 200 && !arrived; ++i) arrived = arm.update(now += 5);
  TEST_ASSERT_TRUE(arrived);
  TEST_ASSERT_EQUAL(1650, arm.pulse());
}

void test_restart_keeps_the_calibration_and_the_position_and_stays_still() {
  Arm arm;
  arm.boot(nullptr, 0);
  arm.calibrate(calibration(-12, 33, 44, true, true));
  arm.command(Position::kDown, 0);
  arrive(arm, 0);
  uint8_t record[fan::kArmRecordSize];
  TEST_ASSERT_TRUE(arm.take(record));
  TEST_ASSERT_FALSE(arm.take(record));
  arm.command(Position::kDown, 5000);  // the same again writes nothing
  TEST_ASSERT_FALSE(arm.take(record));

  Arm after;
  after.boot(record, sizeof(record));
  for (uint32_t now = 0; now < 5000; now += 5) {
    TEST_ASSERT_FALSE(after.update(now));
    TEST_ASSERT_EQUAL(0, after.pulse());  // held before, and still not driven
  }
  TEST_ASSERT_TRUE(after.position() == Position::kDown);
  const Calibration& c = after.calibration();
  TEST_ASSERT_TRUE(c.center == -12 && c.up == 33 && c.down == 44 && c.reverse && c.hold);
  after.command(Position::kDown, 5000);
  TEST_ASSERT_EQUAL(1500 + (-12 + 44) * 10, after.pulse());  // continues from there, no jump
}

void test_damaged_flash_means_defaults() {
  Arm arm;
  arm.boot(nullptr, 0);
  arm.calibrate(calibration(3, 30, 30));
  uint8_t good[fan::kArmRecordSize];
  arm.take(good);
  for (size_t i = 0; i < sizeof(good); ++i) {
    for (int bit = 0; bit < 8; ++bit) {
      uint8_t bad[fan::kArmRecordSize];
      memcpy(bad, good, sizeof(bad));
      bad[i] ^= 1 << bit;
      arm.boot(bad, sizeof(bad));
      TEST_ASSERT_EQUAL(15, arm.calibration().up);
      TEST_ASSERT_EQUAL(0, arm.calibration().center);
    }
  }
  const uint8_t erased[fan::kArmRecordSize] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  arm.boot(erased, sizeof(erased));
  TEST_ASSERT_EQUAL(15, arm.calibration().up);
  arm.boot(good, sizeof(good) - 1);
  TEST_ASSERT_EQUAL(15, arm.calibration().up);
  arm.boot(good, sizeof(good));
  TEST_ASSERT_EQUAL(30, arm.calibration().up);
}

void test_limits_hold_at_every_extreme() {
  for (const int center : {-30, 30}) {
    for (const bool reverse : {false, true}) {
      Arm arm;
      arm.boot(nullptr, 0);
      TEST_ASSERT_TRUE(arm.calibrate(calibration(center, 60, 60, reverse)));
      uint32_t now = 0;
      for (const Position p : {Position::kUp, Position::kDown, Position::kCenter}) {
        arm.command(p, now);
        now = arrive(arm, now);
      }
    }
  }
  Arm arm;
  arm.boot(nullptr, 0);
  TEST_ASSERT_FALSE(arm.calibrate(calibration(31, 15, 15)));
  TEST_ASSERT_FALSE(arm.calibrate(calibration(-31, 15, 15)));
  TEST_ASSERT_FALSE(arm.calibrate(calibration(0, 61, 15)));
  TEST_ASSERT_FALSE(arm.calibrate(calibration(0, 15, -1)));
  TEST_ASSERT_EQUAL(15, arm.calibration().up);
}

void test_payloads() {
  Position p = Position::kCenter;
  TEST_ASSERT_TRUE(fan::parsePosition(false, "up", 2, p) && p == Position::kUp);
  TEST_ASSERT_TRUE(fan::parsePosition(false, "down", 4, p) && p == Position::kDown);
  TEST_ASSERT_TRUE(fan::parsePosition(false, "center", 6, p) && p == Position::kCenter);
  TEST_ASSERT_FALSE(fan::parsePosition(true, "up", 2, p));
  for (const char* bad : {"", "u", "UP", "up ", "up\n", "centerr", "1"}) {
    TEST_ASSERT_FALSE_MESSAGE(fan::parsePosition(false, bad, strlen(bad), p), bad);
  }

  Calibration c;
  TEST_ASSERT_TRUE(parse("-30,60,0,1,0", c));
  TEST_ASSERT_TRUE(c.center == -30 && c.up == 60 && c.down == 0 && c.reverse && !c.hold);
  TEST_ASSERT_FALSE(fan::parseCalibration(true, "0,15,15,0,0", 11, c));
  for (const char* bad : {"", "0", "0,15,15,0", "0,15,15,0,", "0,15,15,0,0,", "0,15,15,0,0\n", "0, 15,15,0,0", "31,15,15,0,0",
                          "-31,15,15,0,0", "0,61,15,0,0", "0,15,61,0,0", "0,-1,15,0,0", "0,15,15,2,0", "0,15,15,0,-1",
                          "0,015,15,0,0", "0,999999999999,15,0,0", "--1,15,15,0,0", "-,15,15,0,0", "0.5,15,15,0,0"}) {
    TEST_ASSERT_FALSE_MESSAGE(parse(bad, c), bad);
  }
  TEST_ASSERT_EQUAL(-30, c.center);  // a refused one changes nothing
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_sends_nothing_until_a_command);
  RUN_TEST(test_ramps_up_and_down_around_the_center);
  RUN_TEST(test_reverse_swaps_the_sides);
  RUN_TEST(test_signal_is_cut_after_arriving_unless_held);
  RUN_TEST(test_calibration_counts_from_the_next_command);
  RUN_TEST(test_a_new_command_on_the_way_turns_back_without_a_jump);
  RUN_TEST(test_a_stalled_loop_and_a_burst_of_commands);
  RUN_TEST(test_survives_millis_rollover);
  RUN_TEST(test_restart_keeps_the_calibration_and_the_position_and_stays_still);
  RUN_TEST(test_damaged_flash_means_defaults);
  RUN_TEST(test_limits_hold_at_every_extreme);
  RUN_TEST(test_payloads);
  return UNITY_END();
}
