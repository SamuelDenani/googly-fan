// Hardware-free multicast DNS: the question for one .local name, and its address in the answers.
// Why the board asks this way: docs/decisions.md, "Finding the server by name".
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace fan {

constexpr uint16_t kMdnsPort = 5353;

// "computer.local": one label and .local, in any case.
bool isLocalName(const char* host);

// Writes the question for the name's IPv4 address. Returns its size, or 0 if it is not a
// .local name or does not fit.
size_t mdnsQuestion(const char* host, uint8_t* out, size_t size);

// The IPv4 address an mDNS response gives for the name, or 0. Only an address in the board's
// own network counts: a computer may also announce its virtual ones. All addresses are in
// network order.
uint32_t mdnsAddress(const uint8_t* packet, size_t len, const char* host, uint32_t self,
                     uint32_t mask);

}  // namespace fan
