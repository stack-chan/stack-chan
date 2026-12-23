import assert from 'node:assert/strict'
import { registerHooks } from 'node:module'
import test from 'node:test'

const files = new Map([
  ['muse-voice-buffers', '../voice-buffers.js'],
  ['muse-session-id', '../session-id.js'],
  ['muse-voice-call', '../voice-call.js'],
  ['stackchan/voice/media', '../../voice/media.ts'],
  ['stackchan/voice/scope', '../../voice/scope.ts'],
  ['stackchan/voice/levels', '../../voice/levels.ts'],
])
const fakes = {
  worker:
    'export default class {constructor(){globalThis.watch.notify=state=>this.onmessage(state)} postMessage(msg){globalThis.self.onmessage(msg)} terminate(){globalThis.watch.terminated=true}}',
  'muse-pairing-native':
    'export class AccountSession {static restore(){return {connectApproved:async()=>({prepared:true}),close(){}}}}',
  'muse-account-native': `export default class {
      constructor() {globalThis.watch.opened?.()}
      receiveVoice(packet){return globalThis.watch.accept(packet)}
      pollVoice(){return globalThis.watch.packets.shift()}
      start(){}
      handshake(){}
      voiceRequest(stream,id){globalThis.watch.dial?.(stream,id)}
      endCall(stream,body){globalThis.watch.hangup(stream,body)}
      close(){}
    }`,
  'muse-ptt-core':
    'export default class { constructor(){return {endBody:()=>new ArrayBuffer(0), ...globalThis.watch.core}} }',
  'embedded:io/audio/out': 'export default class { constructor(options){return globalThis.watch.driver(options)} }',
  rng: 'export default {get: n => new ArrayBuffer(n)}',
  timer: 'export default { repeat(fn){globalThis.watch.timers.push(fn);return fn}, clear(){} }',
  'text/decoder': 'export default TextDecoder',
}
const hooks = registerHooks({
  resolve(name, context, next) {
    if (files.has(name)) return next(new URL(files.get(name), import.meta.url).href, context)
    if (Object.hasOwn(fakes, name)) return next('data:text/javascript,' + encodeURIComponent(fakes[name]), context)
    return next(name, context)
  },
})
const { createMuseLive, createLiveAccount } = await import('../live.js')
const { createPcmSink, createPcmSource, mono, pcmMedia } = await import('../../voice/media.ts')
const { openOutput } = await import('../../../platforms/m5stack_stopwatch/stopwatch-output.js')
let workerId = 0
test.after(() => {
  hooks.deregister()
  delete globalThis.self
})

async function prepare(recovery) {
  globalThis.self = {}
  await import(`../voice-worker.js?${++workerId}`)
  const account = createLiveAccount(recovery)
  const timers = []
  globalThis.watch.timers = timers
  globalThis.watch.tick = () => {
    timers[0]?.()
    timers[1]?.()
  }
  self.postMessage = (state) => globalThis.watch.notify(state)
  await account.connectApproved()
  return account
}

test('queued Muse speech keeps the StopWatch fed across delayed JS timer ticks', async () => {
  let now = 0
  let queued = 0
  let sent = 0
  let supply
  const buffers = new Set()
  const format = mono(16000)
  const watch = {
    packets: [1, new ArrayBuffer(1)],
    core: {
      begin() {},
      poll() {},
      send() {},
      talk() {},
      close() {},
      hangup: () => 64,
      read(buffer) {
        if (!queued) return
        const n = Math.min(1280, queued, buffer.byteLength)
        queued -= n
        buffers.add(buffer)
        buffer.fill(1, 0, n)
        return n
      },
    },
    driver(options) {
      return {
        start() {
          options.onWritable(4092 * 5)
        },
        write(bytes) {
          sent += bytes.length
          queueMicrotask(() => options.onWritable(4092 * 5))
        },
        close() {},
      }
    },
  }
  globalThis.watch = watch
  let driver
  const output = {
    budget: { maxBufferedBytes: 49152, maxBufferedMs: 1000 },
    begin() {
      driver = openOutput(
        16000,
        1,
        24000,
        undefined,
        {
          now: () => now,
          emit() {},
          emitSupply: (values) => {
            supply = values
          },
        },
        { setTimer: () => 1, clearTimer() {} },
      )
      return createPcmSink(format, (bytes) => driver.write(bytes))
    },
    async fence() {
      driver?.close()
      return []
    },
  }
  const session = await createMuseLive(
    await prepare(),
    'device',
    () => {},
    () => {},
  ).open({
    media: { input: createPcmSource(format).output, output, media: pcmMedia },
    signal: new AbortController().signal,
    onEvent() {},
  })
  await session.setInputEnabled(true)
  watch.tick()
  await session.setInputEnabled(false)
  // A burst every 60 ms, with 200 ms already waiting in the native queue.
  queued = 6400
  for (now = 0; now < 3000; now += 60) {
    queued += 60 * 32
    watch.tick()
    await new Promise(setImmediate)
  }
  await session.close()
  watch.timers[0]()
  assert.ok(watch.terminated)
  delete globalThis.watch
  assert.equal(supply[2], 0, 'speaker ran out of queued audio for ' + supply[3] + ' ms')
  assert.equal(supply[3], 0)
  assert.ok(sent >= 3000 * 32)
  assert.ok(buffers.size > 0 && buffers.size <= 12)
})

