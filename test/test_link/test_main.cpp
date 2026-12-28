#include <unity.h>

#include <initializer_list>

#include "broker_link.h"
#include "fan.h"

using fan::Backoff;
using fan::BrokerLink;
using Action = fan::BrokerLink::Action;
using Failure = fan::BrokerLink::Failure;

void setUp() {}
void tearDown() {}

constexpr uint32_t kSecond = 1000;
constexpr uint32_t kMinute = 60 * kSecond;
constexpr uint32_t kHour = 60 * kMinute;
constexpr uint32_t kDay = 24 * kHour;
constexpr uint32_t kStep = 100;
// An attempt that hung just before the broker came back, plus the longest wait after it.
constexpr uint32_t kWorstReturnMs = fan::kAttemptMs + fan::kRetryMaxMs + kSecond;

// What answers at an address.
enum class Host {
  kBroker,
  kRefuses,  // another device, or the broker is stopped: the connection is reset
  kSilent,   // powered off or asleep
  kMute      // accepts the connection and never speaks MQTT
};

// The board's loop() around a BrokerLink, on a simulated network and clock.
struct World {
  BrokerLink link;
  uint32_t now = 0;
  bool wifi = true;
  bool wifiHeals = true;        // false: only a Wi-Fi reset brings it back
  bool deaf = false;            // Wi-Fi says connected, nothing gets through
  uint32_t resolved = 10;       // what the name points to; 0: nobody answers for it
  uint32_t brokerAt = 10;       // the only address with a broker
  Host elsewhere = Host::kSilent;
  Host broker = Host::kBroker;

  bool open = false;  // a lookup or a connection exists
  int lookups = 0;
  int connects = 0;
  int resets = 0;
  uint32_t lastConnectTo = 0;

  Host at(uint32_t address) const {
    if (!wifi || deaf) return Host::kSilent;
    return address == brokerAt ? broker : elsewhere;
  }

  void step() {
    now += kStep;
    if (link.inSession() && at(link.address()) != Host::kBroker) {
      open = false;
      link.closed(now);
    }
    switch (link.update(wifi, true, now)) {
      case Action::kLookUp:
        TEST_ASSERT_FALSE(open);
        open = true;
        ++lookups;
        link.lookedUp(wifi && !deaf ? resolved : 0, now);
        if (link.failure() == Failure::kNameNotFound) open = false;
        break;
      case Action::kConnect:
        ++connects;
        lastConnectTo = link.address();
        if (at(lastConnectTo) == Host::kBroker) link.accepted(now);
        if (at(lastConnectTo) == Host::kRefuses) {
          open = false;
          link.closed(now);
        }
        break;
      case Action::kAbort:
        TEST_ASSERT_TRUE(open);
        open = false;
        break;
      case Action::kResetWifi:
        TEST_ASSERT_FALSE(open);
        ++resets;
        deaf = false;
        if (!wifiHeals) wifi = true;
        break;
      case Action::kNone:
        break;
    }
  }

  void run(uint32_t duration) {
    for (uint32_t t = 0; t < duration; t += kStep) step();
  }

  // Milliseconds until in session; fails the test after the limit.
  uint32_t untilSession(uint32_t limit) {
    uint32_t t = 0;
    while (!link.inSession() && t <= limit) {
      step();
      t += kStep;
    }
    TEST_ASSERT_TRUE(link.inSession());
    return t;
  }
};

void test_backoff_doubles_up_to_the_limit() {
  Backoff b(5, 60);
  for (uint32_t expected : {5, 10, 20, 40, 60, 60}) {
    TEST_ASSERT_EQUAL(expected, b.current());
    b.grow();
  }
  b.reset();
  TEST_ASSERT_EQUAL(5, b.current());
}

void test_connects_at_boot_without_waiting() {
  World w;
  TEST_ASSERT_LESS_OR_EQUAL(kSecond, w.untilSession(kSecond));
  TEST_ASSERT_TRUE(w.link.failure() == Failure::kNone);
}

void test_no_broker_saved_means_no_attempts_and_no_resets() {
  BrokerLink link;
  for (uint32_t now = 0; now < kDay; now += kSecond) {
    TEST_ASSERT_TRUE(link.update(true, false, now) == Action::kNone);
  }
}

void test_short_broker_restart() {
  World w;
  w.untilSession(kSecond);
  w.broker = Host::kRefuses;
  w.run(8 * kSecond);
  TEST_ASSERT_TRUE(w.link.failure() == Failure::kRefused);
  w.broker = Host::kBroker;
  w.untilSession(10 * kSecond);
}

