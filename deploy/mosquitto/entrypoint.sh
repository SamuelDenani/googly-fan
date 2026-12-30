#!/bin/sh
# Builds the password file in tmpfs from the environment, then starts Mosquitto.
set -eu

: "${MQTT_PASSWORD_SERVER:?is empty. Start the stack with deploy/up.sh}"
: "${MQTT_PASSWORD_FAN:?is empty. Start the stack with deploy/up.sh}"

passwd_file=/run/mosquitto/passwd
umask 077
: > "$passwd_file"
mosquitto_passwd -b "$passwd_file" server "$MQTT_PASSWORD_SERVER"
mosquitto_passwd -b "$passwd_file" fan "$MQTT_PASSWORD_FAN"
# Optional: without its password, each of these users does not exist and cannot log in.
if [ -n "${MQTT_PASSWORD_HOME_ASSISTANT:-}" ]; then
  mosquitto_passwd -b "$passwd_file" home-assistant "$MQTT_PASSWORD_HOME_ASSISTANT"
fi
if [ -n "${MQTT_PASSWORD_ELECTROWRIGHT:-}" ]; then
  mosquitto_passwd -b "$passwd_file" electrowright "$MQTT_PASSWORD_ELECTROWRIGHT"
fi
if [ -n "${MQTT_PASSWORD_GREENHOUSE_CORE:-}" ]; then
  mosquitto_passwd -b "$passwd_file" greenhouse-core "$MQTT_PASSWORD_GREENHOUSE_CORE"
fi
# A private copy: Mosquitto rejects world-readable ACL files in future versions.
cp /mosquitto/config/acl /run/mosquitto/acl
chown mosquitto:mosquitto /run/mosquitto "$passwd_file" /run/mosquitto/acl
chmod 0700 "$passwd_file" /run/mosquitto/acl
unset MQTT_PASSWORD_SERVER MQTT_PASSWORD_FAN MQTT_PASSWORD_HOME_ASSISTANT MQTT_PASSWORD_ELECTROWRIGHT \
  MQTT_PASSWORD_GREENHOUSE_CORE

exec mosquitto -c /mosquitto/config/mosquitto.conf
