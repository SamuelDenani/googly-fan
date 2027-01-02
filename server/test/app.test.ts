import assert from 'node:assert/strict';
import { once } from 'node:events';
import { request } from 'node:http';
import type { AddressInfo } from 'node:net';
import { after, before, test } from 'node:test';
import { Client } from '@modelcontextprotocol/sdk/client/index.js';
import { StreamableHTTPClientTransport } from '@modelcontextprotocol/sdk/client/streamableHttp.js';
import WebSocket from 'ws';
import { SimBoard } from '../sim/board.ts';
import { createApp } from '../src/app.ts';
import { Fan } from '../src/core.ts';
import { hostAllowed, originAllowed } from '../src/guard.ts';
import { startBroker, until } from './helpers.ts';

let broker: Awaited<ReturnType<typeof startBroker>>;
let fan: Fan;
let app: ReturnType<typeof createApp>;
let sim: SimBoard;
let port: number;
let base: string;

before(async () => {
  broker = await startBroker();
  fan = new Fan({ url: broker.url, timeoutMs: 600 });
  app = createApp({ fan, allowedHosts: ['homelab'] });
  app.server.listen(0, '127.0.0.1');
  await once(app.server, 'listening');
  port = (app.server.address() as AddressInfo).port;
  base = `127.0.0.1:${port}`;
  sim = new SimBoard({ url: broker.url, deadTimeMs: 50 });
  await until(fan, (s) => s.online && s.speed === 0);
});

after(async () => {
  await sim.stop();
  await app.close();
  await fan.close();
  await broker.close();
});

/** fetch() does not allow overriding Host, so use http.request. */
function call(path: string, headers: Record<string, string> = {}, method = 'GET', body?: string) {
  return new Promise<{ status: number; headers: Record<string, unknown>; body: string }>((resolve, reject) => {
    const req = request({ port, host: '127.0.0.1', path, method, headers }, (res) => {
      let text = '';
      res.on('data', (chunk) => (text += chunk));
      res.on('end', () => resolve({ status: res.statusCode!, headers: res.headers, body: text }));
    });
    req.on('error', reject);
    req.end(body);
  });
}

const initialize = JSON.stringify({
  jsonrpc: '2.0',
  id: 1,
  method: 'initialize',
  params: { protocolVersion: '2025-06-18', capabilities: {}, clientInfo: { name: 't', version: '1' } },
});
const mcpHeaders = { 'content-type': 'application/json', accept: 'application/json, text/event-stream' };

test('host allow list', () => {
  for (const ok of ['192.168.1.5:8790', '100.64.0.1', '[fd7a::1]:8790', 'localhost:1', 'fan.local', 'box.tail1.ts.net']) {
    assert.ok(hostAllowed(ok), ok);
  }
  for (const bad of [undefined, '', 'evil.example', 'fan.local.evil.example', 'x@localhost', 'localhost.evil.com', 'homelab']) {
    assert.ok(!hostAllowed(bad), String(bad));
  }
  assert.ok(hostAllowed('HomeLab:8790', ['homelab']));
});

test('origin must match host', () => {
  assert.ok(originAllowed(undefined, 'a.local'));
  assert.ok(originAllowed('https://box.tail1.ts.net', 'box.tail1.ts.net'));
  assert.ok(originAllowed('http://192.168.1.5:8790', '192.168.1.5:8790'));
  for (const bad of ['null', 'http://evil.example', 'http://192.168.1.5:9999']) {
    assert.ok(!originAllowed(bad, '192.168.1.5:8790'), bad);
  }
});

test('serves the PWA with security headers; nothing outside public/', async () => {
  const page = await call('/');
  assert.equal(page.status, 200);
  assert.match(page.body, /googly fan/);
  assert.equal(page.headers['x-frame-options'], 'DENY');
  for (const path of ['/app.js', '/app.css', '/sw.js', '/manifest.webmanifest', '/icon-192.png', '/icon-maskable-512.png']) {
    assert.equal((await call(path)).status, 200, path);
  }
  for (const path of ['/../package.json', '/%2e%2e/package.json', '/nope']) {
    assert.equal((await call(path)).status, 404, path);
  }
});

