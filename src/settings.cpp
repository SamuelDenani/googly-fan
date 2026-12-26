#include "settings.h"

#include <EEPROM.h>
#include <string.h>

namespace {
constexpr uint32_t kMagic = 0x46414E01;  // bump when the struct changes
}

void loadSettings(Settings& s) {
  EEPROM.begin(sizeof(Settings));
  EEPROM.get(0, s);
  if (s.magic != kMagic) {
    memset(&s, 0, sizeof(s));
    s.port = 1883;
    strcpy(s.user, "fan");
  }
}

void saveSettings(Settings& s) {
  s.magic = kMagic;
  EEPROM.put(0, s);
  EEPROM.commit();
}
