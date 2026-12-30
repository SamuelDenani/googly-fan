#!/usr/bin/env bash
# Starts the stack with the secrets from Bitwarden Secrets Manager. Writes no secret file.
#
#   ./up.sh                 start or update
#   ./up.sh --hold-tunnel   leave the tunnel ready but stopped: docker start googly-fan-tunnel-1
#   ./up.sh --force         publish the tunnel even if another copy answers
#   ./up.sh --reset-token   forget the token saved in the macOS Keychain, ask again
#
# Needs: docker compose and bws (Bitwarden Secrets Manager CLI); curl for the tunnel.
# Token: BWS_ACCESS_TOKEN; else the macOS Keychain, or on Linux the one homelab-ponte's subir.sh
#        keeps with systemd-creds (needs sudo); else prompted.
# Settings that are not secret: the terminal, else deploy/.env (see .env.example).
#        BWS_PROJECT_ID    limits bws to one project; required on Linux
#        COMPOSE_PROFILES  tunnel publishes /mcp (needs FAN_MCP_TOKEN, FAN_TUNNEL_TOKEN)
#                          tailnet puts the panel at https://fan.<tailnet>.ts.net (shows a login link once)
#        ALLOWED_HOSTS WEB_PORT MQTT_PORT WEB_BIND MQTT_BIND
# Home Assistant: with MQTT_PASSWORD_HOME_ASSISTANT in Bitwarden, its container can reach the broker
#        (docs/home-assistant.md).
# Electrowright: with MQTT_PASSWORD_ELECTROWRIGHT in Bitwarden, its bench can watch the board
#        (docs/electrowright.md).
# Greenhouse: with MQTT_PASSWORD_GREENHOUSE_CORE in Bitwarden, its server can use the broker
#        (docs/greenhouse.md).
set -euo pipefail
cd "$(dirname "$0")"

keychain_service=googly-fan-bws
account=${USER:-$(id -un)}
cred_file=/etc/ponte/bws-access-token.cred
public_mcp=https://fan.samueldenani.com/mcp

reset_token=false
force=false
hold=false
for arg in "$@"; do
  case "$arg" in
    --reset-token) reset_token=true ;;
    --force) force=true ;;
    --hold-tunnel) hold=true ;;
    *) echo "unknown option: $arg" >&2; exit 2 ;;
  esac
done

# Only the name is printed, never the value.
secrets='MQTT_PASSWORD_SERVER|MQTT_PASSWORD_FAN|MQTT_PASSWORD_HOME_ASSISTANT|MQTT_PASSWORD_ELECTROWRIGHT|MQTT_PASSWORD_GREENHOUSE_CORE|FAN_MCP_TOKEN|FAN_TUNNEL_TOKEN|FAN_OTA_PASSWORD|BWS_ACCESS_TOKEN'
if [ -f .env ]; then
  found=$(grep -v '^[[:space:]]*#' .env | grep -oE "($secrets)[[:space:]]*[=:]" | head -n 1 || true)
  if [ -n "$found" ]; then
    echo "remove the ${found%%[!A-Z_]*} line from deploy/.env: secrets come from Bitwarden" >&2
    exit 1
  fi
fi

# The values the script itself needs. Compose reads the rest of .env on its own.
from_env_file() {
  [ -f .env ] || return 0
  sed -nE "s/^[[:space:]]*(export[[:space:]]+)?$1[[:space:]]*=//p" .env | tail -n 1 | sed 's/[[:space:]]#.*//' | tr -d "\"' \r"
}
[ -n "${BWS_PROJECT_ID+x}" ] || BWS_PROJECT_ID=$(from_env_file BWS_PROJECT_ID)
[ -n "${COMPOSE_PROFILES+x}" ] || COMPOSE_PROFILES=$(from_env_file COMPOSE_PROFILES)
export COMPOSE_PROFILES

has_profile() { case ",$COMPOSE_PROFILES," in *,"$1",* | *',*,'*) return 0 ;; esac; return 1; }

for bin in docker bws; do
  command -v "$bin" >/dev/null || { echo "missing: $bin" >&2; exit 1; }
done

has_keychain() { [ "$(uname -s)" = Darwin ] && command -v security >/dev/null; }
has_creds() { [ "$(uname -s)" = Linux ] && command -v systemd-creds >/dev/null && command -v sudo >/dev/null; }

