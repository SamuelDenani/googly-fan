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
- **Board restarts after a portal save** (fan stops, then resumes). Simpler than re-wiring MQTT and
  OTA live.
- **Settings in EEPROM** as one struct with a magic number; Wi-Fi credentials stay in the SDK.
- **The fan resumes its last speed after a restart**, asked for. It can therefore start by itself
  when the power comes back.
- **Speed and boot count live in a LittleFS file**, not next to the settings: an EEPROM commit
  erases the whole sector, so a power cut during a speed change could lose the broker settings.
  RTC memory would not survive a power cut. LittleFS also spreads the wear.
- **Write a copy, then rename.** `LittleFS.open(path, "w")` on the ESP8266 core syncs the empty
  file at once; the rename is atomic.
- **The boot count is written before the relay engages**, so a supply that dips when the motor
  starts is still counted. That is up to two writes per boot.
- **`state` is commanded, not measured.** There is no feedback from relays or motor.
- **Relay release is unconditional, engage goes through 500 ms**, including speed 0 -> 1 and the
  report of speed 0.

- **Latching switch (D5 to GND, `INPUT_PULLUP`).** Asked for: closing it turns speed 1 on. Chosen
  as defaults, not asked for: opening turns off; only a change commands; a switch already closed at
  power-up does not change the restored speed. To change what each position does,
  edit `fan::Switch::update`.

- **Settings page on the LAN** (`src/web.cpp`), a separate small server rather than WiFiManager's
  web portal: that one has no login on ESP8266 and also serves Wi-Fi changes and firmware upload.
  Digest login with the OTA password (off without one), because whoever can change the broker
  address receives the stored MQTT password. Stored passwords are never sent back; posts from other
  origins are refused; a save reconnects MQTT without restarting, so the fan keeps running.
- **Serial messages are in Portuguese** and never include a password.

## The servo arm

- **`fan::Arm` is a class of its own, not part of `FanDevice`**, so nothing about it can reach a relay, the saved speed
  or the restart guard. It is therefore not in the Electrowright mirror yet.
- **The signal is cut 1 s after arriving**, by default: an SG90 that stands still against a spring overheats. `hold` keeps it.
- **No signal before the first command**, not even to hold: the linkage is hand-made, and a servo that is not where the
  board thinks jumps with the first pulse.
- **The calibration is refused, not clamped, outside the limits**, and the limits add up, so no combination passes 90 degrees.
- **Calibration and position live in `/arm`**, apart from the speed, and are written before the move starts.
- **The core's own `Servo` library**, so there is no new dependency.

## The logic as an Electrowright device

