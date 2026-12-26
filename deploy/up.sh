#!/usr/bin/env bash
# Starts the stack with the secrets from Bitwarden Secrets Manager. Writes no secret file.
#
#   ./up.sh                 start or update
#   ./up.sh --reset-token   forget the token saved in the macOS Keychain, ask again
#
# Needs: docker compose and bws (Bitwarden Secrets Manager CLI).
# Env:   BWS_ACCESS_TOKEN  machine account token; else macOS Keychain; else prompted
#        BWS_PROJECT_ID    optional, limits bws to one project
#        ALLOWED_HOSTS     optional, extra host names (not secret)
#        WEB_PORT MQTT_PORT WEB_BIND MQTT_BIND   optional
#        COMPOSE_PROFILES=tunnel  also publishes /mcp (needs FAN_MCP_TOKEN, FAN_TUNNEL_TOKEN)
set -euo pipefail
cd "$(dirname "$0")"

keychain_service=googly-fan-bws
account=${USER:-$(id -un)}

case "${1:-}" in
  '' | --reset-token) ;;
  *) echo "unknown option: $1" >&2; exit 2 ;;
esac

for bin in docker bws; do
  command -v "$bin" >/dev/null || { echo "missing: $bin" >&2; exit 1; }
done

has_keychain() { [ "$(uname -s)" = Darwin ] && command -v security >/dev/null; }

if [ "${1:-}" = --reset-token ] && has_keychain; then
  security delete-generic-password -s "$keychain_service" -a "$account" >/dev/null 2>&1 || true
fi

# A value left over in this terminal must not pass for one that came from Bitwarden.
unset MQTT_PASSWORD_SERVER MQTT_PASSWORD_FAN FAN_MCP_TOKEN FAN_TUNNEL_TOKEN

save=false
if [ -z "${BWS_ACCESS_TOKEN:-}" ]; then
  if has_keychain; then
    BWS_ACCESS_TOKEN=$(security find-generic-password -s "$keychain_service" -a "$account" -w 2>/dev/null || true)
  fi
  if [ -z "${BWS_ACCESS_TOKEN:-}" ]; then
    read -r -s -p 'BWS_ACCESS_TOKEN: ' BWS_ACCESS_TOKEN || true
    echo >&2
    [ -n "$BWS_ACCESS_TOKEN" ] || { echo 'no token, nothing was started' >&2; exit 1; }
    ! has_keychain || save=true
  fi
fi
export BWS_ACCESS_TOKEN

# bws removes BWS_ACCESS_TOKEN from the environment of the command it runs.
bws run ${BWS_PROJECT_ID:+--project-id "$BWS_PROJECT_ID"} -- \
  ': "${MQTT_PASSWORD_SERVER:?missing in Bitwarden}" "${MQTT_PASSWORD_FAN:?missing in Bitwarden}" && docker compose up -d --build' || {
  status=$?
  echo 'Failed. If the saved token was revoked or replaced, run ./up.sh --reset-token' >&2
  exit "$status"
}

# Saved only after it worked. `security -i` keeps the token out of the process list.
if $save; then
  printf 'add-generic-password -U -s %s -a "%s" -w "%s"\n' "$keychain_service" "$account" "$BWS_ACCESS_TOKEN" |
    security -i >/dev/null && echo "token saved in the Keychain ($keychain_service)" >&2
fi
