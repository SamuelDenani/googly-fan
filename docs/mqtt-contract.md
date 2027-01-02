# MQTT contract

Single source of truth for firmware, server and simulated board. Change it here first.

Device id: `fan` (MQTT client id and default MQTT username of the board).

| Topic | Direction | Payload | QoS | Retain |
|---|---|---|---|---|
| `home/fan/speed/set` | server, Home Assistant -> board | `0`, `1` or `2` | 1 (Home Assistant: 0) | **no** |
| `home/fan/speed/state` | board -> server, Home Assistant | `0`, `1` or `2` | 1 | yes |
| `home/fan/arm/set` | server -> board | `up`, `center` or `down` | 1 | **no** |
| `home/fan/arm/state` | board -> server | `up`, `center` or `down` | 1 | yes |
| `home/fan/arm/calibration/set` | server -> board | `center,up,down,reverse,hold` | 1 | **no** |
| `home/fan/arm/calibration/state` | board -> server | `center,up,down,reverse,hold` | 1 | yes |
| `home/fan/availability` | board -> server, Home Assistant | `online` or `offline` | 1 | yes |
| `homeassistant/fan/googly_fan/config` | server -> Home Assistant | JSON, `server/src/home-assistant.ts` | 1 | yes |
| `ew/fan/hello`, `ew/fan/event`, `ew/fan/live` | board -> Electrowright | JSON | 1, 1, 0 | yes, no, no |
| `ew/fan/watch` | Electrowright -> board | JSON | 0 | no |

The `ew/fan` topics are the live mirror of [Electrowright](electrowright.md), and their format is its
[protocol](../vendor/electrowright/docs/protocol.md). They only tell: nothing there moves a relay.

