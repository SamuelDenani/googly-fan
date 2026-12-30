// deploy/up.sh against fake docker, bws, curl, sudo and systemd-creds. PATH holds only the fakes and
// a few text tools, so a missing fake can never reach the real stack or the real Keychain.
import assert from 'node:assert/strict';
import { execFileSync, spawnSync } from 'node:child_process';
import { chmodSync, copyFileSync, mkdirSync, mkdtempSync, readFileSync, rmSync, symlinkSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { after, test } from 'node:test';

const TOKEN = 'stored-token-0123';
const root = mkdtempSync(join(tmpdir(), 'up-sh-'));
after(() => rmSync(root, { recursive: true, force: true }));

const tools = join(root, 'tools');
mkdirSync(tools);
for (const name of ['bash', 'sh', 'sed', 'grep', 'head', 'tail', 'tr', 'dirname', 'id', 'env', 'sleep']) {
  symlinkSync(execFileSync('/bin/sh', ['-c', `command -v ${name}`]).toString().trim(), join(tools, name));
}

// Each fake logs its argv. FAKE_* variables steer the answers.
const fakes = {
  uname: 'echo "$FAKE_OS"',
  docker: `case "$1" in
  ps) [ -z "$FAKE_TUNNEL_HERE" ] || echo abc123 ;;
  inspect) [ "$FAKE_HOME" != missing ] || exit 1; echo "$FAKE_HOME" ;;
  network) if [ "$2" = inspect ]; then echo net-new; else [ -z "$FAKE_REFUSED" ]; fi ;;
  compose)
    case "$2" in
      up) echo "PROFILES=$COMPOSE_PROFILES" >> "$LOG"; echo "BENCH=$MQTT_PASSWORD_ELECTROWRIGHT" >> "$LOG"
        echo "GREENHOUSE=$MQTT_PASSWORD_GREENHOUSE_CORE" >> "$LOG" ;;
      exec) if [ -f "$LOG.joined" ]; then echo "$FAKE_NODE_AFTER"; else echo "$FAKE_NODE"; fi ;;
      run) [ -z "$FAKE_REFUSED" ] || exit 1; echo > "$LOG.joined" ;;
    esac ;;
esac`,
  bws: `while [ "$1" != -- ]; do shift; done
shift
export MQTT_PASSWORD_SERVER=s MQTT_PASSWORD_FAN=f
[ -z "$FAKE_HOME_PASSWORD" ] || export MQTT_PASSWORD_HOME_ASSISTANT=h
[ -z "$FAKE_BENCH_PASSWORD" ] || export MQTT_PASSWORD_ELECTROWRIGHT=e
[ -z "$FAKE_GREENHOUSE_PASSWORD" ] || export MQTT_PASSWORD_GREENHOUSE_CORE=g
exec sh -c "$1"`,
  curl: 'printf %s "$FAKE_HTTP"',
  sudo: `if [ "$1" = test ]; then [ -n "$FAKE_CRED" ]; else exec "$@"; fi`,
  'systemd-creds': `echo ${TOKEN}`,
  security: 'exit 44',
};

let cases = 0;
function up(options: { os?: string; dotenv?: string; args?: string[]; env?: Record<string, string> } = {}) {
  const dir = join(root, String(++cases));
  const bin = join(dir, 'bin');
  mkdirSync(bin, { recursive: true });
  const log = join(dir, 'log');
  writeFileSync(log, '');
  for (const [name, body] of Object.entries(fakes)) {
    writeFileSync(join(bin, name), `#!/bin/sh\necho "${name} $*" >> "$LOG"\n${body}\n`);
    chmodSync(join(bin, name), 0o755);
  }
  for (const script of ['up.sh', 'tailnet-login.sh', 'home-assistant-link.sh']) {
    copyFileSync(join(import.meta.dirname, '../../deploy', script), join(dir, script));
  }
  if (options.dotenv !== undefined) writeFileSync(join(dir, '.env'), options.dotenv);
  const run = spawnSync(join(tools, 'bash'), [join(dir, 'up.sh'), ...(options.args ?? [])], {
    env: {
      PATH: `${bin}:${tools}`,
      USER: 'tester',
      LOG: log,
      FAKE_OS: options.os ?? 'Linux',
      FAKE_CRED: '1',
      FAKE_HTTP: '530',
      FAKE_TUNNEL_HERE: '',
      FAKE_NODE: '',
      FAKE_NODE_AFTER: '',
      FAKE_REFUSED: '',
      FAKE_HOME_PASSWORD: '',
      FAKE_BENCH_PASSWORD: '',
      FAKE_GREENHOUSE_PASSWORD: '',
      FAKE_HOME: '', // the network id its container is linked to, or `missing`
      POLL_SECONDS: '0',
      ...options.env,
    },
    input: '',
    encoding: 'utf8',
  });
  const calls = readFileSync(log, 'utf8');
  return { status: run.status, output: run.stdout + run.stderr, calls, started: calls.includes('compose up -d --build') };
}

const host = 'BWS_PROJECT_ID=proj-1\nCOMPOSE_PROFILES=tunnel\n';

test('Linux with a stored token: ./up.sh alone starts the profiles from .env', () => {
  const run = up({ dotenv: host });
  assert.equal(run.status, 0, run.output);
  assert.ok(run.started);
  assert.match(run.calls, /^PROFILES=tunnel$/m);
  assert.match(run.calls, /^bws run --project-id proj-1 /m);
  assert.match(run.calls, /^systemd-creds decrypt --name=bws-access-token \/etc\/ponte\/bws-access-token\.cred -$/m);
  assert.ok(!run.output.includes(TOKEN), 'token in the output');
  assert.ok(!run.calls.includes(TOKEN), 'token in an argument list');
});

test('the terminal wins over .env, and .env tolerates quotes, comments and CRLF', () => {
  const env = { COMPOSE_PROFILES: '', BWS_PROJECT_ID: 'from-terminal' };
  const run = up({ dotenv: host, env });
  assert.match(run.calls, /^PROFILES=$/m);
  assert.match(run.calls, /--project-id from-terminal /);
  const messy = up({ dotenv: 'export BWS_PROJECT_ID="proj-2" # fan\r\nCOMPOSE_PROFILES = tunnel\r\n' });
  assert.match(messy.calls, /--project-id proj-2 /);
  assert.match(messy.calls, /^PROFILES=tunnel$/m);
});

test('Linux without BWS_PROJECT_ID: refuses and says why', () => {
  const run = up();
  assert.equal(run.status, 1);
  assert.match(run.output, /BWS_PROJECT_ID is required.*homelab-ponte/s);
  assert.doesNotMatch(run.calls, /^(systemd-creds|bws) /m);
});

test('Linux without the stored token: asks, and saves nothing', () => {
  const run = up({ dotenv: host, env: { FAKE_CRED: '' } });
  assert.equal(run.status, 1);
  assert.match(run.output, /no token, nothing was started/);
  assert.doesNotMatch(run.calls, /^(systemd-creds|bws) /m);
});

test('a secret in .env: refuses with the name, never the value', () => {
  const names = ['MQTT_PASSWORD_SERVER', 'MQTT_PASSWORD_FAN', 'MQTT_PASSWORD_HOME_ASSISTANT', 'MQTT_PASSWORD_ELECTROWRIGHT',
    'MQTT_PASSWORD_GREENHOUSE_CORE', 'FAN_MCP_TOKEN', 'FAN_TUNNEL_TOKEN', 'FAN_OTA_PASSWORD', 'BWS_ACCESS_TOKEN'];
  const lines = names.flatMap((name) => [`${name}=s3cr3t`, `export ${name} = s3cr3t`, `\uFEFF${name}: s3cr3t`]);
  for (const line of lines) {
    const run = up({ dotenv: `${host}${line}\n` });
    assert.equal(run.status, 1, line);
    assert.match(run.output, new RegExp(`remove the ${names.find((name) => line.includes(name))} line`), line);
    assert.ok(!run.output.includes('s3cr3t'), line);
    assert.equal(run.calls, '', line);
  }
  assert.ok(up({ dotenv: `${host}# FAN_MCP_TOKEN=in a comment\n` }).started);
});

test('tunnel: refuses while another copy answers, unless forced or already running here', () => {
  const other = up({ dotenv: host, env: { FAKE_HTTP: '401' } });
  assert.equal(other.status, 1);
  assert.match(other.output, /another copy/);
  assert.ok(!other.started);
  assert.ok(up({ dotenv: host, env: { FAKE_HTTP: '401' }, args: ['--force'] }).started);
  const here = up({ dotenv: host, env: { FAKE_HTTP: '401', FAKE_TUNNEL_HERE: '1' } });
  assert.ok(here.started);
  assert.doesNotMatch(here.calls, /^curl/m);
  const off = up({ dotenv: 'BWS_PROJECT_ID=proj-1\n', env: { FAKE_HTTP: '401' } });
  assert.ok(off.started);
  assert.doesNotMatch(off.calls, /^curl/m);
});

const tailnet = 'BWS_PROJECT_ID=proj-1\nCOMPOSE_PROFILES=tailnet\n';
const node = (state: string, name = '') => `{ "BackendState": "${state}", "Self": { "DNSName": "${name}" } }`;

test('--hold-tunnel: creates the tunnel without starting it, even while another copy answers', () => {
  const run = up({ dotenv: host, env: { FAKE_HTTP: '401' }, args: ['--hold-tunnel'] });
  assert.equal(run.status, 0, run.output);
  assert.match(run.calls, /^docker compose up -d --build --scale tunnel=0$[^]*^docker compose create tunnel$/m);
  assert.doesNotMatch(run.calls, /^curl/m);
  const none = up({ dotenv: 'BWS_PROJECT_ID=proj-1\n', args: ['--hold-tunnel'] });
  assert.doesNotMatch(none.calls, /tunnel=0|create tunnel/);
});

test('tailnet: a node already in is left alone', () => {
  const run = up({ dotenv: tailnet, env: { FAKE_NODE: node('Running', 'fan.example.ts.net.') } });
  assert.equal(run.status, 0, run.output);
  assert.match(run.output, /ok: fan is in the tailnet/);
  assert.doesNotMatch(run.calls, /^docker compose (stop|run)/m);
  assert.doesNotMatch(up({ dotenv: host }).calls, /tailscale/);
});

test('tailnet: a new node joins by link, after the stack is up and with the service stopped', () => {
  const run = up({ dotenv: tailnet, env: { FAKE_NODE: node('NeedsLogin'), FAKE_NODE_AFTER: node('Running', 'fan.example.ts.net.') } });
  assert.equal(run.status, 0, run.output);
  assert.match(run.output, /press Connect[^]*ok: fan is in the tailnet[^]*Disable key expiry/);
  const at = (call: string) => run.calls.indexOf(`docker compose ${call}`);
  const order = [at('up -d --build'), at('stop tailscale'), at('run --rm'), at('start tailscale')];
  assert.ok(order[0]! >= 0);
  assert.deepEqual(order, [...order].sort((a, b) => a - b));
  assert.doesNotMatch(run.calls, /auth-?key/i);
});

test('tailnet: a link not used, or a taken name, fails and leaves the service running', () => {
  const unused = up({ dotenv: tailnet, env: { FAKE_NODE: node('NeedsLogin'), FAKE_REFUSED: '1' } });
  assert.notEqual(unused.status, 0);
  assert.match(unused.calls, /compose start tailscale\n(?![^]*compose)/);
  const taken = up({ dotenv: tailnet, env: { FAKE_NODE: node('Running', 'fan-1.example.ts.net.') } });
  assert.equal(taken.status, 1);
  assert.match(taken.output, /joined as 'fan-1'/);
});

test('Home Assistant: its container is touched only when the password exists', () => {
  const connect = /^docker network connect googly-fan_home-assistant homeassistant$/m;
  const leftover = up({ dotenv: host, env: { MQTT_PASSWORD_HOME_ASSISTANT: 'from the terminal' } });
  assert.equal(leftover.status, 0, leftover.output);
  assert.doesNotMatch(leftover.calls, /homeassistant/);
  const linked = up({ dotenv: host, env: { FAKE_HOME_PASSWORD: '1' } });
  assert.match(linked.calls, connect);
  assert.match(linked.output, /ok: Home Assistant can reach the broker at fan-broker/);
  const held = up({ dotenv: host, env: { FAKE_HOME_PASSWORD: '1' }, args: ['--hold-tunnel'] });
  assert.match(held.calls, /compose create tunnel$[^]*network connect/m);
  const stale = up({ dotenv: host, env: { FAKE_HOME_PASSWORD: '1', FAKE_HOME: 'net-removed' } });
  assert.match(stale.calls, connect);
  const already = up({ dotenv: host, env: { FAKE_HOME_PASSWORD: '1', FAKE_HOME: 'net-new' } });
  assert.match(already.output, /ok: Home Assistant/);
  assert.doesNotMatch(already.calls, /network connect/);
});

test('Home Assistant: a missing container or a refused link never fails the fan', () => {
  for (const [name, value] of [['FAKE_HOME', 'missing'], ['FAKE_REFUSED', '1']] as const) {
    const run = up({ dotenv: host, env: { FAKE_HOME_PASSWORD: '1', [name]: value } });
    assert.equal(run.status, 0, run.output);
    assert.ok(run.started);
    assert.doesNotMatch(run.output, /ok: Home Assistant/);
    assert.match(run.output, /homeassistant container/);
  }
});

test('Electrowright and the greenhouse: optional, and their passwords only ever come from Bitwarden', () => {
  const leftover = { MQTT_PASSWORD_ELECTROWRIGHT: 'from the terminal', MQTT_PASSWORD_GREENHOUSE_CORE: 'from the terminal' };
  const without = up({ dotenv: host, env: leftover });
  assert.equal(without.status, 0, without.output);
  assert.match(without.calls, /^BENCH=\nGREENHOUSE=$/m);
  assert.match(up({ dotenv: host, env: { FAKE_BENCH_PASSWORD: '1' } }).calls, /^BENCH=e\nGREENHOUSE=$/m);
  assert.match(up({ dotenv: host, env: { FAKE_GREENHOUSE_PASSWORD: '1' } }).calls, /^BENCH=\nGREENHOUSE=g$/m);
});

test('macOS without .env behaves as before: Keychain, then a prompt', () => {
  const asked = up({ os: 'Darwin' });
  assert.equal(asked.status, 1);
  assert.match(asked.calls, /^security find-generic-password -s googly-fan-bws -a tester -w$/m);
  assert.doesNotMatch(asked.calls, /sudo|systemd-creds/);
  const given = up({ os: 'Darwin', env: { BWS_ACCESS_TOKEN: 'typed' } });
  assert.equal(given.status, 0, given.output);
  assert.match(given.calls, /^bws run -- /m);
  assert.doesNotMatch(given.calls, /^(curl|sudo|security)|^docker ps/m);
});
