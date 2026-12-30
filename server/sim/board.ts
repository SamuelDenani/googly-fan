// A simulated board. What the fan does is not written here: it is lib/fan, compiled to fan.wasm. This is
// the shell around it, like src/main.cpp on the real one: pins, flash and the topics of docs/mqtt-contract.md.
import { readFileSync } from 'node:fs';
import mqtt, { type MqttClient } from 'mqtt';
import { type Speed, TOPIC, parseSpeed } from '../src/contract.ts';
import { type Effect, Firmware, type Saved } from '../../vendor/electrowright/src/core/firmware.ts';

export interface SimOptions {
  url: string;
  username?: string;
  password?: string;
  /** How long the 500 ms of the real board last: its whole clock runs faster or slower to match. */
  deadTimeMs?: number;
  reconnectMs?: number;
  log?: (line: string) => void;
  /** The speed it was left at before losing power. */
  savedSpeed?: Speed;
  /** Everything the real board would find in flash: the `flash` of another SimBoard. Wins over savedSpeed. */
  flash?: Saved;
}

const WATCH = 'ew/fan/watch';
const BUTTON = 'D3';
const SWITCH = 'D5';
/** Active LOW, and the button and the switch pull to GND. */
const LOW = 0;
const HIGH = 1;
const DEAD_TIME_MS = 500;
const STABLE_MS = 60_000;
/** Of the board's clock: the loop, and how long a finger stays on the button. */
const LOOP_MS = 5;
const PRESS_MS = 100;

const module = new WebAssembly.Module(readFileSync(new URL('fan.wasm', import.meta.url)));

/** The flash of a board that was told this speed and then ran long enough to be stable. */
function flashAt(speed: Speed): Saved | undefined {
  const board = new Firmware(module);
  board.boot(undefined, 0);
  board.command('speed', String(speed), 1);
  return [...board.tick(1), ...board.tick(STABLE_MS)].findLast((effect) => effect.type === 'save')?.saved;
}

export class SimBoard {
  /** What a power cut leaves behind: pass it to the next SimBoard. */
  flash: Saved | undefined;
  #fan = new Firmware(module);
  #started = performance.now();
  #now = 0;
  #rate: number;
  #loop: NodeJS.Timeout;
  /** Levels that a hand will put on the input pins, in order. */
  #hand: { at: number; pin: string; level: number }[] = [];
  #client: MqttClient;
  #inSession = false;
  #joining = false;
  #stateDirty = false;
  #log: (line: string) => void;

