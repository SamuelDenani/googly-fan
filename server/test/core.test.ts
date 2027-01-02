import assert from 'node:assert/strict';
import { afterEach, beforeEach, test } from 'node:test';
import { SimBoard } from '../sim/board.ts';
import { TOPIC } from '../src/contract.ts';
import { Fan } from '../src/core.ts';
import { rawClient, sleep, startBroker, until } from './helpers.ts';

let broker: Awaited<ReturnType<typeof startBroker>>;
let fan: Fan;
const closers: (() => unknown)[] = [];

beforeEach(async () => {
  broker = await startBroker();
  fan = new Fan({ url: broker.url, timeoutMs: 600, reconnectMs: 100 });
  await until(fan, (s) => s.brokerUp);
});

afterEach(async () => {
  for (const close of closers.splice(0)) await close();
  await fan.close();
  await broker.close();
});

async function withSim(deadTimeMs = 100) {
  const sim = new SimBoard({ url: broker.url, deadTimeMs });
  closers.push(() => sim.stop());
  await until(fan, (s) => s.online && s.speed === 0);
  return sim;
}

/** A board that reports online but never obeys. */
async function deafBoard() {
  const client = await rawClient(broker.url);
  closers.push(() => client.endAsync(true));
  await client.publishAsync(TOPIC.state, '0', { retain: true, qos: 1 });
  await client.publishAsync(TOPIC.availability, 'online', { retain: true, qos: 1 });
  await until(fan, (s) => s.online && s.speed === 0);
  return client;
}

const sets = () => broker.published.filter((m) => m.topic === TOPIC.set);

test('refuses commands and publishes nothing while the board is offline', async () => {
  assert.deepEqual(fan.snapshot(), { brokerUp: true, online: false, speed: null, pending: null, arm: null, armPending: null, calibration: null });
  await assert.rejects(fan.setSpeed(1), { reason: 'offline' });
  assert.equal(sets().length, 0);
});

test('confirms only when the board reports the speed, and never retains a command', async () => {
  await withSim(150);
  const started = Date.now();
  const done = fan.setSpeed(2);
  assert.deepEqual([fan.snapshot().speed, fan.snapshot().pending], [0, 2]);
  assert.equal((await done).speed, 2);
  assert.ok(Date.now() - started >= 140, 'confirmed before the dead time');
  assert.deepEqual(sets(), [{ topic: TOPIC.set, payload: '2', retain: false }]);
});

test('asking for the current speed is confirmed by a republish', async () => {
  await withSim();
  assert.equal((await fan.setSpeed(0)).speed, 0);
});

test('a newer command supersedes the older one', async () => {
  await withSim();
  const first = fan.setSpeed(1);
  const second = fan.setSpeed(2);
  await assert.rejects(first, { reason: 'superseded' });
  assert.equal((await second).speed, 2);
});

test('times out when the board does not confirm; other states do not count', async () => {
  const board = await deafBoard();
  const done = fan.setSpeed(2);
  await board.publishAsync(TOPIC.state, '1', { retain: true, qos: 1 });
  await assert.rejects(done, { reason: 'timeout' });
  assert.deepEqual([fan.snapshot().speed, fan.snapshot().pending], [1, null]);
});

test('ignores invalid state and availability payloads', async () => {
  const board = await deafBoard();
  for (const bad of ['3', ' 1', '1\n', '{"speed":1}', '']) await board.publishAsync(TOPIC.state, bad, { qos: 1 });
  await board.publishAsync(TOPIC.availability, 'maybe', { qos: 1 });
  await sleep(100);
  assert.deepEqual([fan.snapshot().online, fan.snapshot().speed], [true, 0]);
});

test('board going offline fails the command and hides the last speed', async () => {
  const board = await deafBoard();
  const done = fan.setSpeed(1);
  await board.publishAsync(TOPIC.availability, 'offline', { retain: true, qos: 1 });
  await assert.rejects(done, { reason: 'offline' });
  assert.deepEqual(fan.snapshot(), { brokerUp: true, online: false, speed: null, pending: null, arm: null, armPending: null, calibration: null });
});

test('losing the broker shows nothing as current', async () => {
  await withSim();
  await broker.close();
  const snapshot = await until(fan, (s) => !s.brokerUp);
  assert.deepEqual(snapshot, { brokerUp: false, online: false, speed: null, pending: null, arm: null, armPending: null, calibration: null });
  await assert.rejects(fan.setSpeed(1), { reason: 'offline' });
  broker = await startBroker(); // for afterEach
});

test('a command that was never acknowledged is not replayed after reconnecting', async () => {
  await deafBoard();
  let attempts = 0;
  broker.aedes.authorizePublish = (_client, packet, done) => {
    // The first command is swallowed (no PUBACK ever); a replay would be let through and counted.
    if (packet.topic !== TOPIC.set || attempts++ > 0) return done(null);
  };
  await assert.rejects(fan.setSpeed(2), { reason: 'timeout' });
  broker.dropClients();
  await until(fan, (s) => !s.brokerUp);
  await until(fan, (s) => s.brokerUp);
  await sleep(300);
  assert.equal(attempts, 1);
});

test('the arm is confirmed when it arrives, apart from the speed', async () => {
  const sim = await withSim();
  assert.deepEqual([fan.snapshot().arm, fan.snapshot().calibration], ['center', { center: 0, up: 15, down: 15, reverse: false, hold: false }]);
  const moved = fan.moveArm('up');
  const speed = fan.setSpeed(1);
  assert.deepEqual([fan.snapshot().arm, fan.snapshot().armPending, fan.snapshot().pending], ['center', 'up', 1]);
  assert.equal((await moved).arm, 'up');
  assert.equal((await speed).speed, 1);
  const calibration = { center: -5, up: 30, down: 20, reverse: true, hold: true };
  assert.deepEqual((await fan.calibrate(calibration)).calibration, calibration);
  assert.deepEqual(sim.calibration, calibration);
  assert.ok(broker.published.filter((m) => m.topic.endsWith('/set')).every((m) => !m.retain));
});

test('a board without the servo answers the speed and nothing about the arm', async () => {
  await deafBoard();
  assert.deepEqual([fan.snapshot().arm, fan.snapshot().calibration], [null, null]);
});
