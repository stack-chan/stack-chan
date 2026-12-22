import assert from 'node:assert/strict'
import { registerHooks } from 'node:module'
import test from 'node:test'
import { setImmediate } from 'node:timers/promises'
import { createBufferedPlayback } from '../buffered-playback.js'

const sources = {
  'domain-values': '../../util/domain-values.ts',
  'gemini-native-transport': '../gemini-native-transport.js',
  'gemini-worker-bridge': '../gemini-worker-bridge.js',
  'gemini-worker-request': '../gemini-worker-request.js',
  'gemini-worker-session': '../gemini-worker-session.js',
  modules: '../../testing/fakes/modules.ts',
  'voice-buffered-playback': '../buffered-playback.js',
  'stopwatch-resampled-output': '../../../platforms/m5stack_stopwatch/resampled-output.js',
  'pcm-resampler': '../../testing/fakes/pcm-resampler.ts',
  'gemini-worker-events': '../gemini-worker-events.js',
  timer: '../../testing/fakes/timer.ts',
}
const stubs = {
  'voice-buffered-pcm-page':
    'export { pcmLevel as measureLevel } from "stackchan/voice/levels"; export default class { constructor() { return globalThis.playbackTest.allocatePage() } }',
  'stopwatch-output':
    'export const minimumOutputBytes = 4092; export const openOutput = (...args) => globalThis.playbackTest.openOutput(...args)',
  worker: 'export default class {}',
  time: 'export default { ticks: 0 }',
}
registerHooks({
  resolve(specifier, context, next) {
    if (stubs[specifier]) return next(`data:text/javascript,${encodeURIComponent(stubs[specifier])}`, context)
    if (sources[specifier]) return next(new URL(sources[specifier], import.meta.url).href, context)
    if (specifier.startsWith('stackchan/voice/'))
      return next(new URL(`../${specifier.slice(16)}.ts`, import.meta.url).href, context)
    return next(specifier, context)
  },
})
const { createCascadedConversation, createPushToTalk } = await import('../cascaded.ts')
const { createAudioRuntime } = await import('../pcm-device.ts')
const { resetModules } = await import('../../testing/fakes/modules.ts')
const { GeminiSpeechTTS } = await import('../gemini-worker-tts.js')
const { createConversationPipeline } = await import('../pipeline.ts')

ArrayBuffer.fromString ??= (value) => new TextEncoder().encode(value).buffer
String.fromArrayBuffer ??= (buffer, offset, length) => new TextDecoder().decode(new Uint8Array(buffer, offset, length))
Uint8Array.fromBase64 ??= (value) => Uint8Array.from(Buffer.from(value, 'base64'))

const packet = (event) => new TextEncoder().encode(`data: ${JSON.stringify(event)}\n\n`)

function playbackHarness() {
  const pages = new Set()
  const opens = []
  const writes = []
  let closes = 0
  return {
    pages,
    opens,
    writes,
    closes: () => closes,
    allocatePage() {
      const data = new Uint8Array(16 * 1024)
      pages.add(data)
      return {
        put(buffer, offset, at, size) {
          assert.ok(pages.has(data))
          data.set(buffer.subarray(offset, offset + size), at)
        },
        get(buffer, offset, at, size) {
          assert.ok(pages.has(data))
          buffer.set(data.subarray(at, at + size), offset)
        },
        close() {
          assert.ok(pages.delete(data))
          data.fill(0)
        },
      }
    },
    openOutput(rate, volume) {
      opens.push({ rate, volume })
      return {
        write(bytes) {
          writes.push(bytes.slice())
        },
        drain() {},
        close() {
          closes++
        },
      }
    },
  }
}

class AudioIn {
  channels = 1
  sampleRate = 16000
  start() {}
  close() {}
}

async function installBufferedOutput() {
  resetModules({
    'audio-in': AudioIn,
    'stackchan/voice/buffered-pcm-output': await import('../../../platforms/m5stack_stopwatch/cascaded-output.js'),
  })
}