  constructor({ url, username, password, deadTimeMs = DEAD_TIME_MS, reconnectMs = 2000, log = () => {}, savedSpeed = 0, flash }: SimOptions) {
    this.#rate = DEAD_TIME_MS / deadTimeMs;
    this.#log = log;
    this.flash = flash ?? flashAt(savedSpeed);
    this.#carryOut(this.#fan.boot(this.flash, 0));
    for (const pin of [BUTTON, SWITCH]) this.#carryOut(this.#fan.pin(pin, HIGH, 0));
    this.#client = mqtt.connect(url, {
      clientId: 'fan',
      username,
      password,
      clean: true,
      keepalive: 15,
      reconnectPeriod: reconnectMs,
      reconnectOnConnackError: true,
      resubscribe: false,
      will: { topic: TOPIC.availability, payload: Buffer.from('offline'), qos: 1, retain: true },
    });
    this.#client.on('connect', () => (this.#joining = true));
    this.#client.on('close', () => (this.#joining = this.#inSession = false));
    this.#client.on('error', (error) => this.#log(`mqtt: ${error.message}`));
    this.#client.on('message', (topic, payload, packet) => {
      const text = payload.toString();
      if (topic === WATCH) {
        this.#catchUp();
        return this.#carryOut(this.#fan.message(topic, text, packet.retain, this.#now));
      }
      if (topic !== TOPIC.set || packet.retain || parseSpeed(text) === null) return this.#log(`ignored message on ${topic}`);
      this.#catchUp();
      this.#carryOut(this.#fan.command('speed', text, this.#now));
      this.#step(this.#now);
    });
    this.#loop = setInterval(() => this.#catchUp(), LOOP_MS);
  }

  /** What the relays are told to do right now. */
  get speed(): Speed {
    return this.#fan.value('D1') === LOW ? 1 : this.#fan.value('D2') === LOW ? 2 : 0;
  }

  /** Last commanded speed, the one that survives a power cut. */
  get saved(): Speed {
    return this.#fan.call('fan_saved_speed') as Speed;
  }

  /** The physical button: 0 -> 1 -> 2 -> 0. Works with or without a broker. */
  press() {
    const at = Math.max(this.#clock(), (this.#hand.at(-1)?.at ?? 0) + PRESS_MS);
    this.#hand.push({ at, pin: BUTTON, level: LOW }, { at: at + PRESS_MS, pin: BUTTON, level: HIGH });
  }

  /** The latching switch: closing asks for speed 1, opening turns off. */
  turnSwitch(closed: boolean) {
    this.#hand.push({ at: Math.max(this.#clock(), this.#hand.at(-1)?.at ?? 0), pin: SWITCH, level: closed ? LOW : HIGH });
  }

  /** Drops the connection without DISCONNECT, like a power cut: the broker sends the last will. */
  async stop(): Promise<void> {
    clearInterval(this.#loop);
    await this.#client.endAsync(true);
  }

  /** The board's own clock, in milliseconds since it turned on. */
  #clock(): number {
    return Math.floor((performance.now() - this.#started) * this.#rate);
  }

  /** Runs the loop of the board up to this moment, in small steps however late this is called. */
  #catchUp() {
    const until = this.#clock();
    while (this.#now < until) this.#step(Math.min(this.#now + LOOP_MS, until));
  }

  #step(now: number) {
    this.#now = now;
    while (this.#hand[0] && this.#hand[0].at <= now) {
      const { pin, level } = this.#hand.shift()!;
      this.#carryOut(this.#fan.pin(pin, level, now));
    }
    // Told only after "online", so the topics of the contract go out first.
    this.#carryOut(this.#fan.link(this.#inSession, now));
    const before = this.speed;
    this.#carryOut(this.#fan.tick(now));
    if (this.speed !== before) this.#log(this.speed ? `speed ${this.speed}` : 'relays off');
    if (this.#fan.call('fan_take_report')) this.#stateDirty = true;
    this.#tell();
  }

  #carryOut(effects: Effect[]) {
    for (const effect of effects) {
      if (effect.type === 'save') this.flash = effect.saved;
      if (effect.type === 'publish' && this.#client.connected) {
        const { topic, payload, qos, retain } = effect;
        this.#client.publish(topic, payload, { qos: qos === 1 ? 1 : 0, retain });
      }
    }
  }

  /** Order from the contract: a restored speed engages first, then subscribe, publish state, then online. */
  #tell() {
    if (this.#joining && !this.#fan.call('fan_settling')) {
      this.#joining = false;
      this.#client.subscribe({ [TOPIC.set]: { qos: 1 }, [WATCH]: { qos: 0 } }, (error) => {
        if (error) return this.#log(`subscribe failed: ${error.message}`);
        this.#inSession = true;
        this.#publish(TOPIC.state, String(this.speed));
        this.#stateDirty = false;
        this.#publish(TOPIC.availability, 'online');
        this.#log('connected');
      });
    }
    // Never queued while offline: the firmware does not replay old state.
    if (!this.#stateDirty || !this.#inSession) return;
    this.#stateDirty = false;
    this.#publish(TOPIC.state, String(this.speed));
  }

  #publish(topic: string, payload: string) {
    if (this.#client.connected) this.#client.publish(topic, payload, { qos: 1, retain: true });
  }
}
