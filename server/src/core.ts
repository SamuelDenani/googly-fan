// The one place that knows the fan: used by both the web interface and MCP.
import mqtt, { type MqttClient } from 'mqtt';
import {
  type Calibration, type Position, type Speed, TOPIC, formatCalibration, isPosition, parseCalibration, parseSpeed,
} from './contract.ts';
import { DISCOVERY_TOPIC, discovery } from './home-assistant.ts';

export interface FanSnapshot {
  brokerUp: boolean;
  /** Broker link up AND board says it is online. */
  online: boolean;
  /** Confirmed by the board. null whenever it cannot be presented as current. */
  speed: Speed | null;
  /** Requested and not yet confirmed. */
  pending: Speed | null;
  /** The servo arm, confirmed by the board. null when unknown, or when its firmware has no servo. */
  arm: Position | null;
  armPending: Position | null;
  calibration: Calibration | null;
}

export type FailureReason = 'offline' | 'timeout' | 'superseded';

const MESSAGES: Record<FailureReason, string> = {
  offline: 'The fan is offline; nothing was changed.',
  timeout: 'The board did not confirm in time; the real state is unknown until it reports.',
  superseded: 'A newer command replaced this one before the board confirmed it.',
};

export class CommandError extends Error {
  reason: FailureReason;
  constructor(reason: FailureReason) {
    super(MESSAGES[reason]);
    this.reason = reason;
  }
}

/** Each kind of command waits for its own answer, so a speed and the arm never replace each other. */
type Kind = 'speed' | 'arm' | 'calibration';

const SET: Record<Kind, string> = { speed: TOPIC.set, arm: TOPIC.armSet, calibration: TOPIC.calibrationSet };

interface Waiting {
  payload: string;
  messageId: number;
  timer: NodeJS.Timeout;
  resolve: (snapshot: FanSnapshot) => void;
  reject: (error: CommandError) => void;
}

export interface FanOptions {
  url: string;
  username?: string;
  password?: string;
  timeoutMs?: number;
  /** The arm answers only when it arrives: 3 s for the longest move. */
  armTimeoutMs?: number;
  reconnectMs?: number;
}

export class Fan {
  #client: MqttClient;
  #timeoutMs: Record<Kind, number>;
  #brokerUp = false;
  #available = false;
  #speed: Speed | null = null;
  #arm: Position | null = null;
  #calibration: Calibration | null = null;
  #waiting = new Map<Kind, Waiting>();
  #listeners = new Set<(snapshot: FanSnapshot) => void>();

