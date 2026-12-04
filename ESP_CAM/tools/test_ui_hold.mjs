// Node test for src/www/js/hold.js (контроллер удержания движения): фейковый fetch/request и таймеры.
// Запуск: node tools/test_ui_hold.mjs
import { createRequire } from 'node:module';
import { fileURLToPath } from 'node:url';
import path from 'node:path';
import assert from 'node:assert/strict';

const require = createRequire(import.meta.url);
const here = path.dirname(fileURLToPath(import.meta.url));
const { createHoldController } = require(path.join(here, '..', 'src', 'www', 'js', 'hold.js'));

const flush = () => new Promise((r) => setImmediate(r));

/** Фейковые таймеры: setInterval с ручным продвижением времени. */
function makeClock() {
  let now = 0;
  let nextId = 1;
  const ivs = new Map();
  return {
    setInterval(fn, ms) { const id = nextId++; ivs.set(id, { fn, ms, next: now + ms }); return id; },
    clearInterval(id) { ivs.delete(id); },
    active() { return ivs.size; },
    advance(ms) {
      const end = now + ms;
      for (;;) {
        let best = null;
        for (const iv of ivs.values()) if (iv.next <= end && (!best || iv.next < best.next)) best = iv;
        if (!best) break;
        now = best.next;
        best.next += best.ms;
        best.fn();
      }
      now = end;
    },
  };
}

/** Фейковый транспорт: запросы повисают, пока тест не ответит. Фиксирует перекрытие. */
function makeNet() {
  const calls = [];
  let pending = 0;
  let overlap = false;
  const net = {
    calls,
    request(method, p, body) {
      if (pending > 0) overlap = true;
      pending++;
      return new Promise((resolve) => {
        const c = { method, path: p, body, resolve: (res) => { pending--; resolve(res); } };
        calls.push(c);
      });
    },
    get overlap() { return overlap; },
    get pending() { return pending; },
    motions() { return calls.filter((c) => c.path === '/api/motion'); },
    stops() { return calls.filter((c) => c.path === '/api/motion/stop'); },
    async ok(i) { calls[i].resolve({ ok: true, data: {} }); await flush(); },
    async fail(i) { calls[i].resolve({ ok: false, error: { code: 'device_io', message: 'x' } }); await flush(); },
  };
  return net;
}

function setup(rate = 60) {
  const clock = makeClock();
  const net = makeNet();
  const errors = [];
  let idle = 0;
  let curRate = rate;
  const ctl = createHoldController({
    request: net.request,
    getRate: () => curRate,
    onError: (r) => errors.push(r),
    onIdle: () => { idle++; },
    setInterval: clock.setInterval,
    clearInterval: clock.clearInterval,
  });
  return { clock, net, ctl, errors, idleCount: () => idle, setRate: (r) => { curRate = r; } };
}

const tests = [];
const test = (name, fn) => tests.push([name, fn]);

test('нажатие шлёт motion сразу, повтор каждые ~250 мс', async () => {
  const { clock, net, ctl } = setup(60);
  ctl.press('pan', 1);
  assert.equal(net.motions().length, 1);
  assert.deepEqual(net.motions()[0].body, { pan: 60 });
  await net.ok(0);
  clock.advance(250);
  assert.equal(net.motions().length, 2);
  await net.ok(1);
  clock.advance(250);
  assert.equal(net.motions().length, 3);
  assert.equal(net.stops().length, 0);
  assert.equal(net.overlap, false);
});

test('нет параллельных запросов; пропущенный тик догоняется сразу после ответа', async () => {
  const { clock, net, ctl } = setup(40);
  ctl.press('tilt', -1);
  assert.deepEqual(net.motions()[0].body, { tilt: -40 });
  clock.advance(1000); // запрос ещё висит
  assert.equal(net.calls.length, 1);
  await net.ok(0);
  assert.equal(net.calls.length, 2); // повтор сразу после завершения
  assert.equal(net.overlap, false);
  await net.ok(1);
});

test('release → ровно один stop после последнего motion (motion в полёте)', async () => {
  const { clock, net, ctl, idleCount } = setup();
  ctl.press('zoom', 1);
  clock.advance(100);
  ctl.release('zoom'); // motion ещё в полёте
  assert.equal(net.stops().length, 0);
  assert.equal(clock.active(), 0);
  await net.ok(0);
  assert.equal(net.stops().length, 1);
  assert.equal(net.calls[1].path, '/api/motion/stop');
  ctl.release('zoom'); // повторный release — ничего
  clock.advance(2000);
  await net.ok(1);
  assert.equal(net.stops().length, 1);
  assert.equal(net.motions().length, 1);
  assert.equal(idleCount(), 1);
  assert.equal(net.overlap, false);
});

test('release после завершённого motion → stop сразу, один', async () => {
  const { net, ctl } = setup();
  ctl.press('focus', -1);
  await net.ok(0);
  ctl.release('focus');
  assert.equal(net.stops().length, 1);
  await net.ok(1);
  assert.equal(net.stops().length, 1);
});

test('ошибка motion → повторы прекращены, один stop, onError', async () => {
  const { clock, net, ctl, errors } = setup();
  ctl.press('pan', -1);
  await net.fail(0);
  assert.equal(errors.length, 1);
  assert.equal(net.stops().length, 1);
  clock.advance(3000);
  assert.equal(net.motions().length, 1);
  await net.ok(1);
  ctl.release('pan'); // кнопка отпущена после ошибки — доп. stop не нужен
  clock.advance(1000);
  assert.equal(net.stops().length, 1);
  assert.equal(net.motions().length, 1);
});