if [ "$(uname -s)" = Linux ] && [ -z "$BWS_PROJECT_ID" ]; then
  echo 'BWS_PROJECT_ID is required on Linux: the stored token also reads the homelab-ponte secrets,' >&2
  echo 'and without it bws would load those too. Set it in deploy/.env (see .env.example).' >&2
  exit 1
fi

# Two copies of one tunnel share its requests. With none here, a 401 means another one is serving.
if has_profile tunnel && ! $hold; then
  command -v curl >/dev/null || { echo 'missing: curl' >&2; exit 1; }
  here=$(docker ps -q --filter label=com.docker.compose.project=googly-fan --filter label=com.docker.compose.service=tunnel)
  if [ -z "$here" ]; then
    code=$(curl -s -m 10 -o /dev/null -w '%{http_code}' -X POST "$public_mcp" || true)
    if [ "$code" = 401 ] && ! $force; then
      echo "another copy already answers at $public_mcp. Stop it there first" >&2
      echo '(docker compose --profile tunnel stop tunnel), or run ./up.sh --force.' >&2
      exit 1
    fi
  fi
fi

if $reset_token && has_keychain; then
  security delete-generic-password -s "$keychain_service" -a "$account" >/dev/null 2>&1 || true
fi

# A value left over in this terminal must not pass for one that came from Bitwarden.
unset MQTT_PASSWORD_SERVER MQTT_PASSWORD_FAN MQTT_PASSWORD_HOME_ASSISTANT MQTT_PASSWORD_ELECTROWRIGHT \
  MQTT_PASSWORD_GREENHOUSE_CORE FAN_MCP_TOKEN FAN_TUNNEL_TOKEN

save=false
from_creds=false
if [ -z "${BWS_ACCESS_TOKEN:-}" ]; then
  if has_keychain; then
    BWS_ACCESS_TOKEN=$(security find-generic-password -s "$keychain_service" -a "$account" -w 2>/dev/null || true)
  elif has_creds && sudo test -f "$cred_file"; then
    BWS_ACCESS_TOKEN=$(sudo systemd-creds decrypt --name=bws-access-token "$cred_file" - || true)
    [ -z "$BWS_ACCESS_TOKEN" ] || from_creds=true
  fi
  if [ -z "${BWS_ACCESS_TOKEN:-}" ]; then
    read -r -s -p 'BWS_ACCESS_TOKEN: ' BWS_ACCESS_TOKEN || true
    echo >&2
    [ -n "$BWS_ACCESS_TOKEN" ] || { echo 'no token, nothing was started' >&2; exit 1; }
    ! has_keychain || save=true
  fi
fi
export BWS_ACCESS_TOKEN

check=': "${MQTT_PASSWORD_SERVER:?missing in Bitwarden}" "${MQTT_PASSWORD_FAN:?missing in Bitwarden}"'

start='docker compose up -d --build'
if $hold && has_profile tunnel; then
  # Created with its token now, so starting it later needs neither Bitwarden nor sudo.
  start="$start --scale tunnel=0 && docker compose create tunnel"
fi
# Only bws knows whether the optional password exists.
start="$start && { [ -z \"\${MQTT_PASSWORD_HOME_ASSISTANT:-}\" ] || ./home-assistant-link.sh; }"

# bws removes BWS_ACCESS_TOKEN from the environment of the command it runs.
bws run ${BWS_PROJECT_ID:+--project-id "$BWS_PROJECT_ID"} -- "$check && $start" || {
  status=$?
  if $from_creds; then
    echo "Failed. If the token in $cred_file was revoked, renew it in homelab-ponte: ./subir.sh --primary --reset-token" >&2
  else
    echo 'Failed. If the saved token was revoked or replaced, run ./up.sh --reset-token' >&2
  fi
  exit "$status"
}

# Saved only after it worked. `security -i` keeps the token out of the process list.
if $save; then
  printf 'add-generic-password -U -s %s -a "%s" -w "%s"\n' "$keychain_service" "$account" "$BWS_ACCESS_TOKEN" |
    security -i >/dev/null && echo "token saved in the Keychain ($keychain_service)" >&2
fi

if has_profile tailnet; then ./tailnet-login.sh; fi