test('Gemini selects buffered playback only when the host supplies it', async () => {
  const { CascadedConversation, PushToTalk } = await import('../index-classic.ts')
  function conversation() {
    return CascadedConversation.create({
      stt: {},
      agent: {},
      tts: GeminiSpeechTTS.create({
        endpoint: 'https://generativelanguage.googleapis.com/v1beta/interactions',
        apiKey: 'test',
      }),
      turnDetector: PushToTalk.create().detector,
      voice: 'Leda',
    })
  }
  resetModules({})
  assert.equal(conversation().audio.playback, undefined)
  await installBufferedOutput()
  assert.equal(conversation().audio.playback, 'buffered')
})

test('an undersized MOD budget cannot silently drop buffered playback', async () => {
  await installBufferedOutput()
  const runtime = createAudioRuntime({ acquireExclusive: () => () => {} })
  const conversation = createCascadedConversation({
    stt: {},
    agent: {},
    voice: 'Leda',
    turnDetector: createPushToTalk().detector,
    tts: GeminiSpeechTTS.create({ apiKey: 'test' }),
  })
  const session = createConversationPipeline({
    microphone: runtime.microphone,
    speaker: runtime.speaker,
    conversation,
    mediaBudget: { maxBufferedMs: 250, maxBufferedBytes: 24000 },
  })
  await assert.rejects(session.start(), { code: 'resource_exhausted' })
})

test('buffered replies wait for every Gemini request and play exact joined PCM at most once', async () => {
  await installBufferedOutput()
  const chunks = [`はい。${'あ'.repeat(236)}。`, '続きです。']
  const cases = [{}, { failJob: 1, truncate: true }, { failJob: 2, truncate: true }, { failJob: 2, truncate: false }]
  for (const { failJob, truncate } of cases) {
    const harness = playbackHarness()
    globalThis.playbackTest = harness
    const supplied = Promise.withResolvers()
    const eof = Promise.withResolvers()
    const requests = []
    const terminal = packet({ event_type: 'interaction.completed', interaction: { status: 'completed' } })
    const tts = GeminiSpeechTTS.create({
      async request(body, feed) {
        const index = requests.push(JSON.parse(Buffer.concat([...body.read()]).toString()).input[0].content[0].text)
        const pcm = new Int16Array(9000).fill(index === 1 ? 100 : -100)
        const speech = packet({
          event_type: 'step.delta',
          delta: {
            type: 'audio',
            mime_type: 'audio/l16;rate=24000;channels=1',
            data: Buffer.from(pcm.buffer).toString('base64'),
          },
        })

        await feed(speech)
        if (index !== failJob || truncate) await feed(terminal)
        if (index === (failJob ?? 2)) {
          supplied.resolve()
          await eof.promise
        }
        if (index === failJob && truncate) throw new Error('truncated response')
      },
    })
    const reply = {
      type: 'message',
      role: 'assistant',
      id: 'reply',
      content: [{ type: 'output_text', text: chunks.join('') }],
    }
    const conversation = createCascadedConversation({
      turnDetector: createPushToTalk().detector,
      stt: { open: () => assert.fail('text submission must not start STT') },
      tts,
      agent: {
        async run() {
          return { status: 'completed', response: { output: [reply] }, appended: [reply] }
        },
      },
    })
    const signal = new AbortController().signal
    const played = []
    const runtime = createAudioRuntime({ acquireExclusive: () => () => {}, volume: 0.25 })
    const session = createConversationPipeline({
      microphone: runtime.microphone,
      speaker: runtime.speaker,
      conversation,
      onEvent(event) {
        if (event.type === 'output.playback' && event.receipt.state === 'played') played.push(event.receipt.outputId)
      },
    })
    await session.start({ signal })
    const turn = await session.submit(
      { type: 'message', role: 'user', content: [{ type: 'input_text', text: 'request' }] },
      { signal },
    )
    await Promise.race([supplied.promise, turn.done.then(() => assert.fail('turn ended before transport EOF'))])
    assert.equal(harness.opens.length, 0)
    assert.deepEqual(requests, chunks.slice(0, failJob ?? 2))
    session.setVolume(0.5)
    eof.resolve()

    assert.equal((await turn.done).status, failJob ? 'failed' : 'completed')
    if (failJob) {
      assert.equal(harness.opens.length, 0)
      assert.deepEqual(harness.writes, [])
      assert.deepEqual(played, [])
    } else {
      assert.deepEqual(harness.opens, [{ rate: 16000, volume: 0.5 }])
      assert.deepEqual(played, ['reply/0'])
      const heard = harness.writes.flatMap((bytes) => [...new Int16Array(bytes.buffer)])
      assert.equal(heard.length, 12000)
      assert.ok(heard.every((sample, index) => sample === (index < 6000 ? 100 : -100)))
      assert.equal(harness.closes(), 1)
    }
    assert.equal(harness.pages.size, 0)
    await session.close({ mode: 'abort' })
  }
})

