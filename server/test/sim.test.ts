import assert from 'node:assert/strict';
import { afterEach, beforeEach, test } from 'node:test';
import type { MqttClient } from 'mqtt';
import { SimBoard } from '../sim/board.ts';
import { type Speed, TOPIC } from '../src/contract.ts';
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

test('dying without goodbye triggers the retained last will', async () => {
  const board = await boot();
  await board.stop();
  sim = undefined;
  await eventually(() => reported(TOPIC.availability).at(-1) === 'offline');
});