test('remote flush cancels a blocked speaker write before accepting replacement PCM', async (t) => {
  const format = mono(16000)
  const blocked = Promise.withResolvers()
  const writes = []
  let sample = 1
  globalThis.watch = {
    packets: [1, new ArrayBuffer(1)],
    accept() {
      sample = 2
      return 16
    },
    core: {
      begin() {},
      poll() {},
      send() {},
      talk() {},
      close() {},
      hangup: () => 64,
      read(buffer) {
        if (!sample) return
        buffer[0] = sample
        sample = 0
        return 2
      },
    },
  }
  t.after(() => {
    delete globalThis.watch
  })
  const output = {
    budget: { maxBufferedBytes: 49152, maxBufferedMs: 1000 },
    begin() {
      return createPcmSink(format, (bytes) => {
        writes.push(bytes[0])
        if (bytes[0] === 1) return blocked.promise
      })
    },
    async fence() {
      if (writes.length) blocked.resolve()
      return []
    },
  }
  const session = await createMuseLive(
    await prepare(),
    'device',
    () => {},
    () => {},
  ).open({
    media: { input: createPcmSource(format).output, output, media: pcmMedia },
    signal: new AbortController().signal,
    onEvent() {},
  })
  await session.setInputEnabled(true)
  await session.setInputEnabled(false)
  watch.tick()
  await new Promise(setImmediate)
  assert.deepEqual(writes, [1])
  watch.packets.push(new ArrayBuffer(1))
  watch.tick()
  await new Promise(setImmediate)
  watch.tick()
  await new Promise(setImmediate)
  assert.deepEqual(writes, [1, 2])
  await session.close()
  watch.tick()
})

test('three replies drain before turn end on a single polled call', async (t) => {
  t.mock.timers.enable({ apis: ['Date'], now: 1 })
  const format = mono(16000)
  const events = []
  const played = []
  const packets = [1, new ArrayBuffer(1)]
  let calls = 0
  let pcm
  let done = false
  let drain
  globalThis.watch = {
    packets,
    accept(packet) {
      pcm = new Uint8Array(packet)
      done = true
      if (pcm[0] === 5) return 16
    },
    core: {
      begin() {
        calls++
      },
      poll() {},
      send() {},
      talk() {},
      close() {},
      hangup: () => 64,
      read(buffer) {
        if (pcm) {
          buffer.set(pcm)
          const size = pcm.length
          pcm = undefined
          return size
        }
        if (done) {
          done = false
          return null
        }
      },
    },
  }
  t.after(() => {
    delete globalThis.watch
  })
  const output = {
    budget: { maxBufferedBytes: 49152, maxBufferedMs: 1000 },
    begin() {
      return createPcmSink(format, (bytes) => {
        played.push(bytes[0])
      })
    },
    async fence() {
      return []
    },
    async finish(outputId) {
      await drain.promise
      return { outputId, state: 'played' }
    },
  }
  const session = await createMuseLive(
    await prepare(),
    'device',
    () => {},
    () => {},
  ).open({
    media: { input: createPcmSource(format).output, output, media: pcmMedia },
    signal: new AbortController().signal,
    onEvent(event) {
      if (event.type === 'turn.ended') events.push(event.status)
    },
  })
  for (let i = 1; i <= 3; i++) {
    drain = Promise.withResolvers()
    await session.setInputEnabled(true)
    watch.tick()
    await session.setInputEnabled(false)
    packets.push(new Uint8Array([i, 0]).buffer)
    watch.tick()
    await new Promise(setImmediate)
    t.mock.timers.tick(350)
    watch.tick()
    await new Promise(setImmediate)
    assert.equal(events.length, i - 1)
    if (i === 3) {
      // The SDK accepts same-response tail audio even after response.done.
      packets.push(new Uint8Array([4, 0]).buffer)
      watch.tick()
      await new Promise(setImmediate)
      assert.deepEqual(played, [1, 2, 3])
    }
    drain.resolve()
    await new Promise(setImmediate)
    assert.equal(events.length, i)
  }
  watch.tick()
  await new Promise(setImmediate)
  t.mock.timers.tick(350)
  watch.tick()
  await new Promise(setImmediate)
  assert.deepEqual(played, [1, 2, 3, 4])
  assert.equal(events.length, 4)
  // Replacing a continuation flushes the speaker, not the current press.
  packets.push(new Uint8Array([5, 0]).buffer)
  for (let i = 0; i < 4; i++) {
    watch.tick()
    await new Promise(setImmediate)
    t.mock.timers.tick(350)
  }
  assert.deepEqual(played, [1, 2, 3, 4, 5])
  assert.equal(events.length, 5)
  await session.close()
  watch.timers[0]()
  assert.ok(watch.terminated)
  assert.equal(calls, 1)
  assert.ok(events.every((status) => status === 'completed'))
})

