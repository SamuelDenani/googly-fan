// Broker settings page on the home network, behind the OTA password. It never
// touches Wi-Fi settings and never sends a stored password back.
#pragma once
#include "settings.h"

// Idempotent. Does nothing while no OTA password is saved.
void webStart(Settings& settings, void (*onSave)());
void webStop();
void webLoop(bool mqttConnected);
