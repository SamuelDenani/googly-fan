// Broker settings page on the home network, behind the OTA password. It never
// touches Wi-Fi settings and never sends a stored password back.
#pragma once
#include <Arduino.h>

#include "settings.h"

// Idempotent. Does nothing while no OTA password is saved.
// status: one sentence about the broker connection, plain text.
void webStart(Settings& settings, void (*onSave)(), String (*status)());
void webStop();
void webLoop();
