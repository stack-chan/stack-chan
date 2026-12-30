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
  reads = 0
  private incoming: Uint8Array = new Uint8Array(0)
  constructor(options: FakeWsOptions) {
    this.options = options
    FakeWebSocket.sockets.push(this)
  }
  read(count: number) {
    this.reads++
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
  writeAliasPackageSubpath(modulesRoot, 'stackchan', 'voice/openai-tts', resolve(modulesRoot, 'voice/openai-tts.js'))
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

function simulateMixer(audio: import('../../testing/fakes/audio-out.js').default) {
  const capacity = audio.length(0)
  let free = capacity
  audio.length = () => free
  const enqueue = audio.enqueue.bind(audio)
  audio.enqueue = (...args) => {
    assert.ok(free > 0)
    free--
    enqueue(...args)
  }
  return (count: number) => {
    free += count
    assert.ok(free <= capacity)
    Timer.advance(10)
  }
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
  const consume = simulateMixer(audio)
  const capacity = audio.length(0)
  for (let i = 0; i < capacity + 1; i++) {
    ws.deliverJson({ type: 'response.output_audio.delta', delta: 'AQACAA==' })
  }
  ws.deliverJson({ type: 'response.done', response: { status: 'completed' } })
  assert.equal(audio.started, 1)
  assert.equal(audio.length(0), 0)
  assert.equal(
    audio.enqueued.some((entry) => entry.kind === audioOut.default.Callback),
    false,
  )
  consume(capacity)
  assert.equal(playback.streaming, true)
  consume(1)
  assert.equal(playback.streaming, true)
  consume(1)
  Timer.advance(0)

  assert.equal(completionError, undefined)
  assert.equal(playback.streaming, false)
  assert.equal(ws.closed, 1)
  assert.deepEqual(events, ['played:4', 'played:4', 'played:0', 'done', 'cb:ok'])
})

test('SpeechPlayback falls back to OpenAIStreamer only when an explicit non-realtime model is configured', async () => {
  const { SpeechPlayback, fakeStreamer } = await setup()
  const playback = new SpeechPlayback({
    token: 'test-token',
    model: 'custom-http-tts',
    voice: 'alloy',
  })

  let completed = false
  fakeStreamer.default.autoComplete = false
  playback.stream('fallback', 0.5, (error) => {
    assert.equal(error, undefined)
    completed = true
  })

  assert.equal(FakeWebSocket.sockets.length, 0)
  assert.equal(fakeStreamer.getOpenAIStreamerCalls().length, 1)
  const request = fakeStreamer.getOpenAIStreamerCalls()[0]
  assert.equal(request.model, 'custom-http-tts')
  assert.equal(playback.cancel, undefined)
  assert.equal(completed, false)
  const finish = request.onDone as () => void
  finish()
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
  const consume = simulateMixer(audio)
  const send = (delta: string) => socket.deliverJson({ type: 'response.output_audio.delta', delta })
  send('AQI=')
  send('AQIDBA==')
  assert.deepEqual(levels, [2])
  consume(1)
  assert.deepEqual(levels, [2, 4])
  consume(1)
  assert.deepEqual(levels, [2, 4, 0])
  send('AQI=')
  send('AQIDBA==')
  rejectLevel = true
  consume(1)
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
  const current = audioOut.getAudioOutInstances()[1]
  const consume = simulateMixer(current)
  next.deliverJson({ type: 'response.output_audio.delta', delta: 'AQID' })
  next.deliverJson({ type: 'response.done', response: { status: 'completed' } })
  assert.equal(current.closed, false)
  assert.equal(finished.length, 1)
  consume(1)
  assert.equal(current.closed, false)
  consume(1)
  assert.equal(current.closed, true)
  assert.match(String(finished[1]), /incomplete PCM/)
  assert.equal(player.streaming, false)
})

test('Realtime failures release queued PCM without leaving native callbacks behind', async () => {
  const { SpeechPlayback, audioOut } = await setup()
  const player = new SpeechPlayback({ token: 'test' })
  for (const failure of ['cancel', 'failed', 'socket', 'stalled']) {
    const results: unknown[] = []
    player.stream('queued', 1, (error) => results.push(error))
    const socket = FakeWebSocket.sockets.at(-1)
    const audio = audioOut.getAudioOutInstances().at(-1)
    assert.ok(socket && audio)
    simulateMixer(audio)
    socket.deliverJson({ type: 'response.output_audio.delta', delta: 'AQI=' })
    if (failure === 'cancel') player.cancel?.()
    else if (failure === 'socket') socket.options.onError(new Error('disconnected'))
    else
      socket.deliverJson({ type: 'response.done', response: { status: failure === 'stalled' ? 'completed' : failure } })
    Timer.advance(60000)
    assert.equal(results.length, 1)
    assert.ok(results[0] instanceof Error)
    assert.equal(audio.closed, true)
    assert.equal(
      audio.enqueued.some((entry) => entry.kind === audioOut.default.Callback),
      false,
    )
  }
})

test('Realtime playback pauses socket reads until the mixer makes room', async () => {
  const { SpeechPlayback, audioOut } = await setup()
  const player = new SpeechPlayback({ token: 'test' })
  const results: unknown[] = []
  player.stream('burst', 1, (error) => results.push(error))
  const audio = audioOut.getAudioOutInstances()[0]
  const consume = simulateMixer(audio)
  const socket = FakeWebSocket.sockets[0]
  const burst = { type: 'response.output_audio.delta', delta: Buffer.alloc(32768).toString('base64') }
  socket.deliverJson(burst)
  for (let i = 1; i < 8; i++) {
    socket.deliverJson(burst)
    assert.equal(socket.reads, i)
    consume(i === 1 ? 1 : 8)
    assert.equal(socket.reads, i + 1)
    assert.equal(audio.length(0), 0)
  }
  socket.deliverJson({ type: 'response.done', response: { status: 'completed' } })
  consume(8)
  consume(7)
  assert.equal(results.length, 0)
  consume(1)
  assert.deepEqual(results, [undefined])
})