test('redial settles the old call first, keeps it on timeout and isolates its acknowledgement', async (t) => {
  t.mock.timers.enable({ apis: ['Date'], now: 100 })
  const { voiceBuffers } = await import('../voice-buffers.js')
  const recovery = {}
  const requests = []
  const previous = Uint8Array.of(42).buffer
  globalThis.watch = {
    core: {
      begin() {},
      endBody: () => previous,
      poll() {},
      send() {},
      close() {},
      hangup: () => 1,
      ack: () => 64,
    },
    dial: (stream, id) => requests.push([stream, id]),
    hangup: (stream, body) => requests.push([stream, new Uint8Array(body)[0]]),
    accept: (frame) => frame,
  }
  t.after(() => {
    delete globalThis.watch
  })
  async function dial(id) {
    const channel = voiceBuffers()
    channel.talk(1, true)
    watch.packets = [1, new ArrayBuffer(1)]
    const account = await prepare(recovery)
    const end = account.start({ id, deviceId: 'device', shared: channel.shared }, () => {})
    watch.tick()
    return { channel, end }
  }
  const first = await dial('old')
  watch.packets.push(3)
  watch.tick()
  assert.equal(await first.end, 'unknown')
  const timeout = await dial('timeout')
  t.mock.timers.tick(3100)
  watch.tick()
  assert.equal(await timeout.end, 'unknown')
  const next = await dial('new')
  assert.deepEqual(requests, [
    [1, 'old'],
    [1, 42],
    [1, 42],
  ])
  const ok = { kind: 2, status: 200, body: new TextEncoder().encode('{"ok":true}').buffer, end: true }
  watch.packets.push({ ...ok, stream: 1 })
  watch.tick()
  assert.deepEqual(requests.at(-1), [3, 'new'])
  next.channel.stop()
  watch.packets.push({ ...ok, stream: 5 })
  watch.tick()
  assert.equal(await next.end, 'confirmed')
  assert.deepEqual(requests.at(-1), [5, 42])
  assert.equal(recovery.pendingEnd, undefined)
})

for (const mode of ['retry', 'stop', 'limit']) {
  test('gateway rejection before admission: ' + mode, async (t) => {
    t.mock.timers.enable({ apis: ['Date'], now: 100 })
    let opened = 0
    let admitted = 0
    const { voiceBuffers } = await import('../voice-buffers.js')
    const channel = voiceBuffers()
    channel.talk(1, true)
    globalThis.watch = {
      opened() {
        opened++
      },
      packets: mode === 'retry' ? [4, 1, new ArrayBuffer(1), 4] : [4, 4, 4, 1],
      core: {
        begin() {
          admitted++
        },
        close() {},
        poll() {},
        send() {},
      },
    }
    t.after(() => {
      delete globalThis.watch
    })
    const account = await prepare()
    const end = account.start({ id: 'test', deviceId: 'device', shared: channel.shared }, () => {})
    watch.tick()
    assert.equal(opened, 1)
    if (mode === 'stop') channel.stop()
    for (let i = 0; i < 4; i++) {
      t.mock.timers.tick(1200)
      watch.tick()
    }
    assert.equal(await end, 'unknown')
    assert.equal(opened, mode === 'stop' ? 1 : mode === 'retry' ? 2 : 3)
    assert.equal(admitted, mode === 'retry' ? 1 : 0)
    assert.ok(watch.terminated)
  })
}
