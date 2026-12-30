#!/usr/bin/env bash
# Puts the Home Assistant container of this host in the network where only the broker answers, as fan-broker.
# up.sh runs it when the Home Assistant password exists. The link is lost when that container is recreated, or
# when this stack goes down while it is stopped; the next ./up.sh brings it back.
# It never stops the fan from starting.
set -uo pipefail

container=homeassistant
network=googly-fan_home-assistant

if ! docker inspect --type container "$container" >/dev/null 2>&1; then
  echo "No $container container on this host: nothing to connect to the broker." >&2
  exit 0
fi
# By id: a stopped container keeps the name of a network that was removed, and cannot start until it is connected again.
current=$(docker network inspect --format '{{.Id}}' "$network" 2>/dev/null || true)
linked=$(docker inspect --type container --format "{{with index .NetworkSettings.Networks \"$network\"}}{{.NetworkID}}{{end}}" "$container" 2>/dev/null || true)
if [ -z "$current" ] || [ "$linked" != "$current" ]; then
  if ! docker network connect "$network" "$container"; then
    echo "The $container container did not join $network, so it cannot reach the broker." >&2
    exit 0
  fi
fi
echo 'ok: Home Assistant can reach the broker at fan-broker, port 1883, user home-assistant'
