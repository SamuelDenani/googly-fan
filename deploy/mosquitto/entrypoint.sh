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
# A private copy: Mosquitto rejects world-readable ACL files in future versions.
cp /mosquitto/config/acl /run/mosquitto/acl
chown mosquitto:mosquitto /run/mosquitto "$passwd_file" /run/mosquitto/acl
chmod 0700 "$passwd_file" /run/mosquitto/acl
unset MQTT_PASSWORD_SERVER MQTT_PASSWORD_FAN

exec mosquitto -c /mosquitto/config/mosquitto.conf
