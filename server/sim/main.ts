import { createInterface } from 'node:readline';
import { SimBoard } from './board.ts';

const env = process.env;
const url = env.MQTT_URL ?? 'mqtt://localhost:1883';
const board = new SimBoard({
  url,
  username: env.MQTT_USERNAME ?? 'fan',
  password: env.MQTT_PASSWORD ?? env.MQTT_PASSWORD_FAN,
  deadTimeMs: Number(env.DEAD_TIME_MS ?? 500),
  log: (line) => console.log(`[sim] ${line}`),
});
console.log(`[sim] board for ${url}. Enter = press the button, Ctrl+C = cut the power.`);
createInterface({ input: process.stdin }).on('line', () => board.press());
// No clean disconnect on purpose: exiting lets the broker publish the last will.
process.on('SIGINT', () => process.exit(0));
