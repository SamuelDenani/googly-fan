// Broker and OTA settings kept in flash. Wi-Fi credentials are kept by the SDK.
#pragma once
#include <stdint.h>

struct Settings {
  uint32_t magic;
  char host[65];
  uint16_t port;
  char user[33];
  char pass[65];
  char otaPass[33];
};

constexpr uint8_t kMinOtaPassword = 8;  // also the WPA2 minimum for the portal AP

void loadSettings(Settings& s);
void saveSettings(Settings& s);
