#include <string.h>
#include <unity.h>

#include <initializer_list>

#include "fan.h"

using fan::Button;
using fan::Controller;
using fan::Memory;
using fan::Press;
using fan::Switch;

void setUp() {}
void tearDown() {}

void test_parse_accepts_only_the_three_speeds() {
  TEST_ASSERT_EQUAL(0, fan::parseSpeed("0", 1));
  TEST_ASSERT_EQUAL(2, fan::parseSpeed("2", 1));
  TEST_ASSERT_EQUAL(-1, fan::parseSpeed("3", 1));
  TEST_ASSERT_EQUAL(-1, fan::parseSpeed("-", 1));
  TEST_ASSERT_EQUAL(-1, fan::parseSpeed("1\n", 2));
  TEST_ASSERT_EQUAL(-1, fan::parseSpeed("12", 2));
  TEST_ASSERT_EQUAL(-1, fan::parseSpeed("", 0));
}

void test_starts_off_and_silent() {
  Controller c;
  TEST_ASSERT_EQUAL(0, c.engaged());
  TEST_ASSERT_FALSE(c.update(10000));
}

void test_change_goes_through_dead_time() {
  Controller c;
  c.request(1, 1000);
  TEST_ASSERT_FALSE(c.update(1499));
  TEST_ASSERT_EQUAL(0, c.engaged());
  TEST_ASSERT_TRUE(c.update(1500));
  TEST_ASSERT_EQUAL(1, c.engaged());

  c.request(2, 2000);
  TEST_ASSERT_EQUAL(0, c.engaged());  // released immediately
  TEST_ASSERT_FALSE(c.update(2499));
  TEST_ASSERT_TRUE(c.update(2500));
  TEST_ASSERT_EQUAL(2, c.engaged());
}

void test_new_request_restarts_the_wait() {
  Controller c;
  c.request(1, 0);
  c.request(2, 400);
  TEST_ASSERT_FALSE(c.update(500));
  TEST_ASSERT_EQUAL(0, c.engaged());
  TEST_ASSERT_TRUE(c.update(900));
  TEST_ASSERT_EQUAL(2, c.engaged());
}

void test_same_speed_confirms_without_releasing() {
  Controller c;
  c.request(1, 0);
  c.update(500);
  c.request(1, 600);
  TEST_ASSERT_EQUAL(1, c.engaged());
  TEST_ASSERT_TRUE(c.update(600));
}

void test_repeating_a_pending_request_does_not_report_early() {
  Controller c;
  c.request(1, 0);
  c.request(1, 100);
  TEST_ASSERT_FALSE(c.update(100));
  TEST_ASSERT_TRUE(c.update(500));
}

void test_out_of_range_is_ignored() {
  Controller c;
  c.request(3, 0);
  c.request(-1, 0);
  TEST_ASSERT_FALSE(c.update(1000));
  TEST_ASSERT_EQUAL(0, c.engaged());
}

void test_next_cycles_from_the_target() {
  Controller c;
  c.next(0);
  c.next(100);  // still waiting: cycles from 1, not from off
  c.update(600);
  TEST_ASSERT_EQUAL(2, c.engaged());
  c.next(700);
  c.update(1200);
  TEST_ASSERT_EQUAL(0, c.engaged());
}

void test_dead_time_survives_millis_rollover() {
  Controller c;
  c.request(1, 0xFFFFFF00u);
  TEST_ASSERT_FALSE(c.update(0x00000010u));
  TEST_ASSERT_TRUE(c.update(0x000000F4u));
}

void test_short_press_fires_on_release() {
  Button b;
  TEST_ASSERT_TRUE(Press::kNone == b.update(true, 0));
  TEST_ASSERT_TRUE(Press::kNone == b.update(true, 30));
  TEST_ASSERT_TRUE(Press::kNone == b.update(false, 200));
  TEST_ASSERT_TRUE(Press::kShort == b.update(false, 230));
}

