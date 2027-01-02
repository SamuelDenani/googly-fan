// HTTP (static PWA + /mcp) and the /ws live channel; a second, MCP-only listener for the tunnel.
import { readFileSync, readdirSync } from 'node:fs';
import { createServer, type IncomingMessage, type Server, type ServerResponse } from 'node:http';
import { extname, join } from 'node:path';
import { WebSocketServer, type WebSocket } from 'ws';
import { isCalibration, isPosition, isSpeed } from './contract.ts';
import { CommandError, type Fan, type FanSnapshot } from './core.ts';
import { bearerAllowed, hostAllowed, originAllowed } from './guard.ts';
import { handleMcp } from './mcp.ts';

const TYPES: Record<string, string> = {
  '.html': 'text/html; charset=utf-8',
  '.css': 'text/css; charset=utf-8',
  '.js': 'text/javascript; charset=utf-8',
  '.webmanifest': 'application/manifest+json',
  '.svg': 'image/svg+xml',
  '.png': 'image/png',
};

const SECURITY_HEADERS = {
  'content-security-policy': "default-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'",
  'x-content-type-options': 'nosniff',
  'x-frame-options': 'DENY',
  'referrer-policy': 'no-referrer',
};

const MAX_BODY = 64 * 1024;
const MIN_TOKEN = 32;

function loadStatic(dir: string) {
  const files = new Map<string, { type: string; body: Buffer }>();
  for (const name of readdirSync(dir)) {
    const type = TYPES[extname(name)];
    if (type) files.set(`/${name}`, { type, body: readFileSync(join(dir, name)) });
  }
  files.set('/', files.get('/index.html')!);
  return files;
}

function reply(res: ServerResponse, status: number, text: string, headers: Record<string, string> = {}) {
  res.writeHead(status, { 'content-type': 'text/plain; charset=utf-8', ...SECURITY_HEADERS, ...headers });
  res.end(text);
}

async function readJson(req: IncomingMessage): Promise<unknown> {
  const chunks: Buffer[] = [];
  let size = 0;
  for await (const chunk of req) {
    size += chunk.length;
    if (size > MAX_BODY) throw new RangeError('body too large');
    chunks.push(chunk);
  }
  return JSON.parse(Buffer.concat(chunks).toString());
}

export interface AppOptions {
  fan: Fan;
  allowedHosts?: string[];
  publicDir?: string;
  heartbeatMs?: number;
  /** Required by /mcp when set. The public listener exists only with at least 32 characters. */
  mcpToken?: string;
}

