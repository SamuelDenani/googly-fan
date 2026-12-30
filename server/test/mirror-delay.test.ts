import assert from 'node:assert/strict';
import { afterEach, beforeEach, test } from 'node:test';
import { mirrorDelays } from '../e2e/mirror-delay.ts';
import { SimBoard } from '../sim/board.ts';
import { TOPIC } from '../src/contract.ts';
import { eventually, rawClient, startBroker } from './helpers.ts';

let broker: Awaited<ReturnType<typeof startBroker>>;
let sim: SimBoard | undefined;

beforeEach(async () => {
  broker = await startBroker();
});

afterEach(async () => {
  await sim?.stop();
  sim = undefined;
  await broker.close();
});

const quick = () => mirrorDelays({ url: broker.url, rounds: 3, settleMs: 100, timeoutMs: 1000 });

test('times each release and puts back the speed it found', async () => {
  sim = new SimBoard({ url: broker.url, deadTimeMs: 20, savedSpeed: 2 });
  const board = sim;
  await eventually(() => broker.published.some((m) => m.payload === 'online'));
  const delays = await quick();
  assert.equal(delays.length, 3);
  assert.ok(delays.every((ms) => ms > 0 && ms < 1000), delays.join(' '));
  await eventually(() => board.speed === 2);
});

test('commands nothing when the fan is not there', async () => {
  const listener = await rawClient(broker.url);
  const commands: string[] = [];
  await listener.subscribeAsync(TOPIC.set);
  listener.on('message', (_, payload) => commands.push(payload.toString()));
  await assert.rejects(quick(), /not online/);
  assert.deepEqual(commands, []);
  await listener.endAsync();
});