test('manifest icons exist and have the declared size', async () => {
  const manifest = JSON.parse((await call('/manifest.webmanifest')).body);
  assert.ok(manifest.icons.some((i: { purpose?: string }) => i.purpose === 'maskable'));
  const { readFile } = await import('node:fs/promises');
  for (const icon of manifest.icons) {
    const png = await readFile(new URL(`../public${icon.src}`, import.meta.url));
    assert.equal(`${png.readUInt32BE(16)}x${png.readUInt32BE(20)}`, icon.sizes, icon.src);
  }
});

test('DNS rebinding and cross-site requests are refused', async () => {
  assert.equal((await call('/', { host: 'evil.example' })).status, 421);
  assert.equal((await call('/mcp', { ...mcpHeaders, host: 'evil.example' }, 'POST', initialize)).status, 421);
  const crossSite = await call('/mcp', { ...mcpHeaders, origin: 'http://evil.example' }, 'POST', initialize);
  assert.equal(crossSite.status, 403);
  const sameSite = await call('/mcp', { ...mcpHeaders, origin: `http://${base}` }, 'POST', initialize);
  assert.equal(sameSite.status, 200);
  assert.equal((await call('/mcp')).status, 405);
  assert.equal((await call('/mcp', mcpHeaders, 'POST', 'not json')).status, 400);
  assert.equal((await call('/mcp', mcpHeaders, 'POST', `"${'a'.repeat(70_000)}"`)).status, 413);
});

async function rejected(headers: Record<string, string>) {
  const ws = new WebSocket(`ws://${base}/ws`, { headers });
  const [error] = await once(ws, 'error');
  assert.match((error as Error).message, /403/);
}

test('WebSocket upgrade checks origin and host', async () => {
  await rejected({ origin: 'http://evil.example' });
  await rejected({ host: 'evil.example' });
});

function open() {
  const ws = new WebSocket(`ws://${base}/ws`, { headers: { origin: `http://${base}` } });
  const messages: Record<string, unknown>[] = [];
  ws.on('message', (data) => messages.push(JSON.parse(data.toString())));
  const next = async (match: (m: Record<string, unknown>) => boolean) => {
    for (let i = 0; i < 300; i++) {
      const found = messages.find(match);
      if (found) return found;
      await new Promise((resolve) => setTimeout(resolve, 10));
    }
    throw new Error(`no matching message in ${JSON.stringify(messages)}`);
  };
  return { ws, messages, next };
}

test('WebSocket: snapshot, pending, confirmed state, and input validation', async () => {
  const { ws, messages, next } = open();
  await next((m) => m.type === 'state' && m.online === true);
  for (const bad of ['nope', 'null', '{"type":"set","speed":3}', '{"type":"set","speed":"1"}', '{"speed":1}']) {
    messages.length = 0;
    ws.send(bad);
    await next((m) => m.type === 'error');
  }
  ws.send('{"type":"set","speed":1}');
  await next((m) => m.type === 'state' && m.pending === 1 && m.speed === 0);
  await next((m) => m.type === 'result' && m.ok === true && m.speed === 1);
  await next((m) => m.type === 'state' && m.speed === 1 && m.pending === null);
  sim.press(); // the physical button reaches the page without it asking
  await next((m) => m.type === 'state' && m.speed === 2);
  ws.close();
});

test('WebSocket: the servo arm moves and is calibrated, and nonsense is refused', async () => {
  const { ws, messages, next } = open();
  await next((m) => m.type === 'state' && m.arm === 'center');
  const calibration = { center: 2, up: 20, down: 10, reverse: false, hold: false };
  for (const bad of [
    { type: 'arm', arm: 'left' },
    { type: 'arm', arm: 1 },
    { type: 'calibrate' },
    { type: 'calibrate', calibration: { ...calibration, up: 61 } },
    { type: 'calibrate', calibration: { ...calibration, center: 0.5 } },
    { type: 'calibrate', calibration: { ...calibration, hold: 1 } },
  ]) {
    messages.length = 0;
    ws.send(JSON.stringify(bad));
    await next((m) => m.type === 'error');
  }
  ws.send(JSON.stringify({ type: 'calibrate', calibration }));
  await next((m) => m.type === 'result' && m.ok === true && m.calibration === true);
  assert.deepEqual([sim.calibration, sim.pulse], [calibration, 0]);
  const { speed } = sim;
  ws.send(JSON.stringify({ type: 'arm', arm: 'up' }));
  await next((m) => m.type === 'state' && m.armPending === 'up');
  await next((m) => m.type === 'result' && m.ok === true && m.arm === 'up');
  await next((m) => m.type === 'state' && m.arm === 'up' && m.armPending === null);
  assert.equal(sim.speed, speed);
  ws.close();
});

