import assert from 'node:assert/strict';
import { test } from 'node:test';
import { SimBoard } from '../sim/board.ts';
import { TOPIC } from '../src/contract.ts';
import { Fan } from '../src/core.ts';
import { DISCOVERY_TOPIC, discovery } from '../src/home-assistant.ts';
import { eventually, startBroker, until } from './helpers.ts';

test('announces the fan on every connection, and never commands it by doing so', async (t) => {
  const broker = await startBroker();
  const announced: { payload: string; retain: boolean }[] = [];
  broker.aedes.on('publish', ({ topic, payload, retain }) => {
    if (topic === DISCOVERY_TOPIC) announced.push({ payload: payload.toString(), retain });
  });
  const fan = new Fan({ url: broker.url, reconnectMs: 50 });
  const sim = new SimBoard({ url: broker.url, savedSpeed: 2 });
  t.after(async () => {
    await sim.stop();
    await fan.close();
    await broker.close();
  });
  await until(fan, (s) => s.online);
  assert.deepEqual(announced, [{ payload: JSON.stringify(discovery), retain: true }]);

  broker.dropClients();
  await eventually(() => announced.length === 2);
  await until(fan, (s) => s.online && s.speed === 2);
  assert.deepEqual(broker.published.filter((m) => m.topic === TOPIC.set), []);
});

test('Home Assistant is told not to retain commands and not to queue them', () => {
  assert.equal(discovery.retain, false);
  assert.equal(discovery.qos, 0);
});
