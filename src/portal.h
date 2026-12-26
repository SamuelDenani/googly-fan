// Non-blocking WiFiManager portal: the button keeps working while it is open.
#pragma once
#include "settings.h"

void openPortal(Settings& settings);
bool portalActive();
// Call every loop while active. Restarts the board after a save.
void portalLoop();