void test_bounce_is_ignored() {
  Button b;
  b.update(true, 0);
  b.update(false, 10);
  TEST_ASSERT_TRUE(Press::kNone == b.update(false, 100));
}

void test_hold_fires_once_and_release_is_silent() {
  Button b;
  b.update(true, 0);
  b.update(true, 30);
  TEST_ASSERT_TRUE(Press::kNone == b.update(true, 5029));
  TEST_ASSERT_TRUE(Press::kHold == b.update(true, 5030));
  TEST_ASSERT_TRUE(Press::kNone == b.update(true, 9000));
  b.update(false, 9100);
  TEST_ASSERT_TRUE(Press::kNone == b.update(false, 9200));
}

void test_switch_position_at_power_up_is_ignored() {
  Switch s;
  TEST_ASSERT_EQUAL(-1, s.update(true, 0));
  TEST_ASSERT_EQUAL(-1, s.update(true, 1000));
}

void test_switch_change_commands_once_after_debounce() {
  Switch s;
  s.update(false, 0);
  TEST_ASSERT_EQUAL(-1, s.update(true, 100));
  TEST_ASSERT_EQUAL(-1, s.update(true, 129));
  TEST_ASSERT_EQUAL(1, s.update(true, 130));
  TEST_ASSERT_EQUAL(-1, s.update(true, 5000));
  s.update(false, 6000);
  TEST_ASSERT_EQUAL(0, s.update(false, 6030));
}

void test_switch_bounce_is_ignored() {
  Switch s;
  s.update(false, 0);
  s.update(true, 100);
  s.update(false, 110);
  TEST_ASSERT_EQUAL(-1, s.update(false, 500));
}

void test_port_accepts_only_valid_numbers() {
  TEST_ASSERT_EQUAL(1883, fan::parsePort("1883"));
  TEST_ASSERT_EQUAL(65535, fan::parsePort("65535"));
  TEST_ASSERT_EQUAL(0, fan::parsePort("65536"));
  TEST_ASSERT_EQUAL(0, fan::parsePort("99999999999999999999"));
  TEST_ASSERT_EQUAL(0, fan::parsePort("18a3"));
  TEST_ASSERT_EQUAL(0, fan::parsePort("-1"));
  TEST_ASSERT_EQUAL(0, fan::parsePort(""));
}

void test_forms_from_other_sites_are_refused() {
  TEST_ASSERT_TRUE(fan::sameOrigin("", "192.168.0.5"));
  TEST_ASSERT_TRUE(fan::sameOrigin("http://192.168.0.5", "192.168.0.5"));
  TEST_ASSERT_TRUE(fan::sameOrigin("http://fan.local", "fan.local"));
  TEST_ASSERT_FALSE(fan::sameOrigin("http://evil.example", "192.168.0.5"));
  TEST_ASSERT_FALSE(fan::sameOrigin("http://192.168.0.50", "192.168.0.5"));
  TEST_ASSERT_FALSE(fan::sameOrigin("null", "192.168.0.5"));
}

// Flash that keeps the last record, across the Memory objects that stand for boots.
struct Flash {
  uint8_t data[fan::kRecordSize] = {};
  size_t len = 0;
  int writes = 0;

  int boot(Memory& m) {
    const int speed = m.boot(data, len);
    save(m);
    return speed;
  }
  bool save(Memory& m) {
    if (!m.take(data)) return false;
    len = sizeof(data);
    ++writes;
    return true;
  }
};

// A flash holding this speed, written by a boot that then stayed up.
Flash flashWith(int speed) {
  Flash flash;
  Memory m;
  flash.boot(m);
  m.command(speed);
  m.update(fan::kStableMs);
  flash.save(m);
  return flash;
}

int restoredAfterStableBoot(Flash flash) {
  Memory m;
  return flash.boot(m);
}

