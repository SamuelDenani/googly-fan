// A board that behaves like the firmware as far as docs/mqtt-contract.md can see.
import mqtt, { type MqttClient } from 'mqtt';
import { type Speed, TOPIC, parseSpeed } from '../src/contract.ts';

export interface SimOptions {
  url: string;
  username?: string;
  password?: string;
  deadTimeMs?: number;
  reconnectMs?: number;
  log?: (line: string) => void;
  /** What the real board would find in flash. */
  savedSpeed?: Speed;
}

export class SimBoard {
  /** What the relays are told to do right now. */
  speed: Speed;
  /** Last commanded speed: pass it to the next SimBoard to simulate a power cut. */
  saved: Speed;
  #target: Speed = 0;
  #timer: NodeJS.Timeout | undefined;
  #client: MqttClient;
  #deadTimeMs: number;
  #log: (line: string) => void;

  constructor({ url, username, password, deadTimeMs = 500, reconnectMs = 2000, log = () => {}, savedSpeed = 0 }: SimOptions) {
    // shortcut: restores at once and has no restart-loop guard; lib/fan tests cover both.
    this.speed = this.saved = savedSpeed;
    this.#deadTimeMs = deadTimeMs;
    this.#log = log;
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
    this.#client.on('connect', () => {
      // Order from the contract: subscribe, publish state, then online.
      this.#client.subscribe(TOPIC.set, { qos: 1 }, (error) => {
        if (error) return this.#log(`subscribe failed: ${error.message}`);
        this.#publish(TOPIC.state, String(this.speed));
        this.#publish(TOPIC.availability, 'online');
        this.#log('connected');
      });
    });
    this.#client.on('error', (error) => this.#log(`mqtt: ${error.message}`));
    this.#client.on('message', (topic, payload, packet) => {
      const speed = parseSpeed(payload.toString());
      if (topic !== TOPIC.set || packet.retain || speed === null) return this.#log(`ignored message on ${topic}`);
      this.#command(speed);
    });
  }

  /** The physical button: 0 -> 1 -> 2 -> 0. Works with or without a broker. */
  press() {
    const from = this.#timer ? this.#target : this.speed;
    this.#command(((from + 1) % 3) as Speed);
  }

  /** Drops the connection without DISCONNECT, like a power cut: the broker sends the last will. */
  async stop(): Promise<void> {
    clearTimeout(this.#timer);
    await this.#client.endAsync(true);
  }

  #command(speed: Speed) {
    this.saved = speed;
    if (this.#timer && speed === this.#target) return;
    if (!this.#timer && speed === this.speed) return this.#publish(TOPIC.state, String(speed));
    clearTimeout(this.#timer);
    this.speed = 0;
    this.#target = speed;
    this.#log(`relays off, engaging ${speed} in ${this.#deadTimeMs} ms`);
    this.#timer = setTimeout(() => {
      this.#timer = undefined;
      this.speed = this.#target;
      this.#publish(TOPIC.state, String(this.speed));
      this.#log(`speed ${this.speed}`);
    }, this.#deadTimeMs);
  }

  #publish(topic: string, payload: string) {
    // Never queue while offline: the firmware does not replay old state.
    if (this.#client.connected) this.#client.publish(topic, payload, { qos: 1, retain: true });
  }
}
