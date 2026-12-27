// Renders what the server says the board confirmed; a request is only ever shown as a request.
const $ = (id) => document.getElementById(id);
const buttons = [...document.querySelectorAll('button[data-speed]')];
const themeColor = document.querySelector('meta[name="theme-color"]');
const stillMotion = matchMedia('(prefers-reduced-motion: reduce)');

const NAMES = ['Desligado', 'Velocidade 1', 'Velocidade 2'];
const FAILURES = {
  offline: 'A placa está offline. Nada foi alterado.',
  timeout: 'A placa não confirmou em 3 segundos. Tente de novo.',
};
const SILENCE_MS = 25_000; // the server pings every 10 s
const REPLY_MS = 5_000;

let socket = null;
let board = null; // last snapshot; null while the server is unreachable
let requested = null; // tapped here, no reply yet
let heardAt = Date.now();
let everHeard = false;
let retryTimer, replyTimer, alertTimer;
// The last speed the board confirmed, kept on the device to show as old news when the link is gone.
let last = loadLast();

function loadLast() {
  try {
    const { speed, at } = JSON.parse(localStorage.getItem('last-reading'));
    return [0, 1, 2].includes(speed) && Number.isFinite(at) ? { speed, at } : null;
  } catch {
    return null; // nothing stored, or storage blocked
  }
}

function keepLast(speed) {
  last = { speed, at: Date.now() };
  try {
    localStorage.setItem('last-reading', JSON.stringify(last));
  } catch {} // storage blocked: the reading lasts as long as the page
}

function oldReading() {
  const when = new Date(last.at).toLocaleString('pt-BR', { day: '2-digit', month: '2-digit', hour: '2-digit', minute: '2-digit' });
  const what = NAMES[last.speed].toLowerCase().replace(' ', '\u00a0'); // "velocidade 2" stays on one line
  return `Última leitura (${when}): ${what}. Pode ter mudado.`;
}

function say(element, text) {
  if (element.textContent !== text) element.textContent = text;
}

function warn(text) {
  clearTimeout(alertTimer);
  say($('alert'), text);
  if (text) alertTimer = setTimeout(() => say($('alert'), ''), 8000);
}

function describe() {
  if (!board) {
    return everHeard
      ? ['disconnected', 'Sem conexão', 'Não alcanço o servidor. Confira o Wi‑Fi ou o Tailscale.', 'Sem servidor']
      : ['connecting', 'Conectando…', 'Procurando o servidor.', 'Conectando…'];
  }
  if (!board.brokerUp) {
    return ['disconnected', 'Sem conexão', 'O servidor perdeu o broker MQTT. Tentando de novo.', 'Sem broker'];
  }
  if (!board.online) {
    return ['offline', 'Placa offline', 'Não dá para saber como o ventilador está. Se ele estiver na tomada, o botão dele funciona.', 'Placa offline'];
  }
  const pending = requested ?? board.pending;
  const asking = pending === null ? null
    : pending === 0 ? 'Pedindo para desligar. A placa ainda não confirmou.'
    : `Pedindo velocidade ${pending}. A placa ainda não confirmou.`;
  if (board.speed === null) {
    return ['unknown', 'Sem leitura', asking ?? 'Esperando a placa dizer como está.', 'Ao vivo'];
  }
  return [String(board.speed), NAMES[board.speed], asking ?? 'Confirmado pela placa.', 'Ao vivo'];
}

function render() {
  const [view, title, detail, link] = describe();
  document.body.dataset.view = view;
  say($('title'), title);
  say($('detail'), detail);
  say($('link'), link);
  const stale = last !== null && (view === 'disconnected' || view === 'offline');
  $('last').hidden = !stale;
  say($('last'), stale ? oldReading() : '');
  themeColor.content = getComputedStyle(document.body).getPropertyValue('--ground').trim();

  const online = Boolean(board?.online);
  const pending = online ? (requested ?? board.pending) : null;
  for (const button of buttons) {
    const speed = Number(button.dataset.speed);
    button.disabled = !online;
    if (online) button.setAttribute('aria-pressed', String(board.speed === speed));
    else button.removeAttribute('aria-pressed');
    button.setAttribute('aria-busy', String(pending === speed));
  }
  spinTo(online ? (board.speed ?? 0) : 0);
}

// Blades spin up and coast down instead of jumping between speeds.
const spin = document.querySelector('.blades').animate(
  [{ transform: 'rotate(0deg)' }, { transform: 'rotate(360deg)' }],
  { duration: 1000, iterations: Infinity },
);
spin.playbackRate = 0;
const TURNS_PER_SECOND = [0, 0.6, 1.5];
let rate = 0;
let target = 0;
let frame = 0;

function spinTo(speed) {
  target = stillMotion.matches ? 0 : TURNS_PER_SECOND[speed];
  if (!frame && rate !== target) frame = requestAnimationFrame(ramp);
}

function ramp() {
  rate += (target - rate) * 0.035;
  if (Math.abs(target - rate) < 0.01) rate = target;
  spin.playbackRate = rate;
  frame = rate === target ? 0 : requestAnimationFrame(ramp);
}

function connect() {
  clearTimeout(retryTimer);
  if (socket) {
    socket.onclose = socket.onmessage = null;
    socket.close();
  }
  heardAt = Date.now();
  socket = new WebSocket(`${location.protocol === 'https:' ? 'wss' : 'ws'}://${location.host}/ws`);
  socket.onmessage = ({ data }) => {
    heardAt = Date.now();
    const message = JSON.parse(data);
    if (message.type === 'state') {
      board = message;
      everHeard = true;
      // online already implies the broker link; speed is null unless it can be presented as current.
      if (board.online && board.speed !== null) keepLast(board.speed);
      render();
    } else if (message.type === 'result') {
      settle(message);
    }
  };
  socket.onclose = () => {
    lose();
    retryTimer = setTimeout(connect, 2000);
  };
}

function lose() {
  everHeard = true;
  board = null;
  requested = null;
  clearTimeout(replyTimer);
  render();
}

function reconnect() {
  lose();
  connect();
}

function settle({ speed, ok, reason }) {
  if (reason === 'superseded') return;
  if (speed === requested) {
    requested = null;
    clearTimeout(replyTimer);
  }
  warn(ok ? '' : (FAILURES[reason] ?? 'Não deu certo. Tente de novo.'));
  render();
}

for (const button of buttons) {
  button.addEventListener('click', () => {
    const speed = Number(button.dataset.speed);
    if (!board?.online || socket.readyState !== WebSocket.OPEN || speed === (requested ?? board.pending)) return;
    warn('');
    requested = speed;
    socket.send(JSON.stringify({ type: 'set', speed }));
    clearTimeout(replyTimer);
    replyTimer = setTimeout(() => {
      warn('O servidor não respondeu. Confira o estado antes de tentar de novo.');
      reconnect();
    }, REPLY_MS);
    render();
  });
}

setInterval(() => {
  if (Date.now() - heardAt > SILENCE_MS) reconnect();
}, 5000);
// A phone waking up may hold a socket that died while it slept.
document.addEventListener('visibilitychange', () => {
  if (!document.hidden && Date.now() - heardAt > 12_000) reconnect();
});
addEventListener('offline', reconnect);
stillMotion.addEventListener('change', render);

navigator.serviceWorker?.register('/sw.js').catch(() => {});
render();
connect();