The rules live in `fan::FanDevice` (`lib/fan`), in the format of
[Electrowright](https://github.com/SamuelDenani/electrowright): events in, effects out, no hardware.
`src/main.cpp` is the shell on the board and `server/sim/board.ts` the one around the simulated board, which runs
the same C++ as WebAssembly instead of a second copy of the rules in TypeScript.

- **The classes of `fan.h` did not change**, nor their tests. `FanDevice` only does what `loop()` did, in the same
  order, and `test/test_device` runs it against that old loop over thousands of random boots.
- **Pins carry levels, not meanings**: `D1` at 0 is speed 1 engaged, because the module is active LOW.
- **`home/fan/...` stays in the shells.** It is the fan's own channel: the core says when the state has to be
  reported, and the shell sends it, tries again and keeps the order.
- **Two files in flash.** `/resume` keeps the format it always had, so going back to an older firmware keeps the
  speed. `/boots` counts every boot, for Electrowright.
- **The relays are written in every loop**, as before, and not only when the core moves them: a failed OTA update
  leaves them released, and the next loop brings them back.
- **The mirror has the lowest priority.** At most 4 of its messages wait for the broker's answer, and none goes out
  with less than 10 KB of memory free, so a slow broker cannot take the memory that `home/fan/...` needs.
- **The mirror tells raw levels, bounces included**, because a replay needs what the logic really read.
- **What the mirror does not tell:** the relays that an OTA upload releases, since the upload blocks `loop()`. The
  restart that follows shows as a new boot.
- **Electrowright is a git submodule, on an exact commit.** PlatformIO cannot take a library from a folder inside a
  repository, and npm would bring the whole bench along.

## Known limits
- A speed commanded in the instant the power fails may not be saved; the previous one returns.
- Unplugging the fan 3 times in a row within a minute of each start also trips the restart guard.
- The first boot with this firmware starts off: nothing is saved yet.
- The settings page is plain HTTP: a new MQTT password typed there crosses the LAN in clear text.
- A slow or broken request to that page can stall the loop (button, switch) for a few seconds.
- The MQTT library does not report why a session failed; the broker log does.
- Another device on the broker's port that talks something other than MQTT can crash the MQTT
  library (it uses a packet object it never created). The board restarts, and the restart guard
  leaves the fan off if that repeats. A refusal, silence, or another MQTT broker are all handled.
- While the portal is connecting to the Wi-Fi just typed (up to 15 s), the button does not respond.
- WiFiManager's own labels (Configure WiFi, Save, Exit) are in English.
- With Wi-Fi already connected, the portal page is also reachable from the LAN during its 5 minutes.
- With an IP saved, a broker that moves to another address is not found: save a name.
- A `.local` name is only found on the board's own subnet, and any device there can answer for it and
  receive the MQTT password, as with any plain MQTT broker on the LAN.
- The last good address is kept in RAM only: after a restart the name has to resolve.
- Not proven on the real board yet: finding the server again after its address changes, giving up a hung
  attempt, the Wi-Fi reset. The `.local` lookup worked on 2026-12-30.
- MQTT has no TLS: passwords cross the LAN in clear text.

## Reconnection

What happened on 2026-12-28: the router handed out new addresses. The server moved from `.9` to `.10`,
the board kept trying `.9`, now another device, and never gave up nor got anywhere.

- **The broker can be a name, looked up on every attempt.** See the next section for `.local` names;
  other names go to the router's DNS.
- **If the name is not found, the last address that had a session is tried.** A name that does
  resolve always wins, so an old address is not used by mistake.
- **One attempt at a time, given up after 20 s.** Before, `connect()` ran every 5 s regardless:
  - a device that accepts the connection and stays silent left the library waiting forever: it has no
    timeout before the session exists, and its `connect()` and `disconnect()` both do nothing in that
    state. Not even saving another address on the page got it out;
  - an address that answers nothing piled up attempts for minutes, and one of them failing later
    knocked down a newer connection that was fine.

  The library cannot cancel an attempt, so `dropConnection()` aborts its socket in lwIP
  (`tcp_active_pcbs`), which the library sees as an ordinary dropped connection.
- **Waits double from 5 s to 60 s**, and start over when the Wi-Fi returns or new settings are saved.
- **Wi-Fi: the SDK keeps retrying by itself; we only step in if it seems stuck.** Down for 1 min, then
  every 2, 4, up to 10 min: disconnect and join again. Same if the Wi-Fi says it is up but nothing
  has answered for 10 min, then every 20, up to 60 min. With the server's computer switched off that
  makes the settings page blink out for a few seconds at most once an hour.
- **Never a restart.** It would make the fan click and stop, count for the restart guard, and forget
  the last good address. Everything above does its job without one.
- **`lib/link` only decides; `main.cpp` does.** It cannot reach the relays, and the tests run days of
  outage in it against a simulated network.

## Finding the server by name

Asked for on 2026-12-29: no step on the router (its password is lost), so no reserved addresses.

- **Windows answers for its computer name, which is the machine that forwards the port.** WSL has
  no part in it.
- **lwIP's own `.local` lookup never hears Windows.** It asks from a random port and only takes a
  reply sent back to that port with the same id and question (`dns_recv` in 2.1.3). Windows sends
  the reply to the multicast group on port 5353, with id 0 and no question. Seen on Windows Server
  2022 and 2025 on 2026-12-29; the captured packet is a test in `test/test_mdns`. RFC 6762 6.7
  expects the direct reply.
- **So the board asks from port 5353 and reads what arrives there.** ArduinoOTA's responder
  (`fan.local`) already has that port, and lwIP gives a packet to one socket only, so `main.cpp`
  sends through its socket and looks at each packet before handing it on. `lib/link/mdns` builds
  the question and reads the answer. Without an OTA password there is no responder, and lwIP's lookup
  is used as before.
- **Only an address in the board's own subnet is taken**: a Windows computer also has addresses for
  WSL and Hyper-V.
- **Port 1883 is open to the home network (`LocalSubnet`), not to the board's address**, which has
  changed three times. The broker refuses anyone without a password and the ACL limits each user;
  the Mac served it the same way before.
- **Not chosen: WSL in mirrored mode**, looked into on 2026-12-29 because it would remove the port
  forwarding. It does not help here: it lets WSL *look up* `.local` names, while the board needs the
  desktop to *answer*, which Windows does in either mode. Against it:
  - it changes the network of the whole distro, where homelab-ponte runs, and that repo rules it out;
  - Tailscale [advises against](https://tailscale.com/docs/install/windows/wsl2) running on Windows
    and inside WSL 2 at once. The bridge's node runs isolated in a container, which may be enough, but
    nothing documents that as safe in mirrored mode;
  - Microsoft lists [published Docker ports](https://learn.microsoft.com/en-us/windows/wsl/troubleshooting)
    failing in it as a known issue, and [WSL#40984](https://github.com/microsoft/WSL/issues/40984) was
    still open.
- **Not chosen: fixed addresses set on Windows and on the board.** They could collide with one the
  router hands out, and without its password nobody can see or change that range.
- **Not chosen: another responder on Windows, or a service announced by the server.** One more
  thing to keep running there; WSL's NAT does not let multicast out. **Nor scanning the network for the
  port**: the board would offer its MQTT password to every device.

## Remote MCP

- **Bearer token, no OAuth.** claude.ai's custom connector sends an "API key" as
  `Authorization: Bearer`, as used by homelab-ponte (its docs/duet.md, checked 2026-12-13).
- **A second port instead of checking the Host header**, so no header trick turns a public request
  into a LAN one. If the tunnel is pointed at 8790 by mistake, the host check answers 421.
- **Its own Cloudflare tunnel and token** (`FAN_TUNNEL_TOKEN`): two connectors on one token share
  the traffic.
- **The tunnel container only shares a network with the app**, not with the broker.
