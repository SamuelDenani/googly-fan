# Server, web app and MCP

One Node 24 service (`server/`) plus Mosquitto (`deploy/`). The MQTT side is defined in
[mqtt-contract.md](mqtt-contract.md).

```
phone (PWA) --ws /ws--+
                      +--> Fan (src/core.ts) --mqtt--> Mosquitto <--mqtt-- board (or sim)
MCP client --/mcp-----+
```

| Path | What |
|---|---|
| `server/src/core.ts` | fan state and commands, the only thing that talks MQTT |
| `server/src/app.ts` | static PWA, `/ws`, `/mcp`, `/healthz` |
| `server/src/mcp.ts` | tools `get_fan_state` and `set_fan_speed` |
| `server/src/guard.ts` | Host and Origin checks |
| `server/public/` | the web app (plain HTML, CSS, JS) |
| `server/src/home-assistant.ts` | how the fan announces itself to [Home Assistant](home-assistant.md) |
| `server/sim/` | simulated board: `lib/fan` as `fan.wasm`, and the shell around it |
| `deploy/` | Compose stack and `up.sh` |

## Run locally

```sh
cd server
npm ci
npm run typecheck
npm test        # no Docker needed (in-process broker); the page test needs Google Chrome,
                # or CHROME_PATH pointing at a Chromium binary
npm run e2e     # real compose stack under its own project name, removed afterwards
```

With the real broker and a simulated board, in two terminals. `up.sh` needs the secrets in
Bitwarden; the sim needs the board password in its environment:

```sh
deploy/up.sh
cd server && bws run -- 'npm run sim'
```

The simulated board runs the fan's own logic, compiled to WebAssembly, and its loader comes from
`vendor/electrowright`: run `git submodule update --init` once per clone, and after a pull that moves it.
Changed `lib/fan`? `npm run sim:build` compiles it again. It needs Zig (`pip install ziglang==0.17.1`);
without it, CI prints the new file in base64 in the log of the run that refuses the old one.

In the sim, Enter presses the button and Ctrl+C cuts the power. Sim variables: `MQTT_URL`,
`MQTT_USERNAME` (`fan`), `MQTT_PASSWORD` or `MQTT_PASSWORD_FAN`, `DEAD_TIME_MS` (500; the board's whole
clock runs faster or slower to match).
Do not run the sim while the real board is on the same broker: both use client id `fan` and
would keep disconnecting each other.

## Configuration

| Variable | Default | Where |
|---|---|---|
| `MQTT_PASSWORD_SERVER`, `MQTT_PASSWORD_FAN` | none (required) | Bitwarden Secrets Manager |
| `MQTT_PASSWORD_HOME_ASSISTANT`, `MQTT_PASSWORD_ELECTROWRIGHT`, `MQTT_PASSWORD_GREENHOUSE_CORE` | none (no such user) | Bitwarden Secrets Manager |
| `ALLOWED_HOSTS` | empty | extra host names, comma separated |
| `WEB_PORT`, `MQTT_PORT` | 8790, 1883 | host ports (compose) |
| `WEB_BIND`, `MQTT_BIND` | 0.0.0.0 | host addresses (compose) |
| `COMPOSE_PROFILES`, `BWS_PROJECT_ID` | none | `up.sh`; the project id is required on Linux |
| `MQTT_URL`, `MQTT_USERNAME`, `MQTT_PASSWORD`, `PORT`, `BIND` | see `src/main.ts` | service, outside compose |

Settings that are not secret can live in `deploy/.env` (see `deploy/.env.example`).

## HTTPS and installing the PWA

The app works over plain HTTP on the LAN. Installing it, and opening it without a network, needs
HTTPS, which comes from Tailscale.

On the host that runs the stack, the `tailnet` Compose profile gives the panel its own node,
`https://fan.<tailnet>.ts.net`, with no port (`deploy/tailscale/serve.json` publishes 443 to the
panel only). The first `up.sh` shows a login link (`deploy/tailnet-login.sh`), so there
is no auth key; the node's identity then stays in the `tailscale-state` volume.

