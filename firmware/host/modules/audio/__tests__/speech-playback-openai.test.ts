import assert from 'node:assert/strict'
import { dirname, resolve } from 'node:path'
import { beforeEach, test } from 'node:test'
import { fileURLToPath } from 'node:url'
import Timer from '../../testing/fakes/timer.js'
import { writeAliasPackage, writeAliasPackageSubpath } from '../../testing/node-alias-package.js'

ArrayBuffer.fromString = (value) => new TextEncoder().encode(value).buffer

type FakeWsOptions = {
  host: string
  port: number
  path: string
  headers?: Array<[string, string]>
  onReadable(count: number, options?: { binary?: boolean; more?: boolean }): void
  onWritable(count: number): void
  onControl?(opcode: number, data: ArrayBuffer): void
  onError(error?: unknown): void
  onClose?(): void
}

class FakeWebSocket {
  static readonly close = 8
  static sockets: FakeWebSocket[] = []
  options: FakeWsOptions
  sent: string[] = []
  closed = 0
  private incoming = new Uint8Array(0)
  constructor(options: FakeWsOptions) {
    this.options = options
    FakeWebSocket.sockets.push(this)
  }
  read(count: number) {
    const chunk = this.incoming.subarray(0, count)
    this.incoming = this.incoming.subarray(count)
    return chunk.slice().buffer
  }
  write(data: ArrayBuffer) {
    this.sent.push(new TextDecoder().decode(new Uint8Array(data)))
    return 0
  }
  deliverJson(event: Record<string, unknown>) {
    const encoded = new TextEncoder().encode(JSON.stringify(event))
    this.incoming = encoded
    this.options.onReadable(encoded.byteLength, { binary: false, more: false })
  }
  close() {
    this.closed++
  }
}

const legacyStreamerCalls: Array<Record<string, unknown>> = []

function installAliases(): void {
  const modulesRoot = resolve(dirname(fileURLToPath(import.meta.url)), '../..')
  writeAliasPackage(modulesRoot, 'calculate-power', resolve(modulesRoot, 'testing/fakes/calculate-power.js'), {
    hasDefaultExport: true,
  })
  writeAliasPackageSubpath(modulesRoot, 'pins', 'audioout', resolve(modulesRoot, 'testing/fakes/audio-out.js'), {
    hasDefaultExport: true,
  })
  writeAliasPackage(modulesRoot, 'speech-playback-types', resolve(modulesRoot, 'audio/speech-playback-types.js'))
  writeAliasPackage(
    modulesRoot,
    'speech-playback-lifecycle',
    resolve(modulesRoot, 'audio/speech-playback-lifecycle.js'),
  )
  writeAliasPackage(modulesRoot, 'timer', resolve(modulesRoot, 'testing/fakes/timer.js'), {
    hasDefaultExport: true,
  })
  writeAliasPackage(modulesRoot, 'openaistreamer', resolve(modulesRoot, 'testing/fakes/openai-streamer.js'), {
    hasDefaultExport: true,
  })
}

async function setup() {
  installAliases()
  const [{ SpeechPlayback }, audioOut, fakeStreamer] = await Promise.all([
    import('../speech-playback-openai.js'),
    import('../../testing/fakes/audio-out.js'),
    import('../../testing/fakes/openai-streamer.js'),
  ])
  ;(globalThis as typeof globalThis & { trace: (...messages: unknown[]) => void }).trace = () => {}
  audioOut.resetAudioOut()
  fakeStreamer.resetOpenAIStreamer()
  return { SpeechPlayback, audioOut, fakeStreamer }
}

beforeEach(() => {
  Timer.reset()
  FakeWebSocket.sockets = []
  legacyStreamerCalls.length = 0
  Object.assign(globalThis, {
    device: {
      network: {
        wss: { io: FakeWebSocket },
      },
    },
  })
})

