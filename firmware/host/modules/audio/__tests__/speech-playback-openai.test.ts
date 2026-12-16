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
  sentFrames: Array<{ text: string; more?: boolean }> = []
  closed = 0
  private incoming: Uint8Array = new Uint8Array(0)
  constructor(options: FakeWsOptions) {
    this.options = options
    FakeWebSocket.sockets.push(this)
  }
  read(count: number) {
    const chunk = this.incoming.subarray(0, count)
    this.incoming = this.incoming.subarray(count)
    return chunk.slice().buffer
  }
  write(data: ArrayBuffer, options?: { binary?: boolean; more?: boolean }) {
    const text = new TextDecoder().decode(new Uint8Array(data))
    this.sent.push(text)
    this.sentFrames.push({ text, more: options?.more })
    return 0
  }
  deliverRaw(bytes: Uint8Array, more = false) {
    this.incoming = bytes
    this.options.onReadable(bytes.byteLength, { binary: false, more })
  }
  deliverJson(event: Record<string, unknown>) {
    this.deliverRaw(new TextEncoder().encode(JSON.stringify(event)), false)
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
  writeAliasPackageSubpath(
    modulesRoot,
    'realtimeConversation',
    'http-core',
    resolve(modulesRoot, '../../../host/modules/realtime-conversation/http-core.js'),
  )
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

  const drainMessage = (): Record<string, unknown> => {
    const startCount = ws.sentFrames.length
    let assembled = ''
    for (let step = 0; step < 32; step++) {
      ws.options.onWritable(64)
      const frame = ws.sentFrames[startCount + step]
      assert.ok(frame, `expected writable event ${step} to advance send progress`)
      assembled += frame.text
      if (!frame.more) return JSON.parse(assembled) as Record<string, unknown>
    }
    assert.fail('message did not finish within 32 writable fragments')
  }

  // Non-default speed must be configured via session.update before response.create
  ws.deliverJson({ type: 'session.created' })
  const sessionUpdate = drainMessage()
  assert.equal(sessionUpdate.type, 'session.update')
  const session = sessionUpdate.session as {
    type: string
    audio: { output: { voice: string; speed: number; format: { type: string; rate: number } } }
  }
  assert.equal(session.type, 'realtime')
  assert.equal(session.audio.output.voice, 'coral')
  assert.equal(session.audio.output.speed, 1.25)

  // Deliver session.updated split mid-UTF-8 Japanese character across two reads
  const updatedBytes = new TextEncoder().encode(JSON.stringify({ type: 'session.updated', note: '明日の天気' }))
  const splitAt = updatedBytes.indexOf(0xe6) + 1
  assert.ok(splitAt > 0 && splitAt < updatedBytes.length)
  ws.deliverRaw(updatedBytes.subarray(0, splitAt), true)
  ws.deliverRaw(updatedBytes.subarray(splitAt), false)

  const req = drainMessage()
  assert.equal(req.type, 'response.create')
  const response = req.response as {
    conversation: string
    instructions: string
    audio: { output: Record<string, unknown> }
  }
  assert.equal(response.conversation, 'none')
  assert.equal(response.audio.output.voice, 'coral')
  assert.equal('speed' in response.audio.output, false)
  assert.match(response.instructions, /verbatim/)
  assert.match(response.instructions, /明るく/)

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
  const completionEntry = audio.enqueued.find((entry) => entry.kind === audioOut.default.Callback && entry.value === 0)
  assert.ok(completionEntry, 'completion callback sentinel 0 must be enqueued after final PCM chunk')
  // Completion sentinel 0 fires -> completes playback
  freeSlots += 1
  callback?.(completionEntry.value as number)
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

test('playback levels follow queued audio and silence between chunks', async () => {
  const { SpeechPlayback, audioOut } = await setup()
  const levels: number[] = []
  let rejectLevel = false
  const player = new SpeechPlayback({
    token: 'test',
    onPlayed: (level) => {
      if (rejectLevel) throw new Error('level failed')
      levels.push(level)
    },
  })
  let failure: unknown
  player.stream('levels', 1, (error) => {
    failure = error
  })
  const socket = FakeWebSocket.sockets[0]
  const audio = audioOut.getAudioOutInstances()[0]
  const send = (delta: string) => socket.deliverJson({ type: 'response.output_audio.delta', delta })
  send('AQI=')
  send('AQIDBA==')
  assert.deepEqual(levels, [2])
  audio.callback?.(1)
  assert.deepEqual(levels, [2, 4])
  audio.callback?.(2)
  assert.deepEqual(levels, [2, 4, 0])
  send('AQI=')
  send('AQIDBA==')
  rejectLevel = true
  audio.callback?.(3)
  assert.match(String(failure), /level failed/)
  assert.equal(audio.closed, true)
})

test('cancelling playback isolates the new utterance from stale callbacks', async () => {
  const { SpeechPlayback, audioOut } = await setup()
  const player = new SpeechPlayback({ token: 'test' })
  const finished: unknown[] = []
  player.stream('first', 1, (error) => finished.push(error))
  const first = FakeWebSocket.sockets[0]
  first.deliverJson({ type: 'response.output_audio.delta', delta: 'AQI=' })
  player.cancel?.()
  const previous = audioOut.getAudioOutInstances()[0]
  assert.equal(previous.closed, true)
  player.stream('next', 1, (error) => finished.push(error))
  previous.callback?.(0)
  first.options.onError(new Error('old connection'))
  Timer.advance(0)
  assert.equal(player.streaming, true)
  assert.equal(finished.length, 1)
  assert.match(String(finished[0]), /cancel/)
  const next = FakeWebSocket.sockets[1]
  next.deliverJson({ type: 'response.output_audio.delta', delta: 'AQID' })
  next.deliverJson({ type: 'response.done', response: { status: 'completed' } })
  const current = audioOut.getAudioOutInstances()[1]
  assert.equal(current.closed, false)
  assert.equal(finished.length, 1)
  current.callback?.(1)
  assert.equal(current.closed, false)
  current.callback?.(0)
  assert.equal(current.closed, true)
  assert.match(String(finished[1]), /incomplete PCM/)
  assert.equal(player.streaming, false)
})