The payloads of the `home/fan` topics are plain ASCII, exactly one of the listed values: no spaces, no newline, no JSON.
A calibration is five whole numbers, as in `0,15,15,0,0`; see [the servo arm](#servo-arm).

## Board behaviour
- Every commanded speed (app, MCP, button, switch) is saved in flash when it changes. An off the
  firmware forces (start of an OTA update) is not a command and is not saved.
- Boots with both relays off, then restores the saved speed, also after a power cut, without
  waiting for Wi-Fi or the broker (the 500 ms wait applies). Missing or invalid data means `0`.
- Restart loop: after 3 boots in a row that did not stay up for 60 s, the board stays off until a
  new command arrives, also across further restarts. It logs why on serial.
- A retained `set` or the switch position at boot never changes the restored speed.
- A change turns both relays off, waits 500 ms, then engages at most one. `state` is published after
  that, so it reports what the relays were told to do, not a measurement of the motor.
- A command for a different speed during the wait replaces the target and restarts the wait;
  repeating the pending one changes nothing. A button press advances from the pending target.
- A command equal to the current speed republishes `state` (acts as confirmation).
- Ignores: retained commands, any other payload, anything received on another topic.
- Connects with a clean session, so commands sent while it was offline are dropped, never replayed.
- On connect: subscribe to every `set`, publish `state` and the two `arm` states, then publish `online`. A restored speed is
  engaged first, so `state` already carries it.
- Last will: `offline` on `availability`, retained. Keepalive 15 s, so a dead board is reported in ~25 s.
- The physical button and switch work with no Wi-Fi and no broker.
- Never stops trying to connect, and keeps the current speed meanwhile: no relay moves and nothing is
  written to flash because of an outage. It retries 5 s after a failure, doubling up to 60 s, and
  gives each attempt 20 s, so a broker that comes back is found within about 80 s. A Wi-Fi that comes
  back is used at once.
- The broker may be saved as an IP or as a name, looked up again on every attempt.
- The mirror goes out after `online`, and never holds anything else up. With no room to send, or no broker, its
  events wait in a queue of 64, and the oldest is lost first. Its `D1` and `D2` are levels: `0` is engaged.
- Latching switch on D5: closing it requests `1`, opening it requests `0`. Only a change of
  position counts (not the position at power-up); in between, the app, MCP and button decide, so
  the switch position may disagree with the speed.

## Servo arm
A micro servo (SG90) on D6 that engages or frees the oscillation of the head. It is apart from the fan: nothing
here changes the relays, the button, the switch, the saved speed or the restart guard, nor the other way round.

- **It moves only on a new `arm/set`.** Never at boot, after a power cut, on a reconnection, with a retained
  command or when a calibration arrives: until the first command since power-up, no signal is sent at all.
- Any command drives it, also one for the position it is already in, which puts it back if it was pushed away.
- It moves as a ramp of 60 degrees per second. A new command on the way replaces the target.
- `arm/state` is published on arrival: where it was last told to be, not a measurement. Before any command, `center`.
- After a power cut in the middle of a move, or if somebody turned the arm by hand, the next move starts with a
  quick jump, because a hobby servo does not say where it is.
- After arriving, the signal stays for 1 s and is cut, or stays on with `hold`. With `hold`, a restart still
  sends nothing until the next command.

| Calibration field | Values | Default |
|---|---|---|
| `center` | -30 to 30 degrees from the middle of the servo | `0` |
| `up`, `down` | 0 to 60 degrees from the centre, one to each side | `15` |
| `reverse` | `1` swaps the side that `up` and `down` turn to | `0` |
| `hold` | `1` keeps the signal on after arriving | `0` |

- A calibration outside these limits, or in any other form, is ignored whole. So no message can ask for more than
  90 degrees to either side (600 to 2400 µs).
- An accepted one is saved in flash and published on `calibration/state`, and counts from the next command on.
- The server waits 6 s for `arm/state`, enough for the longest move, and 3 s for `calibration/state`.

## Server behaviour
- Never publishes `set` with retain.
- Shows `state` as current only while `availability` is `online` **and** its own broker link is up.
  Anything else is "offline / unknown".
- Refuses commands while offline.
- "Confirmed" means `state` came back from the board with the requested value (timeout 3 s).
- Announces the fan to Home Assistant on every connection (MQTT discovery), because the broker forgets it.

## Home Assistant behaviour
Set by the discovery message; a real one was tried against it.
- Off is `0`, speed 1 is 50%, speed 2 is 100%. "On" without a speed repeats the current one, or `1` when off.
- "On" with a speed sends two commands: "on", then the speed. The second replaces the first.
- Commands are not retained, and go with QoS 0: its MQTT client keeps QoS 1 messages and sends them after
  reconnecting, which could switch the fan on long after somebody asked.
- Never publishes `set` by itself when it, the broker or the server starts.
- `offline` or a lost broker makes the fan unavailable, and it then refuses commands.
- After a broker restart it may reconnect before the board and show the last `online` and speed until the board is
  back (about 80 s; longer if the board died meanwhile). A command then is lost, never replayed.

## Broker
Mosquitto, no anonymous access, persistence **off**: after a broker restart there is no stale
retained `online`; the board republishes when it reconnects.

| User | Password secret | Can |
|---|---|---|
| `fan` | `MQTT_PASSWORD_FAN` | read `home/fan/speed/set`, `home/fan/arm/set`, `home/fan/arm/calibration/set`, `ew/fan/watch`; write every `state`, `availability`, `ew/fan/hello`, `ew/fan/event`, `ew/fan/live` |
| `server` | `MQTT_PASSWORD_SERVER` | write `home/fan/speed/set`, `home/fan/arm/set`, `home/fan/arm/calibration/set`, `homeassistant/fan/googly_fan/config`; read every `state`, `availability` |
| `home-assistant` | `MQTT_PASSWORD_HOME_ASSISTANT` (optional: without it, no such user) | write `home/fan/speed/set`; read `home/fan/speed/state`, `availability`, `homeassistant/fan/googly_fan/config` |
| `electrowright` | `MQTT_PASSWORD_ELECTROWRIGHT` (optional: without it, no such user) | read `ew/fan/hello`, `ew/fan/event`, `ew/fan/live`, `availability`; write `ew/fan/watch` |
| `greenhouse-core` | `MQTT_PASSWORD_GREENHOUSE_CORE` (optional: without it, no such user) | read and write `greenhouse/#`, and nothing of the fan |

The broker is shared with the [greenhouse](greenhouse.md). For its future boards, every user, the ones above included, may
write `telemetry`, `status` and `ack` and read `cmd` under `greenhouse/<its own name>/`. The fan uses none of that.
