// The page in a real browser: what it shows once the link is gone. Uses the installed Google Chrome,
// or the binary in CHROME_PATH.
import assert from 'node:assert/strict';
import { once } from 'node:events';
import { createServer } from 'node:http';
import type { AddressInfo } from 'node:net';
import { test } from 'node:test';
import { chromium, type Page } from 'playwright-core';
import { SimBoard } from '../sim/board.ts';
import { createApp } from '../src/app.ts';
import { Fan } from '../src/core.ts';
import { startBroker } from './helpers.ts';

const OLD = /^Última leitura \(\d\d\/\d\d, \d\d:\d\d\): velocidade\s2\. Pode ter mudado\.$/;

/** Title, the old reading (null when not on screen) and whether every button is off. */
async function screen(page: Page, title: string) {
  await page.getByRole('heading', { name: title, exact: true }).waitFor();
  return {
    last: (await page.locator('#last').isVisible()) ? await page.locator('#last').textContent() : null,
    off: await page.locator('.dial button:disabled').count(),
  };
}

test('offline, the page shows the last confirmed speed as old news', async (t) => {
  const broker = await startBroker();
  const fan = new Fan({ url: broker.url });
  const app = createApp({ fan });
  app.server.listen(0, '127.0.0.1');
  await once(app.server, 'listening');
  const { port } = app.server.address() as AddressInfo;
  const proxy = createServer((_, res) => res.writeHead(502).end('bad gateway'));
  const browser = await chromium.launch(
    process.env.CHROME_PATH ? { executablePath: process.env.CHROME_PATH } : { channel: 'chrome' },
  );
  let sim: SimBoard | undefined;
  let brokerUp = true;
  let appUp = true;
  t.after(async () => {
    await browser.close();
    await sim?.stop();
    if (appUp) await app.close();
    await fan.close();
    if (brokerUp) await broker.close();
    proxy.closeAllConnections();
    proxy.close();
  });

  const page = await browser.newPage({ viewport: { width: 390, height: 844 } });
  await page.goto(`http://127.0.0.1:${port}/`);
  // Nothing stored yet: the offline screen is the plain one.
  assert.deepEqual(await screen(page, 'Placa offline'), { last: null, off: 3 });

  sim = new SimBoard({ url: broker.url, deadTimeMs: 50 });
  await screen(page, 'Desligado');
  await page.getByRole('button', { name: 'Velocidade 2' }).click();
  assert.deepEqual(await screen(page, 'Velocidade 2'), { last: null, off: 0 });
  await page.evaluate(() => navigator.serviceWorker.ready);

  await sim.stop();
  sim = undefined;
  const board = await screen(page, 'Placa offline');
  assert.match(board.last!, OLD);
  assert.equal(board.off, 3);

  await broker.close();
  brokerUp = false;
  await page.getByText('O servidor perdeu o broker MQTT').waitFor();
  assert.deepEqual(await screen(page, 'Sem conexão'), board);

  await app.close();
  appUp = false;
  await page.getByText('Não alcanço o servidor').waitFor();
  assert.deepEqual(await screen(page, 'Sem conexão'), board);

  await page.reload();
  await page.getByText('Não alcanço o servidor').waitFor();
  assert.deepEqual(await screen(page, 'Sem conexão'), board);

  // A proxy in front of a stopped server answers 502: the cached page must still open.
  proxy.listen(port, '127.0.0.1');
  await once(proxy, 'listening');
  await page.reload();
  await page.getByText('Não alcanço o servidor').waitFor();
  assert.deepEqual(await screen(page, 'Sem conexão'), board);
});

test('the servo buttons move the arm, and the calibration is saved on the board', async (t) => {
  const broker = await startBroker();
  const fan = new Fan({ url: broker.url });
  const app = createApp({ fan });
  app.server.listen(0, '127.0.0.1');
  await once(app.server, 'listening');
  const browser = await chromium.launch(
    process.env.CHROME_PATH ? { executablePath: process.env.CHROME_PATH } : { channel: 'chrome' },
  );
  const sim = new SimBoard({ url: broker.url, deadTimeMs: 50 });
  t.after(async () => {
    await browser.close();
    await sim.stop();
    await app.close();
    await fan.close();
    await broker.close();
  });
  const page = await browser.newPage({ viewport: { width: 390, height: 844 } });
  await page.goto(`http://127.0.0.1:${(app.server.address() as AddressInfo).port}/`);

  const sides = page.getByRole('group', { name: 'Mover o servo' });
  await page.getByText('No meio').waitFor();
  await sides.getByRole('button', { name: 'Subir' }).click();
  await page.getByText('Em cima').waitFor();
  assert.equal(await sides.getByRole('button', { name: 'Subir' }).getAttribute('aria-pressed'), 'true');
  assert.deepEqual([sim.arm, sim.speed], ['up', 0]);

  await page.getByRole('button', { name: 'Ajustar' }).click();
  const dialog = page.getByRole('dialog');
  await dialog.getByLabel('Quanto desce').fill('25');
  await dialog.getByLabel('Inverter os lados').check();
  await dialog.getByText('Ainda não salvo.').waitFor();
  await dialog.getByRole('button', { name: 'Salvar na placa' }).click();
  await dialog.getByText('Salvo na placa.').waitFor();
  assert.deepEqual(sim.calibration, { center: 0, up: 15, down: 25, reverse: true, hold: false });
  await dialog.getByRole('button', { name: 'Descer' }).click();
  await dialog.locator('[data-arm="down"][aria-pressed="true"]').waitFor();
  assert.equal(sim.arm, 'down');
  await dialog.getByRole('button', { name: 'Fechar' }).click();
  await page.getByText('Embaixo').waitFor();

  await sim.stop();
  await page.getByRole('heading', { name: 'Placa offline' }).waitFor();
  assert.equal(await page.locator('.sides button:disabled').count(), 2);
});
