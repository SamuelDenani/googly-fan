#include <unity.h>

#include "fan.h"

using fan::Button;
using fan::Controller;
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
  return UNITY_END();
}