The homelab setup and the move to it are in [homelab.md](homelab.md).

## MCP

Streamable HTTP, stateless, at `/mcp`. With `FAN_MCP_TOKEN` set, every `/mcp` request needs
`Authorization: Bearer <token>`. With 32 or more characters, port 8791 also serves `/mcp` and nothing
else (404): that port, never published on the host, is what the opt-in `tunnel` service exposes.
From claude.ai: [deploy.md](deploy.md), part C. From the tailnet, on the homelab, with the token when one is set:

```sh
claude mcp add --transport http googly-fan https://fan.<tailnet>.ts.net/mcp
```

A host name must pass the check below (an IP, `*.local`, `*.ts.net` or `ALLOWED_HOSTS`).

## Security

The panel has no login: anyone on the LAN or tailnet can switch the fan; `/mcp` asks for the token
when one is set. Never forward the
ports on the router. What is enforced:

- `Host` must be an IP literal, `localhost`, `*.local`, `*.ts.net` or in `ALLOWED_HOSTS`
  (DNS rebinding), else 421.
- On `/ws` and `/mcp`, an `Origin` header must match `Host` (a web page elsewhere cannot drive
  the fan). Clients that send no `Origin` are not browsers and are accepted.
- The page cannot be framed (no tap hijacking) and loads nothing from other origins.
- Speeds, payloads and body sizes are validated.
- Mosquitto: no anonymous access, one user per side, ACL per the contract.

MQTT is unencrypted on the LAN, so someone sniffing the Wi-Fi could read the password.
Passwords are container environment variables, which Docker keeps in its own root-only state;
nothing in this repo writes them to a file (the Mosquitto password file is in tmpfs).

## Decisions

- **No build step.** Node 24 runs `.ts` directly; `tsc --noEmit` only checks.
- **Runtime dependencies:** `mqtt`, `ws`, the MCP SDK and `zod`. Static files and HTTP are
  `node:http`; a framework would add nothing for five routes.
- **One `Fan` object** for both front ends, so "confirmed" and "offline" mean the same thing
  in the app and in MCP.
- **Confirmation** is a non-retained `state` with the requested value. Retained copies are
  history and do not count.
- **Newest command wins.** The board restarts its wait with the new target, so the older
  request fails at once as `superseded` instead of timing out.
- **Abandoned commands are removed from mqtt.js's store.** By default it replays
  unacknowledged QoS 1 publishes after reconnecting, which could switch the fan on minutes
  later.
- **Offline hides the speed** (`speed: null`), so no client can present an old value as current.
  The page alone keeps the last confirmed speed on the device and, with no server, no broker or no
  board, shows it as an old reading with its time. Title, drawing and buttons stay offline, and
  nothing is queued.
- **WebSocket heartbeat** every 10 s as a message, because a page cannot see protocol pings.
  The page reconnects after 25 s of silence and when a phone wakes up.
- **MCP stateless**, a server per request: nothing to keep between two small tools.
- **Home Assistant talks to the board, not to this server.** Discovery needs one message and no new code path,
  and keeps working with the server down. The broker is alone with it in an internal network, so neither the
  panel nor `/mcp` gains a way in. `up.sh` links its container, which runs outside this Compose file.
- **Service worker is network first.** It exists to open the shell and say "Sem conexão", not
  to serve old code. A 502 or worse from a proxy also falls back to the cached shell.
- **Interface.** It is a one-screen remote, not a dashboard. The face is a mint enamel desk
  fan with googly eyes: the fan and the background show the confirmed state (eyes resting,
  rocking, spinning, or closed when unknown), and the dark button marks it. A request is a
  dashed button plus a sentence, never a change to the fan. System rounded font, so nothing
  is downloaded. Reduced motion keeps every state readable without movement.
- **The servo is a second, shorter row**, so the speed stays the main thing. Its calibration is behind **Ajustar**, with the
  test buttons in the same place, and only what was saved on the board counts.
- **Separate compose tmpfs** for the Mosquitto image's data and log volumes, so no volume
  survives a restart and no stale retained `online` can exist.
