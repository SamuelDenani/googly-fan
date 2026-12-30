// The one place that knows the fan: used by both the web interface and MCP.
import mqtt, { type MqttClient } from 'mqtt';
import { type Speed, TOPIC, parseSpeed } from './contract.ts';
import { DISCOVERY_TOPIC, discovery } from './home-assistant.ts';

export interface FanSnapshot {
  brokerUp: boolean;
  /** Broker link up AND board says it is online. */
  online: boolean;
  /** Confirmed by the board. null whenever it cannot be presented as current. */
  speed: Speed | null;
  /** Requested and not yet confirmed. */
  pending: Speed | null;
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

interface Waiting {
  speed: Speed;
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
  reconnectMs?: number;
}

export class Fan {
  #client: MqttClient;
  #timeoutMs: number;
  #brokerUp = false;
  #available = false;
  #speed: Speed | null = null;
  #waiting: Waiting | null = null;
  #listeners = new Set<(snapshot: FanSnapshot) => void>();

  constructor({ url, username, password, timeoutMs = 3000, reconnectMs = 2000 }: FanOptions) {
    this.#timeoutMs = timeoutMs;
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
      this.#client.subscribe([TOPIC.state, TOPIC.availability], { qos: 1 }, (error) => {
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
        if (!this.#available) this.#fail('offline');
      } else if (topic === TOPIC.state) {
        const speed = parseSpeed(text);
        if (speed === null) return;
        this.#speed = speed;
        // A retained copy is history, not an answer to the command in flight.
        if (!packet.retain && this.#waiting?.speed === speed) return this.#confirm();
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
      pending: this.#waiting?.speed ?? null,
    };
  }

  subscribe(listener: (snapshot: FanSnapshot) => void): () => void {
    this.#listeners.add(listener);
    return () => this.#listeners.delete(listener);
  }

  /** Resolves only once the board reports the requested speed. */
  setSpeed(speed: Speed): Promise<FanSnapshot> {
    if (!this.snapshot().online) return Promise.reject(new CommandError('offline'));
    this.#fail('superseded');
    return new Promise((resolve, reject) => {
      this.#client.publish(TOPIC.set, String(speed), { qos: 1, retain: false });
      const messageId = this.#client.getLastMessageId();
      const timer = setTimeout(() => {
        this.#fail('timeout');
        this.#emit();
      }, this.#timeoutMs);
      this.#waiting = { speed, messageId, timer, resolve, reject };
      this.#emit();
    });
  }

  async close(): Promise<void> {
    this.#fail('offline');
    await this.#client.endAsync(true);
  }

  #linkLost() {
    this.#fail('offline');
    this.#brokerUp = false;
    this.#available = false;
    this.#speed = null;
    this.#emit();
  }

  #take(): Waiting | null {
    const waiting = this.#waiting;
    this.#waiting = null;
    if (waiting) clearTimeout(waiting.timer);
    return waiting;
  }

  #confirm() {
    const waiting = this.#take();
    waiting?.resolve(this.snapshot());
    this.#emit();
  }

  #fail(reason: FailureReason) {
    const waiting = this.#take();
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