void test_saves_every_change_and_nothing_else() {
  Flash flash = flashWith(0);
  Memory m;
  flash.boot(m);
  m.command(0);
  TEST_ASSERT_FALSE(flash.save(m));
  for (int speed : {1, 2, 0}) {  // off is saved at once, like the others
    m.command(speed);
    TEST_ASSERT_TRUE(flash.save(m));
    TEST_ASSERT_EQUAL(speed, restoredAfterStableBoot(flash));
    m.command(speed);
    TEST_ASSERT_FALSE(flash.save(m));
  }
  m.command(3);
  m.command(-1);
  TEST_ASSERT_FALSE(flash.save(m));
  m.update(fan::kStableMs);
  TEST_ASSERT_TRUE(flash.save(m));  // clears the boot count, once
  m.update(fan::kStableMs + 1);
  m.update(10);  // millis() rolled over
  TEST_ASSERT_FALSE(flash.save(m));
}

void test_missing_or_invalid_data_means_off() {
  Memory nothing;
  TEST_ASSERT_EQUAL(0, nothing.boot(nullptr, 0));

  const Flash good = flashWith(2);
  TEST_ASSERT_EQUAL(2, restoredAfterStableBoot(good));
  for (size_t len = 0; len < fan::kRecordSize; ++len) {
    Flash cut = good;
    cut.len = len;
    TEST_ASSERT_EQUAL(0, restoredAfterStableBoot(cut));
  }
  for (size_t byte = 0; byte < fan::kRecordSize; ++byte) {
    for (int bit = 0; bit < 8; ++bit) {
      Flash bad = good;
      bad.data[byte] ^= 1 << bit;
      TEST_ASSERT_EQUAL(0, restoredAfterStableBoot(bad));
    }
  }
}

// A write cut at any byte, over old, erased or zeroed flash: the old speed, the new one or
// off, never a third one.
void test_power_loss_during_a_write() {
  for (int before = 0; before <= 2; ++before) {
    for (int after = 0; after <= 2; ++after) {
      const Flash old = flashWith(before);
      const Flash done = flashWith(after);
      for (size_t cut = 0; cut <= fan::kRecordSize; ++cut) {
        for (int rest : {-1, 0x00, 0xFF}) {  // -1: the old bytes
          Flash torn = old;
          if (rest >= 0) memset(torn.data, rest, sizeof(torn.data));
          memcpy(torn.data, done.data, cut);
          const int speed = restoredAfterStableBoot(torn);
          TEST_ASSERT_TRUE(speed == before || speed == after || speed == 0);
        }
      }
      // Cut before the write even started: the old record is still there.
      TEST_ASSERT_EQUAL(before, restoredAfterStableBoot(old));
    }
  }
}

// An OTA update turns the relays off without telling Memory, then the board restarts.
void test_only_a_command_changes_the_saved_speed() {
  Flash flash = flashWith(2);
  for (int restart = 0; restart < 3; ++restart) {
    Memory m;
    TEST_ASSERT_EQUAL(2, flash.boot(m));
    m.update(fan::kStableMs);
    flash.save(m);
  }
}

void test_fourth_boot_in_a_row_stays_off() {
  Flash flash = flashWith(2);
  for (int boot = 1; boot <= 3; ++boot) {
    Memory m;
    TEST_ASSERT_EQUAL(2, flash.boot(m));
    TEST_ASSERT_FALSE(m.held());
    m.update(fan::kStableMs - 1);
    flash.save(m);
  }
  for (int boot = 4; boot <= 300; ++boot) {  // stays held, even after running for long
    Memory m;
    TEST_ASSERT_EQUAL(0, flash.boot(m));
    TEST_ASSERT_TRUE(m.held());
    m.update(fan::kStableMs);
    flash.save(m);
  }
}

void test_a_stable_run_resets_the_count() {
  Flash flash = flashWith(1);
  for (int round = 0; round < 3; ++round) {
    for (int boot = 0; boot < 2; ++boot) {
      Memory crash;
      TEST_ASSERT_EQUAL(1, flash.boot(crash));
    }
    Memory m;
    TEST_ASSERT_EQUAL(1, flash.boot(m));
    m.update(fan::kStableMs);
    flash.save(m);
  }
}