test('две оси → один запрос с обеими и знаками', async () => {
  const { net, ctl } = setup(50);
  ctl.press('pan', 1);
  ctl.press('tilt', -1); // первый запрос ещё в полёте
  assert.equal(net.calls.length, 1);
  await net.ok(0);
  assert.equal(net.calls.length, 2);
  assert.deepEqual(net.calls[1].body, { pan: 50, tilt: -50 });
  assert.equal(net.overlap, false);
});

test('две оси, отпускание одной → её 0 в следующем запросе; последняя → stop', async () => {
  const { clock, net, ctl } = setup(30);
  ctl.press('pan', -1);
  await net.ok(0);
  ctl.press('zoom', 1);
  assert.deepEqual(net.calls[1].body, { pan: -30, zoom: 30 });
  await net.ok(1);
  ctl.release('pan');
  assert.deepEqual(net.calls[2].body, { zoom: 30, pan: 0 });
  await net.ok(2);
  clock.advance(250);
  assert.deepEqual(net.calls[3].body, { zoom: 30 }); // 0 уходит один раз
  await net.ok(3);
  ctl.release('zoom');
  assert.equal(net.stops().length, 1);
  assert.equal(net.calls[4].path, '/api/motion/stop');
  await net.ok(4);
  assert.equal(net.stops().length, 1);
});

test('скорость берётся из слайдера на момент запроса', async () => {
  const { clock, net, ctl, setRate } = setup(20);
  ctl.press('pan', 1);
  await net.ok(0);
  setRate(75);
  clock.advance(250);
  assert.deepEqual(net.calls[1].body, { pan: 75 });
});

test('releaseAll (blur/hidden): все оси, один stop; пустой вызов без force ничего не шлёт', async () => {
  const { net, ctl } = setup();
  ctl.releaseAll(false);
  assert.equal(net.calls.length, 0);
  ctl.press('pan', 1);
  ctl.press('tilt', 1);
  await net.ok(0);
  await net.ok(1);
  ctl.releaseAll(false);
  assert.equal(net.stops().length, 1);
  await net.ok(2);
  assert.equal(net.stops().length, 1);
});

test('кнопка Stop (force): stop даже без удержания, строго после motion в полёте', async () => {
  const { net, ctl } = setup();
  ctl.releaseAll(true);
  assert.equal(net.stops().length, 1);
  await net.ok(0);
  ctl.press('focus', 1);
  ctl.releaseAll(true);
  assert.equal(net.stops().length, 1); // новый stop ждёт motion в полёте
  await net.ok(1);
  assert.equal(net.calls[2].path, '/api/motion/stop');
  assert.equal(net.stops().length, 2);
  assert.equal(net.overlap, false);
});

test('нажатие во время stop ждёт его завершения', async () => {
  const { net, ctl } = setup();
  ctl.press('pan', 1);
  await net.ok(0);
  ctl.release('pan');
  ctl.press('pan', 1); // stop в полёте
  assert.equal(net.calls.length, 2);
  await net.ok(1);
  assert.equal(net.calls.length, 3);
  assert.equal(net.calls[2].path, '/api/motion');
  assert.equal(net.overlap, false);
});

test('новое нажатие не отменяет ожидающий STOP после pointer cancel', async () => {
  const { net, ctl } = setup();
  ctl.press('pan', 1);
  ctl.release('pan');
  ctl.press('tilt', -1);
  await net.ok(0);
  assert.equal(net.calls[1].path, '/api/motion/stop');
  await net.ok(1);
  assert.deepEqual(net.calls[2].body, { tilt: -60 });
  assert.equal(net.overlap, false);
});

test('timeout motion прекращает удержание и отправляет STOP', async () => {
  const { clock, net, ctl } = setup();
  ctl.press('pan', 1);
  ctl.releaseAll(true);
  ctl.press('tilt', -1);
  net.calls[0].resolve({ ok: false, error: { code: 'timeout' } });
  await flush();
  assert.equal(net.calls[1].path, '/api/motion/stop');
  await net.ok(1);
  clock.advance(1000);
  assert.equal(net.calls.length, 2);
  assert.equal(ctl.isHeld('tilt'), false);
});

test('ошибка STOP отменяет ожидающее движение, повторное нажатие сначала повторяет STOP', async () => {
  const { clock, net, ctl } = setup();
  ctl.press('pan', 1);
  await net.ok(0);
  ctl.releaseAll(true);
  ctl.press('zoom', 1);
  await net.fail(1);
  clock.advance(1000);
  assert.equal(ctl.isHeld('zoom'), false);
  assert.equal(net.calls.length, 2);
  ctl.press('tilt', -1);
  assert.equal(net.calls[2].path, '/api/motion/stop');
  await net.ok(2);
  assert.deepEqual(net.calls[3].body, { tilt: -60 });
});

test('ошибка stop → onError, без повторных stop', async () => {
  const { net, ctl, errors } = setup();
  ctl.press('pan', 1);
  await net.ok(0);
  ctl.release('pan');
  await net.fail(1);
  assert.equal(errors.length, 1);
  assert.equal(net.stops().length, 1);
});

let failed = 0;
for (const [name, fn] of tests) {
  try {
    await fn();
    console.log('PASS ' + name);
  } catch (e) {
    failed++;
    console.log('FAIL ' + name + ': ' + (e && e.message));
  }
}
if (failed) {
  console.log(failed + ' failed');
  process.exit(1);
}
console.log('all passed');