  constructor({ url, username, password, timeoutMs = 3000, armTimeoutMs = 6000, reconnectMs = 2000 }: FanOptions) {
    this.#timeoutMs = { speed: timeoutMs, arm: armTimeoutMs, calibration: timeoutMs };
    this.#client = mqtt.connect(url, {
      clientId: `googly-fan-server-${process.pid}`,
      username,
      password,
      clean: true,
      keepalive: 15,
      reconnectPeriod: reconnectMs,
      reconnectOnConnackError: true,
      resubscribe: false,
      queueQoSZero: false,
    });
    this.#client.on('connect', () => {
      // On every connection, because the broker forgets it when it restarts.
      this.#client.publish(DISCOVERY_TOPIC, JSON.stringify(discovery), { qos: 1, retain: true });
      this.#client.subscribe([TOPIC.state, TOPIC.armState, TOPIC.calibrationState, TOPIC.availability], { qos: 1 }, (error) => {
        if (error) return console.error('mqtt subscribe failed:', error.message);
        this.#brokerUp = true;
        this.#emit();
      });
    });
    this.#client.on('close', () => this.#linkLost());
    this.#client.on('error', (error) => console.error('mqtt:', error.message));
    this.#client.on('message', (topic, payload, packet) => {
      const text = payload.toString();
      if (topic === TOPIC.availability) {
        if (text !== 'online' && text !== 'offline') return;
        this.#available = text === 'online';
        if (!this.#available) this.#failAll('offline');
      } else if (topic === TOPIC.state) {
        const speed = parseSpeed(text);
        if (speed === null) return;
        this.#speed = speed;
        if (this.#confirm('speed', text, packet.retain)) return;
      } else if (topic === TOPIC.armState) {
        if (!isPosition(text)) return;
        this.#arm = text;
        if (this.#confirm('arm', text, packet.retain)) return;
      } else if (topic === TOPIC.calibrationState) {
        const calibration = parseCalibration(text);
        if (calibration === null) return;
        this.#calibration = calibration;
        if (this.#confirm('calibration', text, packet.retain)) return;
      } else return;
      this.#emit();
    });
  }

  snapshot(): FanSnapshot {
    const online = this.#brokerUp && this.#available;
    return {
      brokerUp: this.#brokerUp,
      online,
      speed: online ? this.#speed : null,
      pending: parseSpeed(this.#waiting.get('speed')?.payload ?? ''),
      arm: online ? this.#arm : null,
      armPending: (this.#waiting.get('arm')?.payload as Position | undefined) ?? null,
      calibration: online ? this.#calibration : null,
    };
  }

  subscribe(listener: (snapshot: FanSnapshot) => void): () => void {
    this.#listeners.add(listener);
    return () => this.#listeners.delete(listener);
  }

  /** Resolves only once the board reports the requested speed. */
  setSpeed(speed: Speed): Promise<FanSnapshot> {
    return this.#send('speed', String(speed));
  }

  /** Resolves only once the board reports that the servo arm arrived. */
  moveArm(position: Position): Promise<FanSnapshot> {
    return this.#send('arm', position);
  }

  /** Resolves only once the board reports that it saved these values. Moves nothing. */
  calibrate(calibration: Calibration): Promise<FanSnapshot> {
    return this.#send('calibration', formatCalibration(calibration));
  }

  #send(kind: Kind, payload: string): Promise<FanSnapshot> {
    if (!this.snapshot().online) return Promise.reject(new CommandError('offline'));
    this.#fail(kind, 'superseded');
    return new Promise((resolve, reject) => {
      this.#client.publish(SET[kind], payload, { qos: 1, retain: false });
      const messageId = this.#client.getLastMessageId();
      const timer = setTimeout(() => {
        this.#fail(kind, 'timeout');
        this.#emit();
      }, this.#timeoutMs[kind]);
      this.#waiting.set(kind, { payload, messageId, timer, resolve, reject });
      this.#emit();
    });
  }

  async close(): Promise<void> {
    this.#failAll('offline');
    await this.#client.endAsync(true);
  }

  #linkLost() {
    this.#failAll('offline');
    this.#brokerUp = false;
    this.#available = false;
    this.#speed = this.#arm = this.#calibration = null;
    this.#emit();
  }

  #take(kind: Kind): Waiting | undefined {
    const waiting = this.#waiting.get(kind);
    this.#waiting.delete(kind);
    if (waiting) clearTimeout(waiting.timer);
    return waiting;
  }

  /** True when this state answers the command in flight. A retained copy is history, not an answer. */
  #confirm(kind: Kind, payload: string, retained: boolean): boolean {
    if (retained || this.#waiting.get(kind)?.payload !== payload) return false;
    this.#take(kind)!.resolve(this.snapshot());
    this.#emit();
    return true;
  }

  #failAll(reason: FailureReason) {
    for (const kind of [...this.#waiting.keys()]) this.#fail(kind, reason);
  }

  #fail(kind: Kind, reason: FailureReason) {
    const waiting = this.#take(kind);
    if (!waiting) return;
    // mqtt.js replays an unacknowledged command after reconnecting, which would turn the fan on
    // long after somebody asked. A command we gave up on is dropped from its store.
    this.#client.removeOutgoingMessage(waiting.messageId);
    waiting.reject(new CommandError(reason));
  }

  #emit() {
    const snapshot = this.snapshot();
    for (const listener of this.#listeners) listener(snapshot);
  }
}