Flash heldFlash() {
  Flash flash = flashWith(2);
  for (int boot = 0; boot < 3; ++boot) {
    Memory m;
    flash.boot(m);
  }
  return flash;
}

void test_a_command_ends_the_hold() {
  for (int speed = 0; speed <= 2; ++speed) {
    Flash flash = heldFlash();
    Memory m;
    flash.boot(m);
    m.command(speed);
    TEST_ASSERT_FALSE(m.held());
    TEST_ASSERT_TRUE(flash.save(m));
    TEST_ASSERT_EQUAL(speed, restoredAfterStableBoot(flash));
  }
  // Commanded after a long wait: the count starts over right away.
  Flash flash = heldFlash();
  Memory late;
  flash.boot(late);
  late.update(fan::kStableMs);
  late.command(1);
  flash.save(late);
  for (int boot = 0; boot < 3; ++boot) {
    Memory m;
    TEST_ASSERT_EQUAL(1, flash.boot(m));
  }
  Memory fourth;
  TEST_ASSERT_EQUAL(0, flash.boot(fourth));
}

// Restoring goes through the dead time, and the switch found closed does not override it.
void test_restore_at_boot() {
  Controller c;
  Switch s;
  c.request(2, 0);
  TEST_ASSERT_EQUAL(-1, s.update(true, 0));
  TEST_ASSERT_TRUE(c.settling());  // main.cpp holds "online" back meanwhile
  TEST_ASSERT_EQUAL(0, c.engaged());
  TEST_ASSERT_EQUAL(2, c.target());
  TEST_ASSERT_TRUE(c.update(500));
  TEST_ASSERT_FALSE(c.settling());
  TEST_ASSERT_EQUAL(2, c.engaged());
  TEST_ASSERT_EQUAL(-1, s.update(true, 1000));
}

void test_retained_commands_are_ignored() {
  TEST_ASSERT_EQUAL(-1, fan::parseCommand(true, "2", 1));
  TEST_ASSERT_EQUAL(2, fan::parseCommand(false, "2", 1));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_parse_accepts_only_the_three_speeds);
  RUN_TEST(test_starts_off_and_silent);
  RUN_TEST(test_change_goes_through_dead_time);
  RUN_TEST(test_new_request_restarts_the_wait);
  RUN_TEST(test_same_speed_confirms_without_releasing);
  RUN_TEST(test_repeating_a_pending_request_does_not_report_early);
  RUN_TEST(test_out_of_range_is_ignored);
  RUN_TEST(test_next_cycles_from_the_target);
  RUN_TEST(test_dead_time_survives_millis_rollover);
  RUN_TEST(test_short_press_fires_on_release);
  RUN_TEST(test_bounce_is_ignored);
  RUN_TEST(test_hold_fires_once_and_release_is_silent);
  RUN_TEST(test_switch_position_at_power_up_is_ignored);
  RUN_TEST(test_switch_change_commands_once_after_debounce);
  RUN_TEST(test_switch_bounce_is_ignored);
  RUN_TEST(test_port_accepts_only_valid_numbers);
  RUN_TEST(test_forms_from_other_sites_are_refused);
  RUN_TEST(test_saves_every_change_and_nothing_else);
  RUN_TEST(test_missing_or_invalid_data_means_off);
  RUN_TEST(test_power_loss_during_a_write);
  RUN_TEST(test_only_a_command_changes_the_saved_speed);
  RUN_TEST(test_fourth_boot_in_a_row_stays_off);
  RUN_TEST(test_a_stable_run_resets_the_count);
  RUN_TEST(test_a_command_ends_the_hold);
  RUN_TEST(test_restore_at_boot);
  RUN_TEST(test_retained_commands_are_ignored);
  return UNITY_END();
}
