// Node test for the browser NDJSON consumer with a mocked HTTP response.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { runInNewContext } from 'node:vm';

const app = readFileSync(new URL('../src/www/js/app.js', import.meta.url), 'utf8');
const start = app.indexOf('async function streamCameraValues(');
const end = app.indexOf('async function loadCamParamsScope(', start);
assert.ok(start >= 0 && end > start);
const consume = app.slice(start, end) + '\nstreamCameraValues({}, { flash: true })';
const opening = '{"event":"start","scope":"full","camera":"e650"}\n';
const sample = '{"event":"sample","name":"shutter","value":"1/50"}\n';
const closing = '{"event":"end","complete":true}\n';

async function run(chunks, { abort = false, fail = false } = {}) {
  const notes = [];
  const samples = [];
  let flashed = false;
  const queued = chunks.slice();
  const response = new ReadableStream({
    pull(controller) {
      if (queued.length) controller.enqueue(new TextEncoder().encode(queued.shift()));
      else if (fail) controller.error(new TypeError('network'));
      else controller.close();
    },
  });
  const window = {};
  const out = await runInNewContext(consume, {
    AbortController, TextDecoder, window,
    abortCamParams() {},
    apiStream() {
      if (abort) window._camParamsAbort.abort();
      return { r: { body: response } };
    },
    applyCamValue(name, value) { samples.push([name, value]); },
    noteShow(message, kind) { notes.push({ message, kind }); },
    flashGotAll() { flashed = true; },
    updateCamDeps() {},
    $() { return null; },
  });
  return { out, notes, samples, flashed };
}

const full = await run([opening + sample.slice(0, 9), sample.slice(9) + closing]);
assert.equal(full.out.ok, true);
assert.equal(full.flashed, true);
assert.deepEqual(full.samples, [['shutter', '1/50']]);

const errors = await run([opening + '{"event":"sample","name":"gain_step","error":"device_timeout"}\n' + closing]);
assert.equal(errors.out.complete, true);
assert.equal(errors.out.ok, false);
assert.equal(errors.out.sampleErrors, 1);
assert.equal(errors.flashed, false);

const partial = await run([opening + sample + '{"event":"end","complete":false,"reason":"device_io"}\n']);
assert.equal(partial.out.ok, false);
assert.equal(partial.out.reason, 'device_io');
assert.equal(partial.flashed, false);

const truncated = await run([opening + sample]);
assert.equal(truncated.out.ok, false);
assert.equal(truncated.out.reason, 'truncated_stream');
assert.equal(truncated.notes[0].kind, 'err');
const dropped = await run([opening + sample], { fail: true });
assert.equal(dropped.out.reason, 'truncated_stream');

for (const malformed of [opening + '{broken}\n' + closing, opening + closing + sample, closing]) {
  const bad = await run([malformed]);
  assert.equal(bad.out.ok, false);
  assert.equal(bad.out.complete, false);
  assert.equal(bad.out.reason, 'invalid_stream');
  assert.equal(bad.flashed, false);
}

const aborted = await run([opening], { abort: true });
assert.equal(aborted.out.aborted, true);
assert.equal(aborted.out.ok, false);
assert.equal(aborted.notes.length, 0);
console.log('camera NDJSON checks passed');