test('the PCM cap releases pages and opens no speaker on overflow or allocation failure', () => {
  for (const overflow of [true, false]) {
    const harness = playbackHarness()
    const playback = createBufferedPlayback({
      allocatePage() {
        if (!overflow && harness.pages.size) throw new Error('allocation failed')
        return harness.allocatePage()
      },
      openOutput: () => assert.fail('incomplete audio must not play'),
      volume: 1,
    })
    if (overflow) playback.write(new Uint8Array(4 * 1024 * 1024))
    assert.throws(() => playback.write(new Uint8Array(32 * 1024)), { code: 'resource_exhausted' })
    assert.equal(harness.pages.size, 0)
    playback.close()
  }
})

test('cancelling playback closes native output once and releases queued pages', async () => {
  const harness = playbackHarness()
  const started = Promise.withResolvers()
  const write = Promise.withResolvers()
  const playback = createBufferedPlayback({
    allocatePage: harness.allocatePage,
    openOutput() {
      return {
        write() {
          started.resolve()
          return write.promise
        },
        drain: () => assert.fail('cancelled output must not drain'),
        close() {
          harness.openOutput().close()
          write.reject(Object.assign(new Error(), { code: 'cancelled' }))
        },
      }
    },
    volume: 1,
  })
  playback.write(new Uint8Array(32 * 1024))
  const draining = playback.drain()
  assert.equal(playback.drain(), draining)
  await started.promise
  playback.close()
  playback.close()
  await assert.rejects(draining, { code: 'cancelled' })
  assert.equal(harness.closes(), 1)
  assert.equal(harness.pages.size, 0)
})

test('streaming waits for a producer write after arming and for the configured lead', async () => {
  for (const alreadyHasLead of [true, false]) {
    const harness = playbackHarness()
    const playback = createBufferedPlayback({
      allocatePage: harness.allocatePage,
      openOutput: (volume) => harness.openOutput(16000, volume),
      streamingLeadBytes: 6,
      volume: 0.25,
    })
    playback.write(new Uint8Array(alreadyHasLead ? 6 : 2))
    playback.allowStreaming()
    if (!alreadyHasLead) playback.write(new Uint8Array(2))
    await setImmediate()
    assert.deepEqual(harness.opens, [])

    playback.setVolume(0.5)
    playback.write(new Uint8Array(2))
    assert.deepEqual(harness.opens, [])
    await setImmediate()
    assert.deepEqual(harness.opens, [{ rate: 16000, volume: 0.5 }])
    await playback.drain()
    playback.close()
  }
})

