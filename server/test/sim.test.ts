import assert from 'node:assert/strict';
import { afterEach, beforeEach, test } from 'node:test';
import type { MqttClient } from 'mqtt';
import { SimBoard } from '../sim/board.ts';
import { type Speed, TOPIC, formatCalibration } from '../src/contract.ts';
import { eventually, rawClient, sleep, startBroker } from './helpers.ts';

let broker: Awaited<ReturnType<typeof startBroker>>;
let server: MqttClient;
let sim: SimBoard | undefined;

beforeEach(async () => {
  broker = await startBroker();
  server = await rawClient(broker.url);
});

afterEach(async () => {
  await sim?.stop();
  sim = undefined;
  await server.endAsync(true);
  await broker.close();
});

const reported = (topic: string) => broker.published.filter((m) => m.topic === topic).map((m) => m.payload);
const states = () => reported(TOPIC.state);
/** What a board with nothing saved tells about the servo arm. */
const ARM_AT_REST = [
  { topic: TOPIC.armState, payload: 'center', retain: true },
  { topic: TOPIC.calibrationState, payload: '0,15,15,0,0', retain: true },
];
const command = (payload: string, retain = false) => server.publishAsync(TOPIC.set, payload, { qos: 1, retain });

async function boot(deadTimeMs = 100, savedSpeed: Speed = 0) {
  sim = new SimBoard({ url: broker.url, deadTimeMs, savedSpeed });
  await eventually(() => reported(TOPIC.availability).includes('online'));
  return sim;
}

test('boots off and publishes state, then online, both retained', async () => {
  await boot();
  assert.deepEqual(broker.published, [
    { topic: TOPIC.state, payload: '0', retain: true },
    ...ARM_AT_REST,
    { topic: TOPIC.availability, payload: 'online', retain: true },
  ]);
});

test('resumes the saved speed after a power cut and reports it before online', async () => {
  const before = await boot(20);
  await command('2');
  await eventually(() => before.speed === 2);
  await before.stop();
  broker.published.length = 0;
  await command('1', true);
  broker.published.length = 0;
  const after = await boot(20, before.saved);
  await sleep(100);
  assert.equal(after.speed, 2);
  assert.deepEqual(broker.published, [
    { topic: TOPIC.state, payload: '2', retain: true },
    ...ARM_AT_REST,
    { topic: TOPIC.availability, payload: 'online', retain: true },
  ]);
});

test('ignores retained and invalid commands', async () => {
  await command('2', true); // waiting for the board before it connects
  const board = await boot(20);
  for (const bad of ['3', '1\n', ' 1', 'on', '{"speed":1}']) await command(bad);
  await sleep(100);
  assert.equal(board.speed, 0);
  assert.deepEqual(states(), ['0']);
});

test('dead time: off first, a new command replaces the target and restarts the wait', async () => {
  const board = await boot(200);
  await command('1');
  await eventually(() => states().length === 2);
  assert.equal(board.speed, 1);

  const started = Date.now();
  await command('2');
  await sleep(100);
  assert.equal(board.speed, 0, 'relays must be off during the wait');
  await command('1');
  await eventually(() => states().length === 3);
  assert.ok(Date.now() - started >= 290, 'wait was not restarted');
  assert.deepEqual(states(), ['0', '1', '1']);
});

test('the current speed republishes state; the button cycles without a command', async () => {
  const board = await boot(20);
  await command('0');
  await eventually(() => states().length === 2);
  for (const expected of [1, 2, 0]) {
    board.press();
    await eventually(() => board.speed === expected && states().at(-1) === String(expected));
  }
});

test('the switch commands when it moves, not where it is', async () => {
  const board = await boot(20);
  board.turnSwitch(true);
  await eventually(() => board.speed === 1);
  board.press();
  await eventually(() => board.speed === 2);
  board.turnSwitch(false);
  await eventually(() => board.speed === 0 && states().at(-1) === '0');
});

test('a fourth power cut in a row leaves it off until a command, like the real board', async () => {
  let board = await boot(100, 2);
  assert.equal(board.speed, 2);
  for (let cut = 1; cut <= 3; cut++) {
    await board.stop();
    broker.published.length = 0;
    sim = board = new SimBoard({ url: broker.url, deadTimeMs: 100, flash: board.flash });
    await eventually(() => reported(TOPIC.availability).includes('online'));
    assert.equal(board.speed, cut < 3 ? 2 : 0, `after ${cut} cuts`);
  }
  await command('1');
  await eventually(() => board.speed === 1);
});

