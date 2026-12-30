// Checks for the settings page. Apart from fan.cpp, which also builds where there is no libc.
#include <string.h>

#include "fan.h"

namespace fan {

int parsePort(const char* text) {
  long port = 0;
  for (const char* c = text; *c; ++c) {
    if (*c < '0' || *c > '9') return 0;
    port = port * 10 + (*c - '0');
    if (port > 65535) return 0;
  }
  return port;
}

bool sameOrigin(const char* origin, const char* host) {
  if (origin[0] == '\0') return true;
  return strncmp(origin, "http://", 7) == 0 && strcmp(origin + 7, host) == 0;
}

}  // namespace fan