// Three days, for each way a broker can be gone.
void test_long_broker_outage() {
  for (Host gone : {Host::kRefuses, Host::kSilent, Host::kMute}) {
    World w;
    w.untilSession(kSecond);
    w.broker = gone;
    w.lookups = 0;
    w.run(3 * kDay);
    TEST_ASSERT_FALSE(w.link.inSession());
    TEST_ASSERT_GREATER_THAN(3 * kDay / (fan::kRetryMaxMs + fan::kAttemptMs + kSecond), w.lookups);
    TEST_ASSERT_LESS_THAN(3 * kDay / fan::kRetryMaxMs + 10, w.lookups);  // backed off
    w.broker = Host::kBroker;
    w.untilSession(kWorstReturnMs);
  }
}

void test_answered_refusals_never_reset_the_wifi() {
  World w;
  w.broker = Host::kRefuses;
  w.run(kDay);
  TEST_ASSERT_EQUAL(0, w.resets);
}

// 27/12: the router gave the broker's old address to another device.
void test_broker_returns_at_another_address() {
  for (Host other : {Host::kRefuses, Host::kSilent, Host::kMute}) {
    World w;
    w.untilSession(kSecond);
    w.elsewhere = other;
    w.brokerAt = 11;  // the name still points to the old one for a while
    w.run(kHour);
    TEST_ASSERT_FALSE(w.link.inSession());
    w.resolved = 11;
    w.untilSession(kWorstReturnMs);
    TEST_ASSERT_EQUAL(11, w.link.address());
  }
}

void test_name_not_found_falls_back_to_the_last_good_address() {
  World w;
  w.untilSession(kSecond);
  w.broker = Host::kRefuses;
  w.resolved = 0;
  w.run(kMinute);
  TEST_ASSERT_EQUAL(10, w.lastConnectTo);
  w.broker = Host::kBroker;
  w.untilSession(kWorstReturnMs);
}

void test_name_that_resolves_wins_over_the_last_good_address() {
  World w;
  w.untilSession(kSecond);
  w.elsewhere = Host::kRefuses;
  w.resolved = 12;
  w.brokerAt = 11;
  w.run(kMinute);
  TEST_ASSERT_EQUAL(12, w.lastConnectTo);
}

void test_unknown_name_is_reported_and_retried() {
  World w;
  w.resolved = 0;
  w.run(kMinute);
  TEST_ASSERT_TRUE(w.link.failure() == Failure::kNameNotFound);
  TEST_ASSERT_EQUAL(0, w.connects);
  w.resolved = 10;
  w.untilSession(kWorstReturnMs);
}

void test_lookup_that_never_answers_is_given_up() {
  BrokerLink link;
  TEST_ASSERT_TRUE(link.update(true, true, 100) == Action::kLookUp);
  TEST_ASSERT_TRUE(link.update(true, true, 99 + fan::kAttemptMs) == Action::kNone);
  TEST_ASSERT_TRUE(link.update(true, true, 100 + fan::kAttemptMs) == Action::kAbort);
  link.lookedUp(10, 101 + fan::kAttemptMs);  // too late: ignored
  TEST_ASSERT_TRUE(link.update(true, true, 102 + fan::kAttemptMs) == Action::kNone);
}

void test_wifi_loss_connects_as_soon_as_it_is_back() {
  for (uint32_t outage : {5 * kSecond, 10 * kMinute, 2 * kDay}) {
    World w;
    w.untilSession(kSecond);
    w.wifi = false;
    w.run(outage);
    w.wifi = true;
    // An attempt cut by the outage may still have to time out.
    w.untilSession(fan::kAttemptMs + 2 * fan::kRetryFirstMs);
  }
}

void test_no_attempts_while_the_wifi_is_down() {
  World w;
  w.wifi = false;
  w.run(kDay);
  TEST_ASSERT_EQUAL(0, w.lookups);
}

// The SDK gave up on its own: only our reset brings the Wi-Fi back.
void test_stuck_wifi_is_reset() {
  World w;
  w.untilSession(kSecond);
  w.wifi = false;
  w.wifiHeals = false;
  w.run(kSecond);  // the session ends first
  w.untilSession(fan::kWifiDownFirstMs + kMinute);
  TEST_ASSERT_EQUAL(1, w.resets);
}

void test_wifi_resets_back_off() {
  World w;
  w.wifi = false;
  w.run(kDay);
  TEST_ASSERT_GREATER_THAN(kDay / fan::kWifiDownMaxMs - 1, w.resets);
  TEST_ASSERT_LESS_THAN(kDay / fan::kWifiDownMaxMs + 5, w.resets);
}

