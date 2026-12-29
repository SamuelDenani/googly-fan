#include "mdns.h"

#include <string.h>

namespace fan {
namespace {

constexpr size_t kHeader = 12;
constexpr size_t kMaxLabel = 63;
constexpr char kSuffix[] = ".local";
constexpr uint16_t kTypeA = 1;
constexpr uint16_t kClassIn = 1;

char lower(char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; }

// Size of the label before .local; 0 if the name is anything else.
size_t labelSize(const char* host) {
  const char* dot = strchr(host, '.');
  if (dot == nullptr) return 0;
  for (size_t i = 0; i < sizeof(kSuffix); ++i) {  // includes the end of the string
    if (lower(dot[i]) != kSuffix[i]) return 0;
  }
  const size_t size = dot - host;
  return size <= kMaxLabel ? size : 0;
}

struct Reader {
  const uint8_t* data;
  size_t len;
  size_t at;
  bool ok;

  uint8_t byte() {
    if (at >= len) ok = false;
    return ok ? data[at++] : 0;
  }
  uint16_t word() {
    const uint16_t high = byte();
    return high << 8 | byte();
  }
  void skip(size_t count) {
    if (!ok || count > len - at) ok = false;
    else at += count;
  }

  // Moves past a name, compressed or not, and says if it is the one given.
  bool name(const char* expected) {
    bool same = true;
    size_t resume = 0;  // where the record goes on after the first jump
    for (int jumps = 0; ok;) {
      const uint8_t size = byte();
      if ((size & 0xC0) == 0xC0) {
        const size_t target = (size & 0x3F) << 8 | byte();
        if (resume == 0) resume = at;
        if (!ok || ++jumps > 10 || target >= len) ok = false;  // the limit breaks loops
        else at = target;
      } else if (size > kMaxLabel) {
        ok = false;
      } else if (size == 0) {
        if (resume != 0) at = resume;
        return ok && same && *expected == '\0';
      } else {
        for (uint8_t i = 0; i < size; ++i) {
          const char c = byte();
          if (same && *expected != '\0' && lower(c) == lower(*expected)) ++expected;
          else same = false;
        }
        if (*expected == '.') ++expected;
        else if (*expected != '\0') same = false;
      }
    }
    return false;
  }
};

}  // namespace

bool isLocalName(const char* host) { return labelSize(host) > 0; }

size_t mdnsQuestion(const char* host, uint8_t* out, size_t size) {
  const size_t label = labelSize(host);
  const size_t total = kHeader + 1 + label + 1 + 5 + 1 + 4;
  if (label == 0 || total > size) return 0;
  memset(out, 0, total);
  out[5] = 1;  // one question
  uint8_t* p = out + kHeader;
  *p++ = label;
  memcpy(p, host, label);
  p += label;
  *p++ = 5;
  memcpy(p, "local", 5);
  p += 6;  // and the empty label that ends the name
  p[1] = kTypeA;
  p[3] = kClassIn;
  return total;
}

uint32_t mdnsAddress(const uint8_t* packet, size_t len, const char* host, uint32_t self,
                     uint32_t mask) {
  Reader in{packet, len, 0, true};
  in.word();
  const bool response = in.word() & 0x8000;
  const uint16_t questions = in.word();
  uint32_t records = in.word();
  records += in.word();
  records += in.word();
  if (!in.ok || !response) return 0;
  for (uint16_t i = 0; in.ok && i < questions; ++i) {
    in.name(host);
    in.skip(4);
  }
  for (uint32_t i = 0; in.ok && i < records; ++i) {
    const bool ours = in.name(host);
    const uint16_t type = in.word();
    const uint16_t cls = in.word() & 0x7FFF;  // the top bit is mDNS's "cache flush"
    in.skip(4);                               // time to live
    const uint16_t size = in.word();
    if (ours && type == kTypeA && cls == kClassIn && size == 4 && in.ok && len - in.at >= 4) {
      uint32_t address;
      memcpy(&address, packet + in.at, 4);
      if (address != self && (address & mask) == (self & mask)) return address;
    }
    in.skip(size);
  }
  return 0;
}

}  // namespace fan