test('one streaming output plays writes in order while busy and after catching up to the producer', async () => {
  const harness = playbackHarness()
  const writing = Promise.withResolvers()
  const continueWriting = Promise.withResolvers()
  let drains = 0
  const playback = createBufferedPlayback({
    allocatePage: harness.allocatePage,
    openOutput(volume) {
      const output = harness.openOutput(16000, volume)
      return {
        ...output,
        write(bytes) {
          output.write(bytes)
          if (harness.writes.length === 1) {
            writing.resolve()
            return continueWriting.promise
          }
        },
        drain: () => drains++,
      }
    },
    streamingLeadBytes: 4,
    volume: 1,
  })
  const first = Uint8Array.of(5, 4, 3, 2)
  const second = Uint8Array.from({ length: 16400 }, (_, index) => index % 251)
  const third = Uint8Array.of(9, 14, 5, 11)
  playback.allowStreaming()
  playback.write(first)
  await writing.promise
  playback.write(second)
  continueWriting.resolve()
  await setImmediate()
  assert.deepEqual(Buffer.concat(harness.writes), Buffer.concat([first, second]))
  assert.equal(drains, 0)

  playback.write(third)
  await setImmediate()
  assert.deepEqual(Buffer.concat(harness.writes), Buffer.concat([first, second, third]))
  assert.equal(drains, 0)
  const draining = playback.drain()
  assert.equal(playback.drain(), draining)
  await draining
  assert.equal(drains, 1)
  assert.equal(harness.opens.length, 1)
  assert.equal(playback.submittedFrames, (first.length + second.length + third.length) / 2)
  playback.close()
  assert.equal(harness.pages.size, 0)
})

test('closing a streaming output waiting for data wakes playback and rejects further writes', async () => {
  const harness = playbackHarness()
  const playback = createBufferedPlayback({
    allocatePage: harness.allocatePage,
    openOutput: (volume) => harness.openOutput(16000, volume),
    streamingLeadBytes: 4,
    volume: 1,
  })
  playback.allowStreaming()
  playback.write(Uint8Array.of(1, 2, 3, 4))
  await setImmediate()
  assert.equal(playback.submittedFrames, 2)
  playback.close()
  playback.close()
  assert.throws(() => playback.write(Uint8Array.of(5, 6)), { code: 'cancelled' })
  await assert.rejects(playback.drain(), { code: 'cancelled' })
  assert.equal(harness.closes(), 1)
  assert.equal(harness.pages.size, 0)
})

test('an early open failure defers the complete PCM to drain', async () => {
  const harness = playbackHarness()
  let attempts = 0
  const playback = createBufferedPlayback({
    allocatePage: harness.allocatePage,
    openOutput(volume) {
      if (++attempts === 1) throw new Error('driver unavailable during synthesis')
      return harness.openOutput(16000, volume)
    },
    streamingLeadBytes: 4,
    volume: 1,
  })
  const first = Uint8Array.of(1, 2, 3, 4)
  const second = Uint8Array.of(5, 6)
  playback.allowStreaming()
  playback.write(first)
  await setImmediate()
  assert.equal(attempts, 1)
  playback.allowStreaming()
  playback.write(second)
  await setImmediate()
  assert.equal(attempts, 1)
  assert.deepEqual(harness.writes, [])

  await playback.drain()
  assert.equal(attempts, 2)
  assert.deepEqual(Buffer.concat(harness.writes), Buffer.concat([first, second]))
  assert.equal(playback.submittedFrames, 3)
  playback.close()
  assert.equal(harness.pages.size, 0)
})

test('a downstream write failure is reported without reopening the streaming output', async () => {
  const harness = playbackHarness()
  const failure = new Error('driver write failed')
  const playback = createBufferedPlayback({
    allocatePage: harness.allocatePage,
    openOutput(volume) {
      return {
        ...harness.openOutput(16000, volume),
        write() {
          throw failure
        },
      }
    },
    streamingLeadBytes: 4,
    volume: 1,
  })
  playback.allowStreaming()
  playback.write(Uint8Array.of(1, 2, 3, 4))
  await setImmediate()
  assert.throws(() => playback.write(Uint8Array.of(5, 6)), failure)
  await assert.rejects(playback.drain(), failure)
  assert.equal(harness.opens.length, 1)
  playback.close()
  assert.equal(harness.pages.size, 0)
})