// Router restarted, the board still believes it is connected and nothing gets through.
void test_deaf_wifi_is_reset() {
  World w;
  w.untilSession(kSecond);
  w.deaf = true;
  w.run(kSecond);
  w.untilSession(fan::kDeafFirstMs + kWorstReturnMs);
  TEST_ASSERT_EQUAL(1, w.resets);
}

// The broker's computer is off for days: silence, but the Wi-Fi is fine.
void test_silent_broker_resets_the_wifi_at_most_hourly() {
  World w;
  w.untilSession(kSecond);
  w.broker = Host::kSilent;
  w.run(3 * kDay);
  TEST_ASSERT_LESS_THAN(3 * 24 + 4, w.resets);
}

void test_new_settings_start_over_at_once() {
  World w;
  w.untilSession(kSecond);
  w.broker = Host::kSilent;
  w.run(kHour);
  w.link.restart();
  w.open = false;  // what dropConnection() does
  TEST_ASSERT_TRUE(w.link.failure() == Failure::kNone);
  w.resolved = w.brokerAt = 20;
  w.broker = Host::kBroker;
  w.untilSession(kSecond);
}

void test_new_settings_forget_the_old_address() {
  World w;
  w.untilSession(kSecond);
  w.link.restart();
  w.open = false;
  w.resolved = 0;
  w.connects = 0;
  w.run(kMinute);
  TEST_ASSERT_EQUAL(0, w.connects);
}

void test_portal_time_does_not_count_as_silence() {
  BrokerLink link;
  link.update(false, true, 0);
  link.hold(300 * kSecond);
  TEST_ASSERT_TRUE(link.update(false, true, 301 * kSecond) == Action::kNone);
}

void test_millis_rollover_during_an_outage() {
  World w;
  w.now = 0u - kHour;
  w.untilSession(kSecond);
  w.broker = Host::kSilent;
  w.run(2 * kHour);
  w.broker = Host::kBroker;
  w.untilSession(kWorstReturnMs);
}

// The same loop as main.cpp: controls first, network after. An outage of any kind leaves
// the speed alone, and the button still works in the middle of it.
void test_the_fan_ignores_the_outage() {
  for (Host gone : {Host::kRefuses, Host::kSilent, Host::kMute}) {
    World w;
    fan::Controller controller;
    fan::Memory memory;
    memory.boot(nullptr, 0);
    uint8_t record[fan::kRecordSize];
    controller.request(2, w.now);
    memory.command(2);
    w.run(kMinute);
    controller.update(w.now);
    memory.update(w.now);
    memory.take(record);

    w.broker = gone;
    for (uint32_t t = 0; t < kDay; t += kStep) {
      TEST_ASSERT_FALSE(controller.update(w.now));
      TEST_ASSERT_EQUAL(2, controller.engaged());
      memory.update(w.now);
      TEST_ASSERT_FALSE(memory.take(record));  // nothing to write to flash
      w.step();
    }
    controller.next(w.now);
    w.run(fan::kDeadTimeMs);
    TEST_ASSERT_TRUE(controller.update(w.now));
    TEST_ASSERT_EQUAL(0, controller.engaged());
  }
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_backoff_doubles_up_to_the_limit);
  RUN_TEST(test_connects_at_boot_without_waiting);
  RUN_TEST(test_no_broker_saved_means_no_attempts_and_no_resets);
  RUN_TEST(test_short_broker_restart);
  RUN_TEST(test_long_broker_outage);
  RUN_TEST(test_answered_refusals_never_reset_the_wifi);
  RUN_TEST(test_broker_returns_at_another_address);
  RUN_TEST(test_name_not_found_falls_back_to_the_last_good_address);
  RUN_TEST(test_name_that_resolves_wins_over_the_last_good_address);
  RUN_TEST(test_unknown_name_is_reported_and_retried);
  RUN_TEST(test_lookup_that_never_answers_is_given_up);
  RUN_TEST(test_wifi_loss_connects_as_soon_as_it_is_back);
  RUN_TEST(test_no_attempts_while_the_wifi_is_down);
  RUN_TEST(test_stuck_wifi_is_reset);
  RUN_TEST(test_wifi_resets_back_off);
  RUN_TEST(test_deaf_wifi_is_reset);
  RUN_TEST(test_silent_broker_resets_the_wifi_at_most_hourly);
  RUN_TEST(test_new_settings_start_over_at_once);
  RUN_TEST(test_new_settings_forget_the_old_address);
  RUN_TEST(test_portal_time_does_not_count_as_silence);
  RUN_TEST(test_millis_rollover_during_an_outage);
  RUN_TEST(test_the_fan_ignores_the_outage);
  return UNITY_END();
}
