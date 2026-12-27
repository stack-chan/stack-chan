import assert from 'node:assert/strict'
import { registerHooks } from 'node:module'
import test from 'node:test'
import { musePttConversation } from '../voice-call.js'

const aliases = new Map([
  ['timer', 'testing/fakes/timer.ts'],
  ['domain-values', 'util/domain-values.ts'],
  ['stackchan/voice/scope', 'voice/scope.ts'],
])
const hooks = registerHooks({
  resolve(name, context, next) {
    if (!aliases.has(name)) return next(name, context)
    return { shortCircuit: true, url: new URL('../../' + aliases.get(name), import.meta.url).href }
  },
})
const { createConversationPipeline } = await import('../../voice/pipeline.ts')
const { bindAudioRuntime } = await import('../../voice/runtime.ts')
const { createPcmSource, createPcmSink, mono, pcmMedia } = await import('../../voice/media.ts')
hooks.deregister()

test('press, release, interrupt, disconnect, failed dial and redial share the audio runtime', async () => {
  let reserved = false
  let mic = false
  let rejectCapture = false
  let ends = 0
  let callbacks
  const heard = []
  const edges = []
  const output = {
    budget: { maxBufferedBytes: 24000, maxBufferedMs: 250 },
    begin(id) {
      return { id }
    },
    async fence() {
      return []
    },
    async finish(outputId) {
      return { outputId, state: 'played' }
    },
  }
  const runtime = bindAudioRuntime(
    {
      acquireExclusive() {
        assert.equal(reserved, false)
        reserved = true
        return () => {
          reserved = false
        }
      },
    },
    () => ({
      input: {},
      output,
      media: {
        async connect(source, sink) {
          if (rejectCapture) throw new Error('capture failed')
          if (sink.id) heard.push(source)
          const stream = Promise.withResolvers()
          if (source === 'new') stream.resolve()
          return { done: stream.promise, close: stream.resolve }
        },
      },
      async setInputEnabled(value) {
        mic = value
      },
      async close() {
        mic = false
      },
    }),
    () => ({ output, async close() {} }),
  )
  function dial(options) {
    callbacks = options
    return {
      id: 'call',
      input: {},
      setTalking(value) {
        edges.push(value)
      },
      end() {
        ends++
      },
    }
  }
  const remote = Promise.withResolvers()
  const confirmations = []
  const backend = (start) => musePttConversation(start, (result) => confirmations.push(result))
  const pipeline = (conversation = backend(dial)) =>
    createConversationPipeline({
      microphone: runtime.microphone,
      speaker: runtime.speaker,
      conversation,
    })
  const first = pipeline()
  await first.start()
  assert.ok(mic)
  await first.setMicrophoneMuted(true)
  assert.ok(!mic)
  const old = callbacks.reply(callbacks.press, 'old')
  await first.setMicrophoneMuted(false)
  await old
  await first.setMicrophoneMuted(true)
  await callbacks.reply(callbacks.press, 'late')
  await callbacks.reply(callbacks.press + 1, 'new')
  assert.deepEqual(heard, ['old', 'new'])
  assert.deepEqual(edges, [false, true, false])
  callbacks.ended()
  await new Promise(setImmediate)
  assert.equal(reserved, false)
  assert.equal(ends, 1)
  const offline = pipeline(
    backend(() => {
      throw new Error('offline')
    }),
  )
  await assert.rejects(offline.start(), /offline/)
  assert.equal(reserved, false)
  rejectCapture = true
  await assert.rejects(pipeline().start(), /capture failed/)
  rejectCapture = false
  assert.equal(ends, 2)
  assert.equal(reserved, false)
  const reusable = backend((options) => ({
    ...dial(options),
    end() {
      ends++
      return remote.promise
    },
  }))
  const next = pipeline(reusable)
  await next.start()
  await Promise.all([next.close(), next.close()])
  assert.equal(ends, 3)
  assert.equal(mic, false)
  assert.equal(reserved, false)
  assert.ok(!confirmations.includes('confirmed'))
  await assert.rejects(pipeline(reusable).start(), { code: 'device_busy' })
  assert.equal(reserved, false)
  remote.resolve('confirmed')
  await new Promise(setImmediate)
  assert.equal(confirmations.at(-1), 'confirmed')
  const playback = await runtime.acquirePlayback(runtime.speaker, [], { signal: new AbortController().signal })
  await playback.close()
  const redial = pipeline(reusable)
  await redial.start()
  assert.equal(mic, true)
  await redial.close()
  assert.equal(ends, 4)
  assert.equal(reserved, false)
})

test('Host drops queued PCM during drain and ignores late callbacks from the old press', async () => {
  const format = mono(16000)
  const events = []
  const queue = []
  const drains = []
  let callbacks
  const conversation = musePttConversation((options) => {
    callbacks = options
    return { id: 'ptt', input: createPcmSink(format, () => {}), setTalking() {}, end() {} }
  })
  const session = await conversation.open({
    signal: new AbortController().signal,
    onEvent: (event) => events.push(event),
    media: {
      input: createPcmSource(format).output,
      media: pcmMedia,
      output: {
        budget: { maxBufferedBytes: 24000, maxBufferedMs: 250 },
        begin() {
          return createPcmSink(format, (bytes) => {
            queue.push(bytes[0])
          })
        },
        async fence() {
          queue.length = 0
          return []
        },
        finish() {
          const drain = Promise.withResolvers()
          drains.push(drain)
          return drain.promise
        },
      },
    },
  })
  async function speak() {
    await session.setInputEnabled(true)
    await session.setInputEnabled(false)
  }
  await speak()
  const old = createPcmSource(format)
  const playing = callbacks.reply(1, old.output)
  await old.push(Uint8Array.of(1, 0))
  old.end()
  await new Promise(setImmediate)
  assert.equal(drains.length, 1)
  assert.equal(events.at(-1).type, 'turn.started')
  assert.deepEqual(queue, [1])
  await speak()
  assert.deepEqual(queue, [])
  drains[0].resolve({ state: 'played' })
  await playing
  assert.equal(events.filter((e) => e.type === 'output.playback').length, 0)
  const fresh = createPcmSource(format)
  const current = callbacks.reply(2, fresh.output)
  await fresh.push(Uint8Array.of(2, 0))
  await callbacks.flush(1)
  assert.deepEqual(queue, [2])
  await callbacks.flush(2)
  assert.deepEqual(queue, [])
  await current
  const replacement = createPcmSource(format)
  const last = callbacks.reply(2, replacement.output)
  await replacement.push(Uint8Array.of(3, 0))
  replacement.end()
  await new Promise(setImmediate)
  drains[1].resolve({ state: 'played' })
  await last
  assert.deepEqual(
    events.filter((e) => e.type === 'turn.ended').map((e) => e.status),
    ['interrupted', 'completed'],
  )
  await session.close()
})
