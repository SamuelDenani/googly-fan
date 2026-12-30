#!/usr/bin/env bash
# Puts the Home Assistant container of this host in the network where only the broker answers, as fan-broker.
# up.sh runs it when the Home Assistant password exists. The link stays with the container: only when that one
# is recreated does it get lost, and the next ./up.sh brings it back. It never stops the fan from starting.
set -uo pipefail

container=homeassistant
network=googly-fan_home-assistant

networks=$(docker inspect --type container --format '{{json .NetworkSettings.Networks}}' "$container" 2>/dev/null || true)
case "$networks" in
  *"\"$network\""*) ;;
  '{'*)
    if ! docker network connect "$network" "$container"; then
      echo "The $container container did not join $network, so it cannot reach the broker." >&2
      exit 0
    fi
    ;;
  *)
    echo "No $container container on this host: nothing to connect to the broker." >&2
    exit 0
    ;;
esac
echo 'ok: Home Assistant can reach the broker at fan-broker, port 1883, user home-assistant'