test('MCP tools: read, set with confirmation, and errors', async () => {
  const client = new Client({ name: 'test', version: '1' });
  await client.connect(new StreamableHTTPClientTransport(new URL(`http://${base}/mcp`)));
  const { tools } = await client.listTools();
  assert.deepEqual(tools.map((t) => t.name).sort(), ['get_fan_state', 'set_fan_speed']);

  const set = await client.callTool({ name: 'set_fan_speed', arguments: { speed: 1 } });
  assert.deepEqual(set.structuredContent, { online: true, speed: 1, pending: null });
  const got = await client.callTool({ name: 'get_fan_state', arguments: {} });
  assert.deepEqual(got.structuredContent, { online: true, speed: 1, pending: null });

  for (const args of [{ speed: 3 }, { speed: 1.5 }, { speed: '1' }, {}]) {
    const bad = await client.callTool({ name: 'set_fan_speed', arguments: args });
    assert.equal(bad.isError, true, JSON.stringify(args));
  }

  await sim.stop();
  await until(fan, (s) => !s.online);
  const offline = await client.callTool({ name: 'set_fan_speed', arguments: { speed: 2 } });
  assert.equal(offline.isError, true);
  assert.match(JSON.stringify(offline.content), /offline/);
  sim = new SimBoard({ url: broker.url, deadTimeMs: 5000 }); // slower than the 600 ms timeout
  await until(fan, (s) => s.online);
  const slow = await client.callTool({ name: 'set_fan_speed', arguments: { speed: 2 } });
  assert.equal(slow.isError, true);
  assert.match(JSON.stringify(slow.content), /did not confirm/);
  await client.close();
});

const TOKEN = 'k'.repeat(32);

async function listen(server: import('node:http').Server) {
  server.listen(0, '127.0.0.1');
  await once(server, 'listening');
  return `http://127.0.0.1:${(server.address() as AddressInfo).port}`;
}

const post = (url: string, authorization?: string) =>
  fetch(url, { method: 'POST', headers: { ...mcpHeaders, ...(authorization && { authorization }) }, body: initialize });

test('public listener: only /mcp, only with the token', async () => {
  const secured = createApp({ fan, mcpToken: TOKEN });
  const lan = await listen(secured.server);
  const internet = await listen(secured.publicServer!);
  try {
    for (const url of [`${internet}/mcp`, `${lan}/mcp`]) {
      for (const wrong of [undefined, 'Bearer nope', `Bearer ${TOKEN}x`, TOKEN]) {
        assert.equal((await post(url, wrong)).status, 401, `${url} ${wrong}`);
      }
    }
    for (const path of ['/', '/index.html', '/app.js', '/healthz', '/ws', '/mcp/', `/mcp/${TOKEN}`, '/.well-known/oauth-authorization-server']) {
      for (const method of ['GET', 'POST']) {
        const res = await fetch(internet + path, { method, headers: { authorization: `Bearer ${TOKEN}` } });
        assert.equal(res.status, 404, `${method} ${path}`);
      }
    }
    const socket = new WebSocket(`${internet.replace('http', 'ws')}/ws`);
    await once(socket, 'error');

    // The token holder gets the tools, whatever Host the tunnel forwards.
    const client = new Client({ name: 'remote', version: '1' });
    await client.connect(
      new StreamableHTTPClientTransport(new URL(`${internet}/mcp`), {
        requestInit: { headers: { authorization: `Bearer ${TOKEN}` } },
      }),
    );
    const { tools } = await client.listTools();
    assert.deepEqual(tools.map((t) => t.name).sort(), ['get_fan_state', 'set_fan_speed']);
    await client.close();
    assert.equal((await fetch(`${lan}/`)).status, 200, 'the panel stays open on the LAN');
  } finally {
    await secured.close();
  }
});

test('no token, or a short one: nothing to publish', () => {
  for (const mcpToken of [undefined, '', 'k'.repeat(31)]) {
    const unpublished = createApp({ fan, mcpToken });
    assert.equal(unpublished.publicServer, undefined);
    void unpublished.close();
  }
});
