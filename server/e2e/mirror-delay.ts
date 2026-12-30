// How long a relay takes to reach the mirror, on the network this runs in. IT MOVES THE FAN: speed 1,
// then off, a few times, and back to the speed it found.
// Only the release is timed: it happens as soon as the command arrives, while engaging waits for the dead
// time. So the number holds the command's way to the board too, and is more than the mirror alone takes.
import mqtt, { type MqttClient } from 'mqtt';
import { TOPIC, parseSpeed } from '../src/contract.ts';

export interface DelayOptions {
  url: string;
  /** Of the `server` user, which commands the fan. */
  serverPassword?: string;
  /** Of the `electrowright` user, which hears the board. */
  mirrorPassword?: string;
  rounds?: number;
  /** Between two commands: the motor is not to be hammered, and the relays need their dead time. */
  settleMs?: number;
  timeoutMs?: number;
}

const sleep = (ms: number) => new Promise((resolve) => setTimeout(resolve, ms));

/** Milliseconds of each release, from the command to its event. */
export async function mirrorDelays({ url, serverPassword, mirrorPassword, rounds = 5, settleMs = 2000, timeoutMs = 5000 }: DelayOptions) {
  const open = (username: string, password?: string) =>
    mqtt.connectAsync(url, { username, password, reconnectPeriod: 0, connectTimeout: timeoutMs });
  const clients: MqttClient[] = [];
  try {
    const server = await open('server', serverPassword);
    clients.push(server);
    const mirror = await open('electrowright', mirrorPassword);
    clients.push(mirror);

    let speed: string | undefined;
    let online = false;
    let released: ((at: number) => void) | undefined;
    server.on('message', (topic, payload) => {
      if (topic === TOPIC.state) speed = payload.toString();
      if (topic === TOPIC.availability) online = payload.toString() === 'online';
    });
    mirror.on('message', (topic, payload) => {
      // The relay module is active LOW: 1 is released.
      const event = JSON.parse(payload.toString()) as { pin?: string; value?: number };
      if (event.pin === 'D1' && event.value === 1) released?.(performance.now());
    });
    await server.subscribeAsync([TOPIC.state, TOPIC.availability], { qos: 1 });
    await mirror.subscribeAsync('ew/fan/event', { qos: 1 });
    await sleep(500);
    const before = parseSpeed(speed ?? '');
    if (!online || before === null) throw new Error('the fan is not online');

    const command = (to: string) => server.publishAsync(TOPIC.set, to, { qos: 1 });
    const delays: number[] = [];
    try {
      for (let round = 0; round < rounds; round++) {
        await command('1');
        await sleep(settleMs);
        const arrived = new Promise<number>((resolve, reject) => {
          const timer = setTimeout(() => reject(new Error('no event from the board: is the new firmware on it?')), timeoutMs);
          released = (at) => {
            clearTimeout(timer);
            resolve(at);
          };
        });
        const sent = performance.now();
        const [, at] = await Promise.all([command('0'), arrived]);
        released = undefined;
        delays.push(at - sent);
        await sleep(settleMs);
      }
    } finally {
      await command(String(before));
    }
    return delays;
  } finally {
    await Promise.all(clients.map((client) => client.endAsync()));
  }
}

if (import.meta.main) {
  const env = process.env;
  const delays = await mirrorDelays({
    url: env.MQTT_URL ?? 'mqtt://localhost:1883',
    serverPassword: env.MQTT_PASSWORD_SERVER,
    mirrorPassword: env.MQTT_PASSWORD_ELECTROWRIGHT,
  });
  const sorted = [...delays].sort((a, b) => a - b);
  console.log(`relay to mirror, in ms: ${delays.map((ms) => ms.toFixed(0)).join(' ')}`);
  console.log(`median ${sorted[Math.floor(sorted.length / 2)]!.toFixed(0)} ms, worst ${sorted.at(-1)!.toFixed(0)} ms (goal: 300)`);
}