export function createApp({
  fan,
  allowedHosts = [],
  publicDir = join(import.meta.dirname, '../public'),
  heartbeatMs = 10_000,
  mcpToken = '',
}: AppOptions): { server: Server; publicServer?: Server; close: () => Promise<void> } {
  const files = loadStatic(publicDir);
  const trusted = (req: IncomingMessage) => hostAllowed(req.headers.host, allowedHosts);
  const sameOrigin = (req: IncomingMessage) => originAllowed(req.headers.origin, req.headers.host!);

  const listener = (handle: (req: IncomingMessage, res: ServerResponse) => Promise<unknown>) =>
    createServer((req, res) => {
      void handle(req, res).catch((error) => {
        console.error('request failed:', error);
        if (!res.headersSent) reply(res, 500, 'Internal error');
      });
    });

  async function mcp(req: IncomingMessage, res: ServerResponse) {
    if (mcpToken && !bearerAllowed(req.headers.authorization, mcpToken)) return reply(res, 401, 'Unauthorized');
    if (req.method !== 'POST') return reply(res, 405, 'Method not allowed', { allow: 'POST' });
    let body: unknown;
    try {
      body = await readJson(req);
    } catch (error) {
      return reply(res, error instanceof RangeError ? 413 : 400, 'Bad request body');
    }
    return handleMcp(fan, req, res, body);
  }

  const server = listener(async (req, res) => {
    if (!trusted(req)) return reply(res, 421, 'Host not allowed (see ALLOWED_HOSTS)');
    const path = req.url?.split('?')[0] ?? '/';

    if (path === '/mcp') {
      if (!sameOrigin(req)) return reply(res, 403, 'Origin not allowed');
      return mcp(req, res);
    }

    if (req.method !== 'GET' && req.method !== 'HEAD') return reply(res, 405, 'Method not allowed', { allow: 'GET' });
    if (path === '/healthz') return reply(res, 200, 'ok');
    const file = files.get(path);
    if (!file) return reply(res, 404, 'Not found');
    res.writeHead(200, { 'content-type': file.type, 'cache-control': 'no-cache', ...SECURITY_HEADERS });
    res.end(req.method === 'HEAD' ? undefined : file.body);
  });

  // What the internet reaches: /mcp behind the token, 404 for everything else. A separate port,
  // so no Host or header trick can turn a public request into a LAN one.
  const publicServer =
    mcpToken.length >= MIN_TOKEN
      ? listener(async (req, res) =>
          req.url?.split('?')[0] === '/mcp' ? mcp(req, res) : reply(res, 404, 'Not found'),
        )
      : undefined;

  const wss = new WebSocketServer({ noServer: true, maxPayload: 256 });
  const alive = new WeakSet<WebSocket>();
  const send = (socket: WebSocket, message: object) => {
    if (socket.readyState === socket.OPEN) socket.send(JSON.stringify(message));
  };

  server.on('upgrade', (req, socket, head) => {
    socket.on('error', () => socket.destroy());
    if (req.url !== '/ws' || !trusted(req) || !sameOrigin(req)) {
      return socket.end('HTTP/1.1 403 Forbidden\r\nConnection: close\r\n\r\n');
    }
    wss.handleUpgrade(req, socket, head, (ws) => wss.emit('connection', ws, req));
  });

  wss.on('connection', (socket) => {
    alive.add(socket);
    socket.on('pong', () => alive.add(socket));
    socket.on('error', () => socket.terminate());
    socket.on('message', (data) => {
      let message: { type?: unknown; speed?: unknown; arm?: unknown; calibration?: unknown } | null = null;
      try {
        message = JSON.parse(data.toString());
      } catch {}
      // The answer names what it answers, so the page can match it to a tap.
      const answer = (done: Promise<FanSnapshot>, asked: object) =>
        done.then(
          () => send(socket, { type: 'result', ...asked, ok: true }),
          (error: CommandError) => send(socket, { type: 'result', ...asked, ok: false, reason: error.reason }),
        );
      const { type, speed, arm, calibration } = message ?? {};
      if (type === 'set' && isSpeed(speed)) return void answer(fan.setSpeed(speed), { speed });
      if (type === 'arm' && isPosition(arm)) return void answer(fan.moveArm(arm), { arm });
      if (type === 'calibrate' && isCalibration(calibration)) return void answer(fan.calibrate(calibration), { calibration: true });
      send(socket, { type: 'error', reason: 'invalid' });
    });
    send(socket, { type: 'state', ...fan.snapshot() });
  });

  const unsubscribe = fan.subscribe((snapshot) => {
    for (const socket of wss.clients) send(socket, { type: 'state', ...snapshot });
  });

  // The ping message lets the page notice a silently dead connection; the protocol ping
  // lets the server drop sleeping phones.
  const heartbeat = setInterval(() => {
    for (const socket of wss.clients) {
      if (!alive.has(socket)) {
        socket.terminate();
        continue;
      }
      alive.delete(socket);
      socket.ping();
      send(socket, { type: 'ping' });
    }
  }, heartbeatMs);

  const shut = (target: Server) => {
    target.closeAllConnections();
    return new Promise<void>((resolve) => target.close(() => resolve()));
  };

  return {
    server,
    publicServer,
    close: async () => {
      clearInterval(heartbeat);
      unsubscribe();
      for (const socket of wss.clients) socket.terminate();
      await Promise.all([server, publicServer].map((target) => target && shut(target)));
    },
  };
}
