import { once } from 'node:events';
import { createServer, type AddressInfo, type Server, type Socket } from 'node:net';
import { Aedes } from 'aedes';
import mqtt from 'mqtt';
import type { Fan, FanSnapshot } from '../src/core.ts';

export async function startBroker() {
  const broker = await Aedes.createBroker();
  const sockets = new Set<Socket>();
  const server: Server = createServer((socket) => {
    sockets.add(socket);
    broker.handle(socket);
  });
  server.listen(0, '127.0.0.1');
  await once(server, 'listening');
  const url = `mqtt://127.0.0.1:${(server.address() as AddressInfo).port}`;
  const published: { topic: string; payload: string; retain: boolean }[] = [];
  broker.on('publish', (packet) => {
    if (packet.topic.startsWith('home/')) {
      published.push({ topic: packet.topic, payload: packet.payload.toString(), retain: packet.retain });
    }
  });
  return {
    url,
    published,
    aedes: broker,
    dropClients: () => sockets.forEach((socket) => socket.destroy()),
    async close() {
      for (const socket of sockets) socket.destroy();
      await new Promise<void>((resolve) => broker.close(() => resolve()));
      server.close();
    },
  };
}

export async function rawClient(url: string) {
  const client = await mqtt.connectAsync(url);
  return client;
}

/** Waits for the first snapshot (current or future) that satisfies the predicate. */
export function until(fan: Fan, predicate: (s: FanSnapshot) => boolean, ms = 5000): Promise<FanSnapshot> {
  return new Promise((resolve, reject) => {
    if (predicate(fan.snapshot())) return resolve(fan.snapshot());
    const timer = setTimeout(() => {
      stop();
      reject(new Error(`timed out; last: ${JSON.stringify(fan.snapshot())}`));
    }, ms);
    const stop = fan.subscribe((snapshot) => {
      if (!predicate(snapshot)) return;
      clearTimeout(timer);
      stop();
      resolve(snapshot);
    });
  });
}

export async function eventually(predicate: () => boolean, ms = 3000) {
  const end = Date.now() + ms;
  while (!predicate()) {
    if (Date.now() > end) throw new Error('condition never became true');
    await new Promise((resolve) => setTimeout(resolve, 10));
  }
}

export const sleep = (ms: number) => new Promise((resolve) => setTimeout(resolve, ms));
