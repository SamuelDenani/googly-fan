// The whole flow against the real compose stack: UI and MCP -> broker -> simulated board -> state.
// Uses its own compose project, free loopback ports and throwaway passwords; removes all of it.
import assert from 'node:assert/strict';
import { execFile, spawnSync } from 'node:child_process';
import { randomBytes } from 'node:crypto';
import { once } from 'node:events';
import { request } from 'node:http';
import { createServer, type AddressInfo } from 'node:net';
import { join } from 'node:path';
import { promisify } from 'node:util';
import { Client } from '@modelcontextprotocol/sdk/client/index.js';
import { StreamableHTTPClientTransport } from '@modelcontextprotocol/sdk/client/streamableHttp.js';
import mqtt from 'mqtt';
import WebSocket from 'ws';
import { SimBoard } from '../sim/board.ts';
import { TOPIC } from '../src/contract.ts';
import { DISCOVERY_TOPIC, discovery } from '../src/home-assistant.ts';

const run = promisify(execFile);
const sleep = (ms: number) => new Promise((resolve) => setTimeout(resolve, ms));
const step = (name: string) => console.log(`e2e: ${name}`);

async function freePort(): Promise<number> {
  const server = createServer().listen(0, '127.0.0.1');
  await once(server, 'listening');
  const { port } = server.address() as AddressInfo;
  server.close();
  return port;
}

const webPort = await freePort();
const mqttPort = await freePort();
const secret = () => randomBytes(16).toString('hex');
const passwords = { server: secret(), fan: secret(), homeAssistant: secret(), electrowright: secret(), greenhouse: secret() };
const mcpToken = randomBytes(24).toString('hex');
const env = {
  ...process.env,
  MQTT_PASSWORD_SERVER: passwords.server,
  MQTT_PASSWORD_FAN: passwords.fan,
  MQTT_PASSWORD_HOME_ASSISTANT: '',
  MQTT_PASSWORD_ELECTROWRIGHT: '',
  MQTT_PASSWORD_GREENHOUSE_CORE: '',
  WEB_PORT: String(webPort),
  MQTT_PORT: String(mqttPort),
  WEB_BIND: '127.0.0.1',
  MQTT_BIND: '127.0.0.1',
  ALLOWED_HOSTS: '',
  FAN_MCP_TOKEN: mcpToken,
  COMPOSE_PROFILES: '',
};
const project = `googly-fan-e2e-${process.pid}`;
// --env-file /dev/null: the deploy/.env of a machine that hosts the stack must not leak into the test.
const composeArgs = ['compose', '--env-file', '/dev/null', '-p', project, '-f', join(import.meta.dirname, '../../deploy/compose.yaml')];
const downArgs = [...composeArgs, 'down', '-v', '--remove-orphans', '--rmi', 'local'];
const compose = (...args: string[]) => run('docker', [...composeArgs, ...args], { env, maxBuffer: 1 << 24 });
for (const signal of ['SIGINT', 'SIGTERM'] as const) {
  process.on(signal, () => {
    spawnSync('docker', downArgs, { env, stdio: 'inherit' });
    process.exit(1);
  });
}

const web = `127.0.0.1:${webPort}`;
const broker = `mqtt://127.0.0.1:${mqttPort}`;

type Message = Record<string, unknown>;
const inbox: Message[] = [];
async function next(match: (m: Message) => boolean, ms = 20_000): Promise<Message> {
  const end = Date.now() + ms;
  while (Date.now() < end) {
    const index = inbox.findIndex(match);
    if (index >= 0) return inbox.splice(0, index + 1).at(-1)!;
    await sleep(20);
  }
  throw new Error(`no matching message; got ${JSON.stringify(inbox.slice(-5))}`);
}
const state = (fields: Message) => (m: Message) =>
  m.type === 'state' && Object.entries(fields).every(([key, value]) => m[key] === value);

const connect = (username?: string, password?: string) =>
  mqtt.connectAsync(broker, { username, password, reconnectPeriod: 0 }, false);

let sim: SimBoard | undefined;
let ws: WebSocket | undefined;
const mcp = new Client({ name: 'e2e', version: '1' });

