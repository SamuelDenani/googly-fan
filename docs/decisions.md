# Firmware decisions

- **AsyncMqttClient (ESPHome fork)** instead of PubSubClient or arduino-mqtt: its connect does not
  block (the button keeps working with an unreachable broker) and it exposes the retain flag, which
  the contract needs to ignore retained commands.
- **No Wi-Fi wait at boot.** `WiFi.begin()` returns at once; everything network-related is polled.
- **Portal is non-blocking** and opens on a 5 s hold, or by itself while no broker is configured
  (first boot). It closes after 5 minutes.
- **The OTA password is also the portal AP password.** No secret in the code, and the AP is open only
  before the first password exists. Lost password: erase and flash over USB.
- **OTA stays off** until a password of 8+ characters is saved.
- **`/update`, `/u` and `/erase` return 404.** WiFiManager serves them regardless of its menu; they
  allow firmware upload and Wi-Fi erase from the portal network.
- **Board restarts after a portal save** (fan goes off). Simpler than re-wiring MQTT and OTA live.
- **Settings in EEPROM** as one struct with a magic number; Wi-Fi credentials stay in the SDK.
- **`state` is commanded, not measured.** There is no feedback from relays or motor.
- **Relay release is unconditional, engage goes through 500 ms**, including speed 0 -> 1 and the
  report of speed 0.

- **Latching switch (D5 to GND, `INPUT_PULLUP`).** Asked for: closing it turns speed 1 on. Chosen
  as defaults, not asked for: opening turns off; only a change commands; a switch already closed at
  power-up does not start the fan, like everything else here. To change what each position does,
  edit `fan::Switch::update`.

## Known limits
- While the portal is connecting to the Wi-Fi just typed (up to 15 s), the button does not respond.
- WiFiManager's own labels (Configure WiFi, Save, Exit) are in English.
- With Wi-Fi already connected, the portal page is also reachable from the LAN during its 5 minutes.
- The broker address should be an IP; `.local` names are not resolved by the board.
- MQTT has no TLS: passwords cross the LAN in clear text.
