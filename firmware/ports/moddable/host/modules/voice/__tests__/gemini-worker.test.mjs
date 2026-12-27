import assert from 'node:assert/strict'
import { registerHooks } from 'node:module'
import test from 'node:test'
import { setImmediate } from 'node:timers/promises'
import { createNativeSpeechTransport, geminiEndpoint } from '../gemini-native-transport.js'
import { runWorkerJob } from '../gemini-worker-bridge.js'

function workerFixture() {
  const workers = []
  const timers = new Set()
  const runtime = {
    spawn() {
      const worker = {
        messages: [],
        postMessage(message) {
          this.messages.push(message.type)
        },
        terminate() {
          this.terminated = true
        },
      }
      workers.push(worker)
      return worker
    },
    schedule(callback) {
      timers.add(callback)
      return callback
    },
    clear(callback) {
      timers.delete(callback)
    },
  }
  return { workers, timers, run: (signal) => runWorkerJob({ signal, sampleRate: 24000 }, {}, runtime) }
}

for (const release of ['worker acknowledgement', 'reaper deadline']) {
  test(`Gemini waits for the cancelled worker's ${release} before allocating the next ring`, async () => {
    const { workers, timers, run } = workerFixture()
    const first = new AbortController()
    const pending = run(first.signal)
    first.abort()
    await assert.rejects(pending, { name: 'AbortError' })
    assert.deepEqual(workers[0].messages, ['start', 'cancel'])
    const dropped = new AbortController()
    const waiting = run(dropped.signal)
    dropped.abort()
    const retry = run(new AbortController().signal)
    await setImmediate()
    assert.equal(workers.length, 1)
    if (release === 'worker acknowledgement') workers[0].onmessage({ type: 'error', code: 'cancelled' })
    else for (const expire of timers) expire()
    await assert.rejects(waiting, { name: 'AbortError' })
    await setImmediate()
    assert.equal(timers.size, 0)
    assert.equal(workers[0].terminated, true)
    assert.equal(workers.length, 2)
    assert.deepEqual(workers[1].messages, ['start'])
    workers[1].onmessage({ type: 'done' })
    await retry
    assert.equal(workers[1].terminated, true)
  })
}

test('Gemini waits for the previous native TLS task and never retries a submitted request', async () => {
  let attempts = 0
  let tick = 0
  let reason = 5
  const key = 'test-key-placeholder-12345'
  const bytes = new Uint8Array([1, 2, 3])
  const body = { read: () => [bytes], length: bytes.length }
  const controller = new AbortController()
  let cancel = false
  const request = createNativeSpeechTransport(geminiEndpoint, key, 1000, {
    Reader: class {
      constructor(_endpoint, _key, data) {
        ++attempts
        assert.deepEqual(data, bytes)
        if (attempts !== 3) throw new Error(`Speech native unavailable (${reason})`)
      }
      read() {
        return 0
      }
      close() {}
    },
    now: () => tick,
    pause(ms) {
      tick += ms
      if (cancel) controller.abort()
    },
  })
  const run = () => request(body, () => {}, controller)
  await run()
  assert.equal(attempts, 3)
  reason = 6
  await assert.rejects(run(), { code: 'provider_failed' })
  assert.equal(attempts, 4)
  reason = 5
  await assert.rejects(run(), { code: 'deadline_exceeded' })
  cancel = true
  await assert.rejects(run(), { name: 'AbortError' })
})

test('Gemini can be created with a key alone on a host without buffered audio', async () => {
  const stubs = {
    modules: 'export default {has: () => false}',
    timer: 'export default {}',
    worker: 'export default class {}',
    'gemini-worker-request': 'export function synthesize() {}',
    'gemini-worker-session': 'export function createGeminiWorkerTTS(options) { return options }',
  }
  const hooks = registerHooks({
    resolve(specifier, context, next) {
      if (stubs[specifier]) return next(`data:text/javascript,${encodeURIComponent(stubs[specifier])}`, context)
      if (specifier.startsWith('gemini-')) return next(new URL(`../${specifier}.js`, import.meta.url).href, context)
      return next(specifier, context)
    },
  })
  try {
    const { GeminiSpeechTTS } = await import('../gemini-worker-tts.js')
    const provider = GeminiSpeechTTS.create({ apiKey: 'test' })
    assert.equal(provider.endpoint, geminiEndpoint)
    assert.equal(provider.playback, undefined)
    assert.throws(() => GeminiSpeechTTS.create({ apiKey: 'test', endpoint: 'http://example.test' }), /HTTPS/)
  } finally {
    hooks.deregister()
  }
})