try {
  step(`compose up (${project}, web ${webPort}, mqtt ${mqttPort})`);
  await compose('up', '-d', '--build', '--wait');

  step('Home Assistant, Electrowright and the greenhouse are optional: no password, no user');
  await assert.rejects(connect('greenhouse-core', ''), /Not authorized/i);
  await assert.rejects(connect('greenhouse-core', passwords.greenhouse), /Not authorized/i);
  await assert.rejects(connect('electrowright', ''), /Not authorized/i);
  await assert.rejects(connect('electrowright', passwords.electrowright), /Not authorized/i);
  await assert.rejects(connect('home-assistant', ''), /Not authorized/i);
  await assert.rejects(connect('home-assistant', passwords.homeAssistant), /Not authorized/i);
  env.MQTT_PASSWORD_HOME_ASSISTANT = passwords.homeAssistant;
  env.MQTT_PASSWORD_ELECTROWRIGHT = passwords.electrowright;
  env.MQTT_PASSWORD_GREENHOUSE_CORE = passwords.greenhouse;
  await compose('up', '-d', '--wait');

  sim = new SimBoard({ url: broker, username: 'fan', password: passwords.fan });
  ws = new WebSocket(`ws://${web}/ws`, { headers: { origin: `http://${web}` } });
  ws.on('message', (data) => inbox.push(JSON.parse(data.toString())));
  await once(ws, 'open');
  await next(state({ online: true, speed: 0 }));

  step('UI path: WebSocket -> broker -> board -> state');
  ws.send(JSON.stringify({ type: 'set', speed: 2 }));
  await next(state({ pending: 2, speed: 0 }));
  await next(state({ pending: null, speed: 2 }));
  await next((m) => m.type === 'result' && m.ok === true);
  assert.equal(sim.speed, 2);

  step('servo arm: calibration and a move, through the ACL');
  ws.send(JSON.stringify({ type: 'calibrate', calibration: { center: 0, up: 20, down: 20, reverse: false, hold: false } }));
  await next((m) => m.type === 'result' && m.ok === true && m.calibration === true);
  ws.send(JSON.stringify({ type: 'arm', arm: 'down' }));
  await next((m) => m.type === 'result' && m.ok === true && m.arm === 'down');
  assert.deepEqual([sim.arm, sim.speed], ['down', 2]);

  step('MCP path: tool -> broker -> board -> state');
  assert.equal((await fetch(`http://${web}/mcp`, { method: 'POST' })).status, 401);
  const headers = { authorization: `Bearer ${mcpToken}` };
  await mcp.connect(new StreamableHTTPClientTransport(new URL(`http://${web}/mcp`), { requestInit: { headers } }));
  const set = await mcp.callTool({ name: 'set_fan_speed', arguments: { speed: 1 } });
  assert.deepEqual(set.structuredContent, { online: true, speed: 1, pending: null });
  assert.equal(sim.speed, 1);
  const got = await mcp.callTool({ name: 'get_fan_state', arguments: {} });
  assert.deepEqual(got.structuredContent, set.structuredContent);
  await next(state({ speed: 1, pending: null }));

  step('tunnel port: not published, 401 on /mcp, 404 elsewhere');
  const probe = "Promise.all(['/mcp', '/', '/healthz'].map((p) => fetch('http://127.0.0.1:8791' + p, { method: p === '/mcp' ? 'POST' : 'GET' }).then((r) => r.status))).then((s) => console.log(s.join()))";
  assert.equal((await compose('exec', '-T', 'app', 'node', '-e', probe)).stdout.trim(), '401,404,404');
  await assert.rejects(compose('port', 'app', '8791').then(({ stdout }) => assert.match(stdout, /:[1-9]/)));

  step('physical button reaches the page');
  sim.press();
  await next(state({ speed: 2 }));

  step('Host and Origin are refused from outside');
  const status = await new Promise<number>((resolve, reject) => {
    request(`http://${web}/`, { headers: { host: 'evil.example' } }, (res) => {
      res.resume();
      resolve(res.statusCode!);
    }).on('error', reject).end();
  });
  assert.equal(status, 421);
  const foreign = new WebSocket(`ws://${web}/ws`, { headers: { origin: 'http://evil.example' } });
  const [refusal] = await once(foreign, 'error');
  assert.match(String(refusal), /403/);

  step('broker: no anonymous, no wrong password, ACL per contract');
  await assert.rejects(connect(), /Not authorized/i);
  await assert.rejects(connect('server', 'wrong'), /Not authorized/i);
  await assert.rejects(connect('fan', passwords.server), /Not authorized/i);
  const asFan = await connect('fan', passwords.fan);
  const asServer = await connect('server', passwords.server);
  const seen = { fan: [] as string[], server: [] as string[] };
  asFan.on('message', (topic, payload) => seen.fan.push(`${topic}=${payload}`));
  asServer.on('message', (topic, payload) => seen.server.push(`${topic}=${payload}`));
  await asFan.subscribeAsync('#', { qos: 1 });
  await asServer.subscribeAsync('#', { qos: 1 });
  await sleep(300);
  seen.fan.length = seen.server.length = 0;
  await asFan.publishAsync(TOPIC.set, '0', { qos: 1 });
  await asServer.publishAsync(TOPIC.state, '0', { qos: 1 });
  await asServer.publishAsync(TOPIC.availability, 'offline', { qos: 1 });
  await asServer.publishAsync(TOPIC.armState, 'up', { qos: 1 });
  await asFan.publishAsync(TOPIC.armSet, 'up', { qos: 1 });
  await asServer.publishAsync('home/other', 'x', { qos: 1 });
  await sleep(1000);
  assert.deepEqual(seen, { fan: [], server: [] }, 'a denied publish was delivered');
  assert.equal(sim.speed, 2, 'the fan user must not be able to command the fan');
  // Positive control: the same observers do receive what is allowed.
  await asServer.publishAsync(TOPIC.set, '0', { qos: 1 });
  await sleep(1200);
  assert.deepEqual(seen.fan, [`${TOPIC.set}=0`]);
  assert.deepEqual(seen.server, [`${TOPIC.state}=0`]);
  await asFan.endAsync();
  await asServer.endAsync();

  step('Home Assistant user: finds the fan, commands it, and can do nothing else');
  const asHome = await connect('home-assistant', passwords.homeAssistant);
  const home: string[] = [];
  asHome.on('message', (topic, payload) => home.push(`${topic}=${payload}`));
  await asHome.subscribeAsync(['homeassistant/#', 'home/#'], { qos: 0 });
  await sleep(500);
  assert.deepEqual(home.sort(), [
    `${TOPIC.availability}=online`,
    `${TOPIC.state}=0`,
    `${DISCOVERY_TOPIC}=${JSON.stringify(discovery)}`,
  ]);
  for (const topic of [TOPIC.state, TOPIC.armSet, TOPIC.availability, DISCOVERY_TOPIC, 'home/other']) {
    await asHome.publishAsync(topic, '1', { qos: 1, retain: true });
  }
  await sleep(500);
  assert.equal(home.length, 3, 'a denied publish was delivered');
  await asHome.publishAsync(TOPIC.set, '1', { qos: 0 });
  await next(state({ speed: 1 }));
  assert.equal(sim.speed, 1);
  await asHome.publishAsync(TOPIC.set, '0', { qos: 0 });
  await next(state({ speed: 0 }));

  step('Electrowright user: hears the board, may only say that it is watching');
  const asBench = await connect('electrowright', passwords.electrowright);
  const bench: { topic: string; body: string; at: number }[] = [];
  asBench.on('message', (topic, payload) => bench.push({ topic, body: payload.toString(), at: performance.now() }));
  await asBench.subscribeAsync(['ew/#', 'home/#'], { qos: 1 });
  await sleep(300);
  // The rest is not retained, or is not for this user.
  assert.deepEqual(bench.map((m) => m.topic).sort(), ['ew/fan/hello', TOPIC.availability]);
  await asBench.publishAsync('ew/fan/watch', '{"lease_s":30}', { qos: 0 });
  await sleep(300);
  assert.equal(bench.at(-1)!.topic, 'ew/fan/live');
  bench.length = 0;
  for (const topic of [TOPIC.set, TOPIC.state, TOPIC.availability, DISCOVERY_TOPIC, 'ew/fan/hello', 'ew/fan/event', 'ew/other/watch']) {
    await asBench.publishAsync(topic, '1', { qos: 1, retain: true });
  }
  await sleep(700);
  assert.deepEqual([bench, sim.speed], [[], 0], 'a denied publish was delivered');

  step('greenhouse user: owns greenhouse/, and neither sees nor moves the fan');
  const asGreenhouse = await connect('greenhouse-core', passwords.greenhouse);
  const plants: string[] = [];
  asGreenhouse.on('message', (topic, payload) => plants.push(`${topic}=${payload}`));
  await asGreenhouse.subscribeAsync('#', { qos: 1 });
  await sleep(300);
  // Retained at this moment: the fan's state and availability, its announcement and the mirror's hello.
  assert.deepEqual(plants, []);
  for (const topic of [TOPIC.set, TOPIC.state, TOPIC.availability, DISCOVERY_TOPIC, 'home/other', 'ew/fan/hello', 'ew/fan/event', 'ew/fan/watch']) {
    await asGreenhouse.publishAsync(topic, '1', { qos: 1, retain: true });
  }
  await sleep(700);
  assert.deepEqual([plants, bench, sim.speed], [[], [], 0], 'a denied publish was delivered');
  const fresh = await connect('home-assistant', passwords.homeAssistant);
  const retained: string[] = [];
  fresh.on('message', (topic, payload) => retained.push(`${topic}=${payload}`));
  await fresh.subscribeAsync(['homeassistant/#', 'home/#'], { qos: 0 });
  await sleep(300);
  assert.deepEqual(retained.sort(), home.slice(0, 3).sort(), 'a denied publish replaced a retained message');
  await fresh.endAsync();
  // The pattern lines count for every user: each gets its own name under greenhouse/, and no other.
  const others = { fan: passwords.fan, server: passwords.server, 'home-assistant': passwords.homeAssistant, electrowright: passwords.electrowright };
  const heard: string[] = [];
  for (const [name, password] of Object.entries(others)) {
    const user = await connect(name, password);
    user.on('message', (topic) => heard.push(`${name} ${topic}`));
    await user.subscribeAsync('greenhouse/#', { qos: 1 });
    await user.publishAsync(`greenhouse/${name}/telemetry`, 'x', { qos: 1 });
    await user.publishAsync(`greenhouse/${name}/cmd`, 'x', { qos: 1 });
    await user.publishAsync('greenhouse/bench-1/telemetry', 'x', { qos: 1 });
    await asGreenhouse.publishAsync('greenhouse/bench-1/cmd', 'x', { qos: 1 });
    await asGreenhouse.publishAsync(`greenhouse/${name}/cmd`, 'core', { qos: 1 });
    await sleep(300);
    await user.endAsync();
    assert.deepEqual(plants.splice(0), [`greenhouse/${name}/telemetry=x`, 'greenhouse/bench-1/cmd=x', `greenhouse/${name}/cmd=core`]);
    assert.deepEqual(heard.splice(0), [`${name} greenhouse/${name}/cmd`]);
  }
  await asGreenhouse.endAsync();

  step('a relay reaches the mirror');
  const delays: number[] = [];
  for (const speed of ['1', '2', '1', '2', '1', '0']) {
    const pin = speed === '2' ? 'D2' : 'D1';
    const wanted = speed === '0' ? 1 : 0;
    await asHome.publishAsync(TOPIC.set, speed, { qos: 0 });
    while (sim.speed !== Number(speed)) await sleep(1);
    const moved = performance.now();
    const seen = () => bench.find(({ topic, body }) => {
      const event = topic === 'ew/fan/event' ? JSON.parse(body) : {};
      return event.pin === pin && event.value === wanted;
    });
    while (!seen()) {
      assert.ok(performance.now() - moved < 2000, `${pin} never arrived`);
      await sleep(1);
    }
    delays.push(Math.max(0, seen()!.at - moved));
    bench.length = 0;
  }
  console.log(`e2e: relay to mirror, in this machine: ${Math.max(...delays).toFixed(1)} ms at most`);
  assert.ok(Math.max(...delays) < 300);
  await asBench.endAsync();
  await asHome.endAsync();

  step('password file lives in tmpfs');
  const mounts = await compose('exec', '-T', 'mosquitto', 'sh', '-c', 'grep " /run/mosquitto " /proc/mounts');
  assert.match(mounts.stdout, /^tmpfs /);

  step('broker restart: nothing stale is shown, then everything comes back');
  inbox.length = 0;
  await compose('restart', 'mosquitto');
  await next(state({ brokerUp: false, online: false, speed: null }));
  await next(state({ brokerUp: true, online: true, speed: 0 }), 40_000);
  const afterRestart = await connect('home-assistant', passwords.homeAssistant);
  const announced = once(afterRestart, 'message', { signal: AbortSignal.timeout(5000) });
  await afterRestart.subscribeAsync(DISCOVERY_TOPIC);
  assert.equal((await announced)[0], DISCOVERY_TOPIC, 'the fan was not announced again');
  await afterRestart.endAsync();

  step('board loses power: last will, commands refused');
  await sim.stop();
  sim = undefined;
  await next(state({ online: false, speed: null }));
  const offline = await mcp.callTool({ name: 'set_fan_speed', arguments: { speed: 1 } });
  assert.equal(offline.isError, true);
  ws.send(JSON.stringify({ type: 'set', speed: 1 }));
  await next((m) => m.type === 'result' && m.ok === false && m.reason === 'offline');

  console.log('e2e: PASS');
} catch (error) {
  console.error(error);
  console.error((await compose('logs', '--tail', '50').catch(() => ({ stdout: '' }))).stdout);
  process.exitCode = 1;
} finally {
  step('tearing down');
  ws?.terminate();
  await mcp.close().catch(() => {});
  await sim?.stop();
  await run('docker', downArgs, { env }).catch((error) => {
    console.error('teardown failed:', error.message);
    process.exitCode = 1;
  });
}
