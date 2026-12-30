// Temporary: the simulated fan against the real bench code of Electrowright.
import { PREBUILT_FIRMWARE, folderStore } from '../vendor/electrowright/src/server/firmware-store.js';
import { Mirror } from '../vendor/electrowright/src/server/mirror.js';
import { Engine, boundBoards, emptyWorkspace } from '../vendor/electrowright/src/core/index.js';
import { SimBoard } from '../server/sim/board.ts';
import { eventually, sleep, startBroker } from '../server/test/helpers.ts';

const broker = await startBroker();
const mirror = new Mirror({ url: broker.url });
const engine = new Engine(emptyWorkspace());
await engine.call('add_part', { kind: 'nodemcu-v3' }, 'human');
await engine.call('bind_device', { part: 'board1', device: 'fan' }, 'human');
mirror.watch(['fan']);
const sim = new SimBoard({ url: broker.url });
const seen = () => boundBoards(engine.workspace, mirror.state())[0]!;
await eventually(() => seen().pins.length === 4 && seen().pins.every((p) => p.value !== undefined));
console.log('BENCH', JSON.stringify(seen()));
const delays: number[] = [];
for (let i = 0; i < 12; i++) {
  sim.press();
  const at: { moved?: number; shown?: number } = {};
  const from = sim.speed;
  while (sim.speed === from) await sleep(0);
  while (sim.speed === 0 && i % 3 !== 2) await sleep(0);
  at.moved = performance.now();
  const want = { D1: sim.speed === 1 ? 0 : 1, D2: sim.speed === 2 ? 0 : 1 } as Record<string, number>;
  while (!seen().pins.every((p) => want[p.pin] === undefined || p.value === want[p.pin])) await sleep(0);
  delays.push(performance.now() - at.moved);
  await sleep(700);
}
console.log('BENCH relay to bench, ms:', delays.map((d) => d.toFixed(1)).join(' '));
const last = seen();
console.log('BENCH end', JSON.stringify({ gap: last.gap, stale: last.stale, online: last.online, events: last.events.map((e) => e.text) }));
await sim.stop();
await sleep(300);
console.log('BENCH after a power cut', JSON.stringify({ online: seen().online, stale: seen().stale }));

// The same fan.wasm in the Simulado mode, wired as the real one: a two relay module, the button and the switch.
engine.host = { firmware: folderStore([PREBUILT_FIRMWARE, new URL('../server/sim', import.meta.url).pathname]) } as typeof engine.host;
const call = async (tool: string, input: unknown = {}) => (await engine.call(tool, input, 'agent')).data as any;
for (const kind of ['relay-2ch', 'push-button', 'slide-switch']) await call('add_part', { kind });
console.log('BENCH parts', Object.keys(engine.workspace.parts).join(' '));
for (const [from, to] of [['board1.D1', 'relay1.IN1'], ['board1.D2', 'relay1.IN2'], ['board1.3V_1', 'relay1.VCC'], ['board1.G_1', 'relay1.GND'], ['board1.D3', 'btn1.1a'], ['btn1.2a', 'board1.G_2']]) await call('connect', { from, to });
await call('start_sim', { firmware: 'fan' });
const show = (s: any) => JSON.stringify({ now: s.now, pins: s.pins.map((p: any) => `${p.pin}=${p.value}`).join(' '), out: s.outputs, notes: s.notes });
for (let i = 0; i < 3; i++) {
  await call('set_input', { target: 'btn1', value: 1 });
  await call('set_input', { target: 'btn1', value: 0 });
  console.log('BENCH sim press', i + 1, show(await call('step_sim', { ms: 700 })));
}
await mirror.close();
await broker.close();
process.exit(0);
