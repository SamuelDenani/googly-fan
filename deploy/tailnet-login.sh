#!/usr/bin/env bash
# Puts this host's `fan` node in the tailnet with a login link, so no auth key is created or stored.
# up.sh runs it with the `tailnet` profile. Does nothing when the node is already in.
# The identity stays in the tailscale-state volume. Same idea as homelab-ponte's scripts/tailscale-login.sh.
set -euo pipefail
cd "$(dirname "$0")"

node=fan
pause=${POLL_SECONDS:-3}
machines=https://login.tailscale.com/admin/machines

# Without a login the service restarts every minute, so one unanswered question means nothing.
state=''
name=''
read_status() {
  local json tries
  for ((tries = 0; tries < 10; tries++)); do
    [ "$tries" -eq 0 ] || sleep "$pause"
    json=$(docker compose exec -T tailscale tailscale --socket=/tmp/tailscaled.sock status --json --peers=false </dev/null 2>/dev/null | tr -d ' \t\r\n' || true)
    state=$(sed -n 's/.*"BackendState":"\([A-Za-z]*\)".*/\1/p' <<<"$json")
    name=$(sed -n 's/.*"DNSName":"\([^".]*\).*/\1/p' <<<"$json")
    case "$state" in Running | NeedsLogin | NeedsMachineAuth | Stopped) return 0 ;; esac
  done
}

read_status
joined=false
if [ "$state" != Running ]; then
  # The service gives up on a login after a minute and shows another link. A one-off container on the same
  # volume waits for the click; the service stops meanwhile, or two processes would share one identity.
  docker compose stop tailscale >/dev/null 2>&1
  trap 'docker compose start tailscale >/dev/null 2>&1 || true' EXIT
  echo 'Open the link on any device with your Tailscale account and press Connect. It lasts 15 minutes.'
  # shellcheck disable=SC2016 # expanded by the container's shell
  docker compose run --rm --no-deps --entrypoint sh -e "NODE=$node" tailscale -c '
    tailscaled --tun=userspace-networking --statedir=/var/lib/tailscale --socket=/tmp/login.sock >/tmp/tailscaled.log 2>&1 &
    tries=0
    until [ -S /tmp/login.sock ]; do
      tries=$((tries + 1))
      if [ "$tries" -gt 50 ]; then cat /tmp/tailscaled.log >&2; exit 1; fi
      sleep 0.2
    done
    exec tailscale --socket=/tmp/login.sock up --hostname="$NODE" --accept-dns=false --timeout=15m'
  docker compose start tailscale >/dev/null
  trap - EXIT
  joined=true
  read_status
fi

if [ "$state" != Running ]; then
  echo "The $node node is not in the tailnet (${state:-no answer}). Run ./tailnet-login.sh again." >&2
  exit 1
fi
if [ "$name" != "$node" ]; then
  echo "It joined as '${name:-unknown}', not '$node': an old machine kept the name." >&2
  echo "Delete the old one and rename this one at $machines" >&2
  exit 1
fi
echo "ok: $node is in the tailnet"
! $joined || echo "One click left, or it drops out in months: $machines, $node, ..., Disable key expiry."