test('the servo moves only on a new command, and a power cut keeps where it was', async () => {
  const arm = (payload: string, retain = false) => server.publishAsync(TOPIC.armSet, payload, { qos: 1, retain });
  await arm('up', true); // waiting for the board before it connects
  let board = await boot(50);
  await server.publishAsync(TOPIC.calibrationSet, '5,20,10,1,1', { qos: 1 });
  await eventually(() => reported(TOPIC.calibrationState).at(-1) === '5,20,10,1,1');
  for (const bad of ['UP', '1', 'up ']) await arm(bad);
  for (const bad of ['5,61,10,1,1', '5,20,10,1', '{}']) await server.publishAsync(TOPIC.calibrationSet, bad, { qos: 1 });
  await sleep(100);
  assert.deepEqual([board.pulse, board.arm, reported(TOPIC.armState)], [0, 'center', ['center']]);
  assert.equal(formatCalibration(board.calibration), '5,20,10,1,1');

  await command('1');
  await eventually(() => board.speed === 1);
  await arm('down');
  await eventually(() => reported(TOPIC.armState).at(-1) === 'down');
  assert.deepEqual([board.pulse, board.speed], [1500 + (5 + 10) * 10, 1]);

  await board.stop();
  broker.published.length = 0;
  sim = board = new SimBoard({ url: broker.url, deadTimeMs: 50, flash: board.flash, armFlash: board.armFlash });
  await eventually(() => reported(TOPIC.availability).includes('online'));
  broker.dropClients();
  await sleep(200);
  assert.deepEqual([board.pulse, board.arm, board.speed], [0, 'down', 1], 'moved by itself');
  assert.equal(formatCalibration(board.calibration), '5,20,10,1,1');
});

type Told = Record<string, unknown>;

/** What the mirror of Electrowright hears, as docs/protocol.md of that repository describes it. */
async function listen() {
  const heard: { topic: string; body: Told; retain: boolean }[] = [];
  broker.aedes.on('publish', ({ topic, payload, retain }) => {
    if (/^ew\/fan\/(hello|event|live)$/.test(topic)) heard.push({ topic, body: JSON.parse(payload.toString()) as Told, retain });
  });
  const events = () => heard.filter((m) => m.topic === 'ew/fan/event').map((m) => m.body);
  const pins = (pin: string) => events().filter((e) => e.pin === pin).map((e) => e.value);
  return { heard, events, pins };
}

test('tells the mirror who it is, then every input, command and relay, in order', async () => {
  const { heard, events, pins } = await listen();
  const board = await boot(50);
  await eventually(() => pins('D5').length === 2); // as first read, and again after the hello
  assert.deepEqual(heard[0], {
    topic: 'ew/fan/hello',
    retain: true,
    body: {
      proto: 1, kind: 'googly-fan', board: 'esp8266-nodemcu', firmware: '1.1.0', boot: 2,
      pins: [
        { pin: 'D1', dir: 'out', signal: 'digital' }, { pin: 'D2', dir: 'out', signal: 'digital' },
        { pin: 'D3', dir: 'in', signal: 'digital' }, { pin: 'D5', dir: 'in', signal: 'digital' },
      ],
    },
  });
  // Levels: the relays are active LOW and nobody touches the button or the switch.
  assert.deepEqual(['D1', 'D2', 'D3', 'D5'].map((pin) => pins(pin).at(-1)), [1, 1, 1, 1]);

  await command('1');
  await eventually(() => pins('D1').at(-1) === 0);
  board.press();
  await eventually(() => pins('D2').at(-1) === 0);
  assert.deepEqual(pins('D1').slice(-2), [0, 1], 'speed 1 is released before speed 2');
  assert.deepEqual(pins('D3').slice(-2), [0, 1], 'the press');
  assert.deepEqual(events().filter((e) => e.type === 'command').map((e) => [e.name, e.value]), [['speed', '1']]);
  assert.deepEqual(events().map((e) => e.seq), events().map((_, i) => i), 'nothing lost, nothing twice');
});

test('without the broker the fan goes on, and tells what happened afterwards', async () => {
  const { events, pins } = await listen();
  sim = new SimBoard({ url: broker.url, deadTimeMs: 20, reconnectMs: 400 });
  const board = sim;
  await eventually(() => reported(TOPIC.availability).includes('online'));
  await command('2');
  await eventually(() => pins('D2').at(-1) === 0);
  const before = events().length;
  broker.dropClients();
  await eventually(() => reported(TOPIC.availability).at(-1) === 'offline');
  assert.equal(board.speed, 2, 'losing the broker moved a relay');
  board.press(); // 2 -> 0
  await eventually(() => board.speed === 0);
  assert.equal(events().length, before, 'told with no broker');
  await eventually(() => pins('D2').at(-1) === 1);
  assert.deepEqual(events().filter((e) => e.type === 'link').map((e) => e.up), [true, false, true]);
  assert.deepEqual(events().map((e) => e.seq), events().map((_, i) => i));
});

test('live goes out only while someone watches, and a retained watch does not count', async () => {
  const { heard } = await listen();
  const lives = () => heard.filter((m) => m.topic === 'ew/fan/live').map((m) => m.body.samples);
  await server.publishAsync('ew/fan/watch', '{"lease_s":30}', { retain: true }); // waiting for the board
  await boot(20);
  await server.publishAsync('ew/fan/watch', 'nonsense');
  await sleep(200);
  assert.deepEqual(lives(), []);
  await server.publishAsync('ew/fan/watch', '{"lease_s":30}');
  await eventually(() => lives().length > 0);
  assert.deepEqual(lives()[0], ['D1', 'D2', 'D3', 'D5'].map((pin) => ({ pin, value: 1 })));
});

test('dying without goodbye triggers the retained last will', async () => {
  const board = await boot();
  await board.stop();
  sim = undefined;
  await eventually(() => reported(TOPIC.availability).at(-1) === 'offline');
});
