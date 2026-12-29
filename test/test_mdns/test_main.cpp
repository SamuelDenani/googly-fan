#include <string.h>
#include <unity.h>

#include <vector>

#include "mdns.h"

using Bytes = std::vector<uint8_t>;

void setUp() {}
void tearDown() {}

// Network order, like lwIP's.
uint32_t ip(uint8_t a, uint8_t b, uint8_t c, uint8_t d) {
  const uint8_t bytes[] = {a, b, c, d};
  uint32_t out;
  memcpy(&out, bytes, 4);
  return out;
}

const uint32_t kSelf = ip(192, 168, 15, 3);
const uint32_t kMask = ip(255, 255, 255, 0);
const uint32_t kDesktop = ip(192, 168, 15, 5);

struct Packet {
  Bytes data{0, 0, 0x84, 0, 0, 0, 0, 0, 0, 0, 0, 0};

  Packet& raw(const Bytes& bytes) {
    data.insert(data.end(), bytes.begin(), bytes.end());
    return *this;
  }
  Packet& label(const char* text) {
    data.push_back(strlen(text));
    return raw(Bytes(text, text + strlen(text)));
  }
  Packet& name(const char* host) { return label(host).label("local").raw({0}); }
  Packet& record(uint16_t type, uint16_t cls, const Bytes& body) {
    raw({uint8_t(type >> 8), uint8_t(type), uint8_t(cls >> 8), uint8_t(cls), 0, 0, 0, 60, 0,
         uint8_t(body.size())});
    return raw(body);
  }
  Packet& a(uint8_t last, uint8_t third = 15) { return record(1, 0x8001, {192, 168, third, last}); }
  Packet& counts(uint8_t questions, uint8_t answers, uint8_t additional = 0) {
    data[5] = questions;
    data[7] = answers;
    data[11] = additional;
    return *this;
  }
  uint32_t find(const char* host = "desktop.local") const {
    return fan::mdnsAddress(data.data(), data.size(), host, kSelf, kMask);
  }
};

void test_only_local_names() {
  TEST_ASSERT_TRUE(fan::isLocalName("desktop.local"));
  TEST_ASSERT_TRUE(fan::isLocalName("Samuels-MacBook-Air.LOCAL"));
  for (const char* other : {"", ".local", "local", "desktop", "desktop.lan", "a.b.local",
                            "desktop.local.", "desktop.localhost", "192.168.15.5"}) {
    TEST_ASSERT_FALSE_MESSAGE(fan::isLocalName(other), other);
  }
}

void test_question_bytes() {
  const uint8_t expected[] = {0, 0, 0, 0, 0, 1, 0, 0, 0,   0,   0,   0,   2,   'p',
                              'c', 5, 'l', 'o', 'c', 'a', 'l', 0, 0, 1, 0, 1};
  uint8_t out[96];
  TEST_ASSERT_EQUAL(sizeof(expected), fan::mdnsQuestion("pc.local", out, sizeof(out)));
  TEST_ASSERT_EQUAL_MEMORY(expected, out, sizeof(expected));
  TEST_ASSERT_EQUAL(0, fan::mdnsQuestion("pc.local", out, sizeof(expected) - 1));
  TEST_ASSERT_EQUAL(0, fan::mdnsQuestion("pc.lan", out, sizeof(out)));
}

// Captured on 2026-12-29 from Windows Server 2025 (10.0.26100), answering for its own name.
// It has no question and id 0, and went to port 5353 even when the question came from another.
void test_answer_captured_from_windows() {
  const uint8_t packet[] = {0x00, 0x00, 0x84, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00,
                            0x0d, 'r',  'u',  'n',  'n',  'e',  'r',  'v',  'm',  '8',  'z',  '2',
                            'i',  't',  0x05, 'l',  'o',  'c',  'a',  'l',  0x00, 0x00, 0x01, 0x00,
                            0x01, 0x00, 0x00, 0x00, 0x3c, 0x00, 0x04, 0x0a, 0x01, 0x00, 0x7c};
  TEST_ASSERT_EQUAL_HEX32(ip(10, 1, 0, 124),
                          fan::mdnsAddress(packet, sizeof(packet), "RunnerVM8z2it.local",
                                           ip(10, 1, 0, 9), kMask));
}

void test_repeated_question_and_compressed_name() {
  Packet p;
  p.counts(1, 1).name("desktop").raw({0, 1, 0, 1}).raw({0xC0, 12}).a(5);
  TEST_ASSERT_EQUAL_HEX32(kDesktop, p.find());
}

void test_skips_other_records() {
  Packet p;
  p.counts(0, 2, 2);
  p.name("printer").a(9);
  p.name("desktop").record(28, 0x8001, Bytes(16, 0xFE));  // IPv6
  p.name("desktop").record(1, 0x8003, {192, 168, 15, 8});  // not the Internet class
  p.name("desktop").a(5);                                  // among the additional records
  TEST_ASSERT_EQUAL_HEX32(kDesktop, p.find());
  TEST_ASSERT_EQUAL_HEX32(ip(192, 168, 15, 9), p.find("printer.local"));
  TEST_ASSERT_EQUAL(0, p.find("desk.local"));
  TEST_ASSERT_EQUAL(0, p.find("desktop2.local"));
}

// WSL and Hyper-V give the computer addresses the board cannot reach.
void test_only_the_boards_own_network_counts() {
  Packet p;
  p.counts(0, 3);
  p.name("desktop").record(1, 1, {172, 28, 0, 1});
  p.name("desktop").a(3);  // the board itself
  p.name("desktop").a(5);
  TEST_ASSERT_EQUAL_HEX32(kDesktop, p.find());
  Packet other;
  other.counts(0, 1).name("desktop").a(5, 16);
  TEST_ASSERT_EQUAL(0, other.find());
}

void test_a_question_is_not_an_answer() {
  Packet p;
  p.counts(0, 1).name("desktop").a(5);
  p.data[2] = 0;
  TEST_ASSERT_EQUAL(0, p.find());
}

void test_cut_packets_and_loops_are_harmless() {
  Packet p;
  p.counts(1, 1).name("desktop").raw({0, 1, 0, 1}).raw({0xC0, 12}).a(5);
  for (size_t len = 0; len < p.data.size(); ++len) {
    const Bytes cut(p.data.begin(), p.data.begin() + len);  // a copy, so ASan sees overreads
    TEST_ASSERT_EQUAL(0, fan::mdnsAddress(cut.data(), len, "desktop.local", kSelf, kMask));
  }
  Packet loop;
  loop.counts(0, 1).raw({0xC0, 12}).a(5);
  TEST_ASSERT_EQUAL(0, loop.find());
  Packet away;
  away.counts(0, 1).raw({0xFF, 0xFF}).a(5);
  TEST_ASSERT_EQUAL(0, away.find());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_only_local_names);
  RUN_TEST(test_question_bytes);
  RUN_TEST(test_answer_captured_from_windows);
  RUN_TEST(test_repeated_question_and_compressed_name);
  RUN_TEST(test_skips_other_records);
  RUN_TEST(test_only_the_boards_own_network_counts);
  RUN_TEST(test_a_question_is_not_an_answer);
  RUN_TEST(test_cut_packets_and_loops_are_harmless);
  return UNITY_END();
}
