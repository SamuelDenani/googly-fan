// How the fan introduces itself to Home Assistant (MQTT discovery). Home Assistant then talks to the board
// on the topics of docs/mqtt-contract.md; nothing here ever publishes a command.
import { TOPIC } from './contract.ts';

export const DISCOVERY_TOPIC = 'homeassistant/fan/googly_fan/config';

export const discovery = {
  unique_id: 'googly_fan',
  name: null, // the entity takes the name of the device
  device: { identifiers: ['googly_fan'], name: 'Ventilador' },
  origin: { name: 'googly-fan', support_url: 'https://github.com/SamuelDenani/googly-fan' },
  availability_topic: TOPIC.availability,
  state_topic: TOPIC.state,
  state_value_template: "{{ 'OFF' if value == '0' else 'ON' }}",
  command_topic: TOPIC.set,
  // "On" carries no speed: keep the one that is running, or start on 1 like the physical switch.
  command_template:
    "{% if value == 'OFF' %}0{% elif is_state_attr(entity_id, 'percentage', 100) %}2{% else %}1{% endif %}",
  percentage_state_topic: TOPIC.state,
  percentage_command_topic: TOPIC.set,
  speed_range_min: 1,
  speed_range_max: 2,
  // A command is for now or for never: not kept by the broker, and not resent by Home Assistant after a lost
  // connection, which is what QoS 1 would do.
  retain: false,
  qos: 0,
} as const;