test('SpeechPlayback defaults to gpt-realtime-2.1-mini over Realtime WebSocket, forwards speed, and drains bounded AudioOut slots', async () => {
  const { SpeechPlayback, audioOut, fakeStreamer } = await setup()
  const events: string[] = []
  const playback = new SpeechPlayback({
    token: 'test-token',
    voice: 'nova',
    speed: 1.25,
    instructions: '明るく',
    onPlayed: (power) => events.push(`played:${power}`),
    onDone: () => events.push('done'),
  })

  assert.equal(playback.model, 'gpt-realtime-2.1-mini')

  let completionError: unknown = Symbol('pending')
  playback.stream('こんにちは', 0.8, (error) => {
    completionError = error
    events.push(`cb:${error === undefined ? 'ok' : String(error)}`)
  })

  assert.equal(fakeStreamer.getOpenAIStreamerCalls().length, 0)
  assert.equal(FakeWebSocket.sockets.length, 1)
  const ws = FakeWebSocket.sockets[0]
  assert.equal(ws.options.path, '/v1/realtime?model=gpt-realtime-2.1-mini')

  // Simulate small write window forcing WebSocket continuation fragments
  ws.options.onWritable(64)
  ws.deliverJson({ type: 'session.created' })
  while (ws.sent.join('').slice(-1) !== '}') ws.options.onWritable(64)
  const req = JSON.parse(ws.sent.join(''))
  assert.equal(req.type, 'response.create')
  assert.equal(req.response.conversation, 'none')
  assert.equal(req.response.audio.output.voice, 'coral')
  assert.equal(req.response.audio.output.speed, 1.25)
  assert.match(req.response.instructions, /verbatim/)
  assert.match(req.response.instructions, /明るく/)

  const audio = audioOut.getAudioOutInstances()[0]
  // Simulate a 2-slot AudioOut queue: only 1 delta fits at a time until callback drains it
  let freeSlots = 2
  audio.length = () => freeSlots
  const origEnqueue = audio.enqueue.bind(audio)
  audio.enqueue = (...args) => {
    assert.ok(freeSlots > 0, 'AudioOut queue overflowed')
    freeSlots--
    origEnqueue(...args)
  }

  ws.deliverJson({
    type: 'response.output_audio.delta',
    delta: Buffer.from([1, 0, 2, 0]).toString('base64'),
  })
  ws.deliverJson({
    type: 'response.output_audio.delta',
    delta: Buffer.from([3, 0, 4, 0]).toString('base64'),
  })
  ws.deliverJson({ type: 'response.done', response: { status: 'completed' } })

  assert.equal(audio.started, 1)
  assert.equal(audio.enqueued.filter((entry) => entry.kind === audioOut.default.RawSamples).length, 1)

  // Advancing past the network deadline after response.done must not abort healthy playback
  Timer.advance(60000)
  assert.equal(playback.streaming, true)

  const callback = audio.callback
  assert.equal(typeof callback, 'function')
  // Drain chunk 1 -> frees 2 slots -> enqueues chunk 2
  freeSlots += 2
  callback?.(1)
  assert.equal(audio.enqueued.filter((entry) => entry.kind === audioOut.default.RawSamples).length, 2)
  // Drain chunk 2 -> frees 2 slots -> enqueues completion sentinel 0
  freeSlots += 2
  callback?.(2)
  // Completion sentinel 0 fires -> completes playback
  freeSlots += 1
  callback?.(0)
  Timer.advance(0)

  assert.equal(completionError, undefined)
  assert.equal(playback.streaming, false)
  assert.equal(ws.closed, 1)
  assert.deepEqual(events, ['played:4', 'played:4', 'done', 'cb:ok'])
})

test('SpeechPlayback falls back to OpenAIStreamer only when an explicit non-realtime model is configured', async () => {
  const { SpeechPlayback, fakeStreamer } = await setup()
  const playback = new SpeechPlayback({
    token: 'test-token',
    model: 'custom-http-tts',
    voice: 'alloy',
  })

  let completed = false
  playback.stream('fallback', 0.5, (error) => {
    assert.equal(error, undefined)
    completed = true
  })

  assert.equal(FakeWebSocket.sockets.length, 0)
  assert.equal(fakeStreamer.getOpenAIStreamerCalls().length, 1)
  assert.equal(fakeStreamer.getOpenAIStreamerCalls()[0].model, 'custom-http-tts')
  assert.equal(completed, true)
})