test('a streaming reply frees consumed PCM pages and backpressures a full live queue', async () => {
  const harness = playbackHarness()
  const release = Promise.withResolvers()
  const playback = createBufferedPlayback({
    allocatePage: harness.allocatePage,
    openOutput() {
      const output = harness.openOutput()
      return {
        ...output,
        write(bytes) {
          output.write(bytes)
          if (harness.writes.length === 1) return release.promise
        },
      }
    },
    streamingLeadBytes: 4,
    volume: 1,
  })
  const first = new Uint8Array(4 * 1024 * 1024).fill(1)
  const last = new Uint8Array(4092).fill(2)
  playback.allowStreaming()
  playback.write(first)
  const pending = playback.write(last)
  assert.ok(pending)
  await setImmediate()
  assert.equal(harness.writes.length, 1)
  release.resolve()
  await pending
  await setImmediate()
  assert.equal(harness.pages.size, 0)
  assert.equal(playback.submittedFrames, (first.length + last.length) / 2)
  await playback.drain()
  assert.deepEqual(Buffer.concat(harness.writes), Buffer.concat([first, last]))
  playback.close()
})

test('closing a full streaming queue releases the producer blocked on PCM space', async () => {
  const harness = playbackHarness()
  const playback = createBufferedPlayback({
    allocatePage: harness.allocatePage,
    openOutput: () => assert.fail('closed before playback'),
    streamingLeadBytes: 4,
    volume: 1,
  })
  playback.allowStreaming()
  playback.write(new Uint8Array(4 * 1024 * 1024))
  const writing = playback.write(new Uint8Array(2))
  playback.close()
  await assert.rejects(writing, { code: 'cancelled' })
  assert.equal(harness.pages.size, 0)
})

for (const abort of [true, false]) {
  test(`history keeps only completed speech when a later request ${abort ? 'is interrupted' : 'fails'}`, async () => {
    await installBufferedOutput()
    const { createPcmSource } = await import('../media.ts')
    const harness = playbackHarness()
    globalThis.playbackTest = harness
    const first = 'a'.repeat(240)
    const text = `${first}${'b'.repeat(240)}last`
    const history = []
    const speaking = Promise.withResolvers()
    const conversation = createCascadedConversation({
      turnDetector: createPushToTalk().detector,
      stt: {},
      tts: {
        capabilities: { input: 'segmented', output: 'streaming', playback: 'buffered' },
        async open({ format, signal }) {
          const source = createPcmSource(format)
          let segment = 0
          return {
            output: source.output,
            async write() {},
            async flush() {
              const pcm = new Uint8Array(24000)
              if (++segment === 1) return source.push(pcm)
              for (let block = 0; block < 72; block++) await source.push(pcm)
              await setImmediate()
              speaking.resolve()
              if (abort) await new Promise((resolve) => signal.addEventListener('abort', resolve, { once: true }))
              throw new Error('incomplete second request')
            },
            endInput: () => assert.fail('unexpected final request'),
            close: () => source.end(),
          }
        },
      },
      agent: {
        async run({ input }) {
          history.push(input)
          const output =
            history.length > 1
              ? []
              : [
                  {
                    type: 'message',
                    role: 'assistant',
                    id: 'answer',
                    content: [{ type: 'output_text', text }],
                  },
                ]
          return { status: 'completed', response: { output }, appended: output }
        },
      },
    })
    const runtime = createAudioRuntime({ acquireExclusive: () => () => {} })
    const session = createConversationPipeline({
      microphone: runtime.microphone,
      speaker: runtime.speaker,
      conversation,
    })
    const message = { type: 'message', role: 'user', content: [{ type: 'input_text', text: 'request' }] }
    await session.start()
    try {
      const turn = await session.submit(message)
      await Promise.race([speaking.promise, turn.done.then(() => assert.fail('no audio before last request'))])
      assert.ok(harness.writes.length > 0)
      if (abort) await session.interrupt()
      assert.equal((await turn.done).status, abort ? 'interrupted' : 'failed')
      const next = await session.submit(message)
      await next.done
      assert.deepEqual(
        history[1].filter((item) => item.role === 'assistant').map((item) => item.content[0].text),
        [first],
      )
      assert.equal(harness.pages.size, 0)
    } finally {
      await session.close({ mode: 'abort' })
    }
  })
}
