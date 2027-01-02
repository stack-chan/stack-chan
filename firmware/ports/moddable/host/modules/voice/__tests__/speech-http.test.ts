import assert from 'node:assert/strict'
import { registerHooks } from 'node:module'
import { beforeEach, test } from 'node:test'
import Timer from '../../testing/fakes/timer.js'
import { createVoiceScope } from '../scope.js'

ArrayBuffer.fromString = (value) => new TextEncoder().encode(value).buffer
const aliases: Record<string, string> = {
  headers: 'data:text/javascript,export default globalThis.Headers',
  'stt-whisper': 'data:text/javascript,export default class {}',
  timer: '../../testing/fakes/timer.js',
  'stackchan/voice/media': '../media.js',
  'stackchan/voice/openai-tts': '../openai-tts.js',
  'stackchan/voice/pcm-http': '../pcm-http.js',
  'stackchan/voice/scope': '../scope.js',
  'realtimeConversation/http-core': '../../../../../host/modules/realtime-conversation/http-core.js',
}
const hooks = registerHooks({
  resolve(specifier, context, next) {
    return aliases[specifier]
      ? { shortCircuit: true, url: new URL(aliases[specifier], import.meta.url).href }
      : next(specifier, context)
  },
})
const { OpenAISpeechTTS } = await import('../speech.js')
const { mono, readSource, subscribePcmSource } = await import('../media.js')
hooks.deregister()

type Lookup = { onResolved(host: string, address: string): void; onError(error: Error): void }
class DNS {
  static pending: Lookup[] = []
  resolve(lookup: Lookup) {
    DNS.pending.push(lookup)
  }
}

type Request = {
  onHeaders(status: number): void
  onReadable(this: HTTP, count: number): void
  onWritable(this: HTTP, count: number): void
  onDone(error?: Error): void
}
class HTTP {
  static clients: HTTP[] = []
  static activeSockets = 0
  connected = false
  closed = 0
  requestOptions!: Request
  pcm: Uint8Array = new Uint8Array(0)
  sent = ''
  constructor(options: { dns: { io: typeof DNS }; onError(error: Error): void }) {
    HTTP.clients.push(this)
    new options.dns.io().resolve({
      onResolved: () => {
        this.connected = true
        HTTP.activeSockets++
      },
      onError: options.onError,
    })
  }
  request(options: Request) {
    this.requestOptions = options
  }
  write(bytes: DataView) {
    this.sent += new TextDecoder().decode(bytes)
    return 0
  }
  read(target: Uint8Array) {
    const count = Math.min(target.length, this.pcm.length)
    target.set(this.pcm.subarray(0, count))
    this.pcm = this.pcm.subarray(count)
    return count
  }
  respond(pcm: Uint8Array) {
    assert.equal(this.connected, true)
    this.pcm = pcm
    this.requestOptions.onWritable.call(this, 4096)
    this.requestOptions.onHeaders(200)
    this.requestOptions.onReadable.call(this, pcm.length)
    this.requestOptions.onDone()
    Timer.advance(0)
  }
  close() {
    this.closed++
    if (this.connected) {
      this.connected = false
      HTTP.activeSockets--
    }
  }
}

test('speech flush is reusable, seals only at endInput and preserves bounded segment order', async () => {
  const provider = OpenAISpeechTTS.create({ apiKey: 'test', model: 'legacy-http-tts' })
  assert.deepEqual(provider.capabilities, { input: 'segmented', output: 'streaming' })
  const synthesis = await provider.open({ ...createVoiceScope(), format: mono(24000), voice: 'alloy' })
  const heard: number[] = []
  let ended = false
  subscribePcmSource(synthesis.output, {
    write(bytes) {
      heard.push(...bytes)
    },
    end(error) {
      assert.equal(error, undefined)
      ended = true
    },
  })
  await synthesis.write('one')
  const first = synthesis.flush()
  await synthesis.write('two')
  await assert.rejects(synthesis.flush(), { code: 'device_busy' })
  await assert.rejects(synthesis.write('x'.repeat(4096)), { code: 'resource_exhausted' })
  DNS.pending[0].onResolved('api.openai.com', '127.0.0.1')
  HTTP.clients[0].respond(Uint8Array.of(1, 0))
  await first
  assert.equal(ended, false)
  const second = synthesis.flush()
  DNS.pending[1].onResolved('api.openai.com', '127.0.0.1')
  HTTP.clients[1].respond(Uint8Array.of(2, 0))
  await second
  assert.equal(ended, false)
  await synthesis.write('tail')
  const end = synthesis.endInput()
  assert.equal(synthesis.endInput(), end)
  await assert.rejects(synthesis.write('late'), { code: 'cancelled' })
  await assert.rejects(synthesis.flush(), { code: 'cancelled' })
  DNS.pending[2].onResolved('api.openai.com', '127.0.0.1')
  HTTP.clients[2].respond(Uint8Array.of(3, 0))
  await end
  assert.equal(ended, true)
  assert.deepEqual(heard, [1, 0, 2, 0, 3, 0])
  assert.deepEqual(
    HTTP.clients.map((client) => JSON.parse(client.sent).input),
    ['one', 'two', 'tail'],
  )
  await synthesis.close()
})

test('speech endInput waits for the active flush before synthesizing its tail', async () => {
  const synthesis = await OpenAISpeechTTS.create({ apiKey: 'test', model: 'legacy-http-tts' }).open({
    ...createVoiceScope(),
    format: mono(24000),
    voice: 'alloy',
  })
  await synthesis.write('first')
  const flushed = synthesis.flush()
  await synthesis.write('tail')
  const ended = synthesis.endInput()
  assert.equal(HTTP.clients.length, 1)
  DNS.pending[0].onResolved('api.openai.com', '127.0.0.1')
  HTTP.clients[0].respond(Uint8Array.of(1, 0))
  await flushed
  await new Promise<void>((resolve) => setImmediate(resolve))
  assert.equal(HTTP.clients.length, 2)
  DNS.pending[1].onResolved('api.openai.com', '127.0.0.1')
  HTTP.clients[1].respond(Uint8Array.of(2, 0))
  await ended
  await synthesis.close()
})

test('speech flush waits for consumer release; close aborts the pending operation and rejects later input', async () => {
  const synthesis = await OpenAISpeechTTS.create({ apiKey: 'test', model: 'legacy-http-tts' }).open({
    ...createVoiceScope(),
    format: mono(24000),
    voice: 'alloy',
  })
  let release!: () => void
  let delivered = false
  const pending = new Promise<void>((resolve) => {
    release = resolve
  })
  readSource(synthesis.output, () => pending)
  await synthesis.write('one')
  const flush = synthesis.flush().then(() => {
    delivered = true
  })
  const rejected = assert.rejects(flush, { code: 'cancelled' })
  DNS.pending[0].onResolved('api.openai.com', '127.0.0.1')
  HTTP.clients[0].respond(Uint8Array.of(1, 0))
  await Promise.resolve()
  assert.equal(delivered, false)
  const closing = synthesis.close()
  Timer.advance(0)
  await closing
  await rejected
  await synthesis.close()
  release()
  await assert.rejects(synthesis.write('late'), { code: 'cancelled' })
  await assert.rejects(synthesis.endInput(), { code: 'cancelled' })
  assert.equal(HTTP.activeSockets, 0)
})

test('empty speech closes without issuing HTTP, and failed flush cannot silently drop its segment', async () => {
  const provider = OpenAISpeechTTS.create({ apiKey: 'test', model: 'legacy-http-tts' })
  const empty = await provider.open({ ...createVoiceScope(), format: mono(24000), voice: 'alloy' })
  await empty.flush()
  await empty.endInput()
  assert.equal(HTTP.clients.length, 0)
  const broken = await provider.open({ ...createVoiceScope(), format: mono(24000), voice: 'alloy' })
  await broken.write('fail')
  const failing = assert.rejects(broken.flush(), { code: 'provider_failed' })
  HTTP.clients[0].requestOptions.onHeaders(500)
  Timer.advance(0)
  await failing
  await assert.rejects(broken.write('late'), { code: 'provider_failed' })
  await assert.rejects(broken.endInput(), { code: 'provider_failed' })
  await broken.close()
})

test('speech defers socket closure until after its HTTP callback returns', async () => {
  const synthesis = await OpenAISpeechTTS.create({ apiKey: 'test', model: 'legacy-http-tts' }).open({
    ...createVoiceScope(),
    format: mono(24000),
    voice: 'alloy',
  })
  await synthesis.write('first')
  const failing = assert.rejects(synthesis.flush(), { code: 'provider_failed' })
  const client = HTTP.clients[0]
  client.requestOptions.onHeaders(500)
  assert.equal(client.closed, 0)
  Timer.advance(0)
  await failing
  assert.equal(client.closed, 1)
  await synthesis.close()
})

test('speech rejects a request that ends before receiving HTTP headers', async () => {
  const synthesis = await OpenAISpeechTTS.create({ apiKey: 'test', model: 'legacy-http-tts' }).open({
    ...createVoiceScope(),
    format: mono(24000),
    voice: 'alloy',
  })
  await synthesis.write('first')
  const failing = assert.rejects(synthesis.flush(), { code: 'provider_failed' })
  const client = HTTP.clients[0]
  client.requestOptions.onDone()
  Timer.advance(0)
  await failing
  assert.equal(client.closed, 1)
  await synthesis.close()
})

test('speech settles an exception thrown by the HTTP write callback', async () => {
  const synthesis = await OpenAISpeechTTS.create({ apiKey: 'test', model: 'legacy-http-tts' }).open({
    ...createVoiceScope(),
    format: mono(24000),
    voice: 'alloy',
  })
  await synthesis.write('first')
  const error = new Error('TLS write failed')
  const failing = assert.rejects(synthesis.flush(), error)
  const client = HTTP.clients[0]
  client.write = () => {
    throw error
  }
  client.requestOptions.onWritable.call(client, 4096)
  Timer.advance(0)
  await failing
  assert.equal(client.closed, 1)
})

test('aborting an idle synthesis ends its source, and closing endInput cannot start a queued request', async () => {
  const scope = createVoiceScope()
  const provider = OpenAISpeechTTS.create({ apiKey: 'test', model: 'legacy-http-tts' })
  const idle = await provider.open({ ...scope, format: mono(24000), voice: 'alloy' })
  let reason: unknown
  subscribePcmSource(idle.output, {
    write() {},
    end(error) {
      reason = error
    },
  })
  scope.abort()
  assert.equal((reason as { code: string }).code, 'cancelled')
  await assert.rejects(idle.endInput(), { code: 'cancelled' })
  await idle.close()

  const synthesis = await provider.open({ ...createVoiceScope(), format: mono(24000), voice: 'alloy' })
  await synthesis.write('first')
  const flushing = assert.rejects(synthesis.flush(), { code: 'cancelled' })
  await synthesis.write('tail')
  const ending = assert.rejects(synthesis.endInput(), { code: 'cancelled' })
  const closing = Promise.all([synthesis.close(), synthesis.close()])
  Timer.advance(0)
  await closing
  await Promise.all([flushing, ending])
  assert.equal(HTTP.clients.length, 1)
  DNS.pending[0].onResolved('api.openai.com', '127.0.0.1')
  assert.equal(HTTP.activeSockets, 0)
})

type FakeWsOptions = {
  dns: { io: typeof DNS }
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
  connected = false
  reads = 0
  private incoming: Uint8Array = new Uint8Array(0)
  constructor(options: FakeWsOptions) {
    this.options = options
    FakeWebSocket.sockets.push(this)
    new options.dns.io().resolve({
      onResolved: () => {
        this.connected = true
      },
      onError: (error) => options.onError(error),
    })
  }
  read(count: number) {
    this.reads++
    const chunk = this.incoming.subarray(0, count)
    this.incoming = this.incoming.subarray(count)
    return chunk.slice().buffer
  }
  write(data: ArrayBuffer) {
    this.sent.push(new TextDecoder().decode(new Uint8Array(data)))
    return 4096
  }
  deliverRaw(bytes: Uint8Array, more = false) {
    this.incoming = bytes
    this.options.onReadable(bytes.byteLength, { binary: false, more })
  }
  deliverText(text: string, more = false) {
    this.deliverRaw(new TextEncoder().encode(text), more)
  }
  deliverJson(event: Record<string, unknown>) {
    this.deliverText(JSON.stringify(event), false)
  }
  close() {
    this.closed++
  }
}

beforeEach(() => {
  Timer.reset()
  DNS.pending = []
  HTTP.clients = []
  HTTP.activeSockets = 0
  FakeWebSocket.sockets = []
  Object.assign(globalThis, {
    device: {
      network: {
        https: { client: { io: HTTP, dns: { io: DNS }, socket: {} } },
        wss: { io: FakeWebSocket, dns: { io: DNS } },
      },
    },
  })
})

for (const termination of ['abort', 'deadline'] as const) {
  test(`remote speech ignores late DNS after ${termination} and permits the next synthesis`, async () => {
    const provider = OpenAISpeechTTS.create({ apiKey: 'test', model: 'legacy-http-tts' })
    const scope = createVoiceScope()
    const synthesis = await provider.open({ ...scope, format: mono(24000), voice: 'alloy' })
    await synthesis.write('first')
    const outcome = assert.rejects(synthesis.endInput(), {
      code: termination === 'abort' ? 'cancelled' : 'deadline_exceeded',
    })
    assert.equal(DNS.pending.length, 1)
    const late = DNS.pending[0]
    if (termination === 'abort') {
      const closing = synthesis.close()
      Timer.advance(0)
      await closing
    } else Timer.advance(45000)
    await outcome
    assert.equal(HTTP.clients[0].closed, 1)
    late.onResolved('api.openai.com', '127.0.0.1')
    assert.equal(HTTP.activeSockets, 0, 'a settled request must not create a late socket')

    const next = await provider.open({ ...createVoiceScope(), format: mono(24000), voice: 'alloy' })
    const heard: number[] = []
    readSource(next.output, (bytes) => {
      heard.push(...bytes)
    })
    await next.write('second')
    const finished = next.endInput()
    DNS.pending[1].onResolved('api.openai.com', '127.0.0.1')
    late.onError(new Error('stale lookup failed'))
    assert.equal(HTTP.activeSockets, 1, 'stale lookup failure must not close a newer request')
    HTTP.clients[1].respond(Uint8Array.of(1, 2, 3, 4))
    await finished
    assert.deepEqual(heard, [1, 2, 3, 4])
    assert.equal(HTTP.clients[1].closed, 1)
    assert.equal(HTTP.activeSockets, 0)
    await synthesis.close()
    await next.close()
    Timer.advance(45000)
    assert.equal(HTTP.clients[0].closed, 1)
    assert.equal(HTTP.clients[1].closed, 1)
  })
}

test('default OpenAISpeechTTS uses gpt-realtime-2.1-mini over Realtime WebSocket without hitting /v1/audio/speech', async () => {
  const provider = OpenAISpeechTTS.create({ apiKey: 'test-key' })
  assert.deepEqual(provider.capabilities, { input: 'segmented', output: 'streaming' })
  const synthesis = await provider.open({ ...createVoiceScope(), format: mono(24000), voice: 'nova' })
  const heard: number[] = []
  let ended = false
  subscribePcmSource(synthesis.output, {
    write(bytes) {
      heard.push(...bytes)
    },
    end(error) {
      assert.equal(error, undefined)
      ended = true
    },
  })

  await synthesis.write('おはようございます')
  const finished = synthesis.endInput()

  assert.equal(HTTP.clients.length, 0)
  assert.equal(FakeWebSocket.sockets.length, 1)
  const ws = FakeWebSocket.sockets[0]
  assert.equal(ws.options.host, 'api.openai.com')
  assert.equal(ws.options.path, '/v1/realtime?model=gpt-realtime-2.1-mini')
  assert.deepEqual(ws.options.headers, [['Authorization', 'Bearer test-key']])

  ws.options.onWritable(4096)
  ws.deliverJson({ type: 'session.created' })
  assert.equal(ws.sent.length, 1)
  const request = JSON.parse(ws.sent[0])
  assert.equal(request.type, 'response.create')
  assert.equal(request.response.conversation, 'none')
  assert.deepEqual(request.response.output_modalities, ['audio'])
  assert.equal(request.response.audio.output.voice, 'coral')
  assert.equal(request.response.input[0].content[0].text, 'おはようございます')

  // Split 4 PCM bytes across odd-byte delta boundary (1 byte + 3 bytes)
  ws.deliverJson({
    type: 'response.output_audio.delta',
    delta: Buffer.from([1]).toString('base64'),
  })
  ws.deliverJson({
    type: 'response.output_audio.delta',
    delta: Buffer.from([2, 3, 4]).toString('base64'),
  })
  ws.deliverJson({ type: 'response.done', response: { status: 'completed' } })
  await new Promise<void>((resolve) => setImmediate(resolve))
  Timer.advance(0)
  await finished

  assert.equal(ended, true)
  assert.deepEqual(heard, [1, 2, 3, 4])
  assert.equal(ws.closed, 1)
  await synthesis.close()
})

test('default OpenAISpeechTTS rejects failed Realtime response and defers socket closure', async () => {
  const synthesis = await OpenAISpeechTTS.create({ apiKey: 'test-key' }).open({
    ...createVoiceScope(),
    format: mono(24000),
    voice: 'alloy',
  })
  await synthesis.write('失敗テスト')
  const failing = assert.rejects(synthesis.flush(), { code: 'provider_failed' })
  const ws = FakeWebSocket.sockets[0]
  ws.options.onWritable(4096)
  ws.deliverJson({ type: 'session.created' })
  ws.deliverJson({ type: 'response.done', response: { status: 'failed' } })
  assert.equal(ws.closed, 0)
  Timer.advance(0)
  await failing
  assert.equal(ws.closed, 1)
  await synthesis.close()
})

test('Realtime consumer failure aborts synthesis before another network event', async () => {
  const session = await OpenAISpeechTTS.create({ apiKey: 'test' }).open({
    ...createVoiceScope(),
    format: mono(24000),
    voice: 'alloy',
  })
  const failure = new Error('consumer failed')
  readSource(session.output, async () => {
    throw failure
  })
  await session.write('consumer')
  const failed = assert.rejects(session.endInput(), failure)
  const ws = FakeWebSocket.sockets[0]
  ws.deliverJson({ type: 'response.output_audio.delta', delta: 'AQI=' })
  await new Promise<void>((resolve) => setImmediate(resolve))
  Timer.advance(0)
  await failed
  assert.equal(ws.closed, 1)
  await session.close()
})

test('default OpenAISpeechTTS rejects incomplete Realtime response after partial audio', async () => {
  const synthesis = await OpenAISpeechTTS.create({ apiKey: 'test-key' }).open({
    ...createVoiceScope(),
    format: mono(24000),
    voice: 'alloy',
  })
  await synthesis.write('途中終了')
  const failing = assert.rejects(synthesis.flush(), { code: 'provider_failed' })
  const ws = FakeWebSocket.sockets[0]
  ws.options.onWritable(4096)
  ws.deliverJson({ type: 'session.created' })
  ws.deliverJson({
    type: 'response.output_audio.delta',
    delta: Buffer.from([1, 0, 2, 0]).toString('base64'),
  })
  ws.deliverJson({ type: 'response.done', response: { status: 'incomplete' } })
  Timer.advance(0)
  await failing
  assert.equal(ws.closed, 1)
  await synthesis.close()
})

test('default OpenAISpeechTTS reassembles split UTF-8 frames and enforces drain deadline on stalled consumer', async () => {
  const synthesis = await OpenAISpeechTTS.create({ apiKey: 'test-key' }).open({
    ...createVoiceScope(),
    format: mono(24000),
    voice: 'alloy',
  })
  readSource(synthesis.output, () => new Promise<void>(() => {}))
  await synthesis.write('明日の予定')
  const failing = assert.rejects(synthesis.flush(), { code: 'deadline_exceeded' })
  const ws = FakeWebSocket.sockets[0]
  ws.options.onWritable(4096)

  // Split a 3-byte Japanese UTF-8 character across two WebSocket reads
  const createdBytes = new TextEncoder().encode(JSON.stringify({ type: 'session.created', note: '明日' }))
  const splitAt = createdBytes.indexOf(0xe6) + 1
  assert.ok(splitAt > 0 && splitAt < createdBytes.length)
  ws.deliverRaw(createdBytes.subarray(0, splitAt), true)
  ws.deliverRaw(createdBytes.subarray(splitAt), false)
  assert.equal(ws.sent.length, 1)

  ws.deliverJson({
    type: 'response.output_audio.delta',
    delta: Buffer.from([1, 0, 2, 0]).toString('base64'),
  })
  ws.deliverJson({ type: 'response.done', response: { status: 'completed' } })
  // Drain deadline fires when consumer never settles
  Timer.advance(45000)
  Timer.advance(0)
  await failing
  assert.equal(ws.closed, 1)
  await synthesis.close()
})

test('Realtime synthesis rejects a completed response ending in half a sample', async () => {
  const session = await OpenAISpeechTTS.create({ apiKey: 'test' }).open({
    ...createVoiceScope(),
    format: mono(24000),
    voice: 'alloy',
  })
  await session.write('tail')
  const failed = assert.rejects(session.endInput(), { code: 'provider_failed' })
  const ws = FakeWebSocket.sockets[0]
  ws.deliverJson({ type: 'response.output_audio.delta', delta: 'AQID' })
  ws.deliverJson({ type: 'response.done', response: { status: 'completed' } })
  Timer.advance(0)
  await failed
  assert.equal(ws.closed, 1)
  await session.close()
})

for (const termination of ['close', 'error'] as const) {
  test(`Realtime synthesis drains after transport ${termination} without closing the socket twice`, async () => {
    const session = await OpenAISpeechTTS.create({ apiKey: 'test' }).open({
      ...createVoiceScope(),
      format: mono(24000),
      voice: 'alloy',
    })
    let release!: () => void
    readSource(
      session.output,
      () =>
        new Promise<void>((resolve) => {
          release = resolve
        }),
    )
    await session.write('drain')
    const finished = session.endInput()
    const ws = FakeWebSocket.sockets[0]
    ws.deliverJson({ type: 'response.output_audio.delta', delta: 'AQI=' })
    ws.deliverJson({ type: 'response.done', response: { status: 'completed' } })
    ws.close()
    if (termination === 'close') ws.options.onClose?.()
    else ws.options.onError(new Error('peer reset'))
    await new Promise<void>((resolve) => setImmediate(resolve))
    release()
    await new Promise<void>((resolve) => setImmediate(resolve))
    Timer.advance(0)
    await finished
    assert.equal(ws.closed, 1)
    await session.close()
  })
}

for (const termination of ['cancel', 'deadline'] as const) {
  test(`Realtime synthesis ignores stale DNS after ${termination} during a retry`, async () => {
    const provider = OpenAISpeechTTS.create({ apiKey: 'test' })
    const open = () => provider.open({ ...createVoiceScope(), format: mono(24000), voice: 'alloy' })
    const first = await open()
    await first.write('first')
    const failed = assert.rejects(first.endInput(), {
      code: termination === 'cancel' ? 'cancelled' : 'deadline_exceeded',
    })
    const closing = termination === 'cancel' ? first.close() : undefined
    if (!closing) Timer.advance(45000)
    const next = await open()
    await next.write('second')
    const finished = next.endInput()
    const [previous, current] = FakeWebSocket.sockets
    DNS.pending[0].onResolved('api.openai.com', '127.0.0.1')
    DNS.pending[0].onError(new Error('stale'))
    DNS.pending[1].onResolved('api.openai.com', '127.0.0.1')
    assert.equal(previous.connected, false)
    assert.equal(current.connected, true)
    current.deliverJson({ type: 'response.output_audio.delta', delta: 'AQI=' })
    current.deliverJson({ type: 'response.done', response: { status: 'completed' } })
    await new Promise<void>((resolve) => setImmediate(resolve))
    Timer.advance(0)
    await Promise.all([failed, closing, finished])
    assert.equal(previous.closed, 1)
    assert.equal(current.closed, 1)
    await first.close()
    await next.close()
  })
}

test('Realtime synthesis resumes deferred reads after a slow PCM consumer catches up', async () => {
  const session = await OpenAISpeechTTS.create({ apiKey: 'test' }).open({
    ...createVoiceScope(),
    format: mono(24000),
    voice: 'alloy',
  })
  let bytes = 0
  const gate = Promise.withResolvers<void>()
  readSource(session.output, async (chunk) => {
    await gate.promise
    bytes += chunk.byteLength
  })
  await session.write('burst')
  const done = session.endInput()
  const socket = FakeWebSocket.sockets[0]
  const burst = { type: 'response.output_audio.delta', delta: Buffer.alloc(32768).toString('base64') }
  socket.deliverJson(burst)
  socket.deliverJson(burst)
  await new Promise<void>((resolve) => setImmediate(resolve))
  assert.equal(bytes, 0)
  assert.equal(socket.reads, 1)
  gate.resolve()
  await new Promise<void>((resolve) => setImmediate(resolve))
  assert.equal(socket.reads, 2)
  assert.equal(bytes, 65536)
  socket.deliverJson({ type: 'response.done', response: { status: 'completed' } })
  await new Promise<void>((resolve) => setImmediate(resolve))
  Timer.advance(0)
  await done
  await session.close()
})

test('Realtime synthesis rejects a failed deferred socket read without waiting for timeout', async () => {
  const session = await OpenAISpeechTTS.create({ apiKey: 'test' }).open({
    ...createVoiceScope(),
    format: mono(24000),
    voice: 'alloy',
  })
  readSource(session.output, async () => {})
  await session.write('read failure')
  const failure = new Error('deferred read failed')
  const rejected = assert.rejects(session.endInput(), failure)
  const socket = FakeWebSocket.sockets[0]
  socket.deliverJson({ type: 'response.output_audio.delta', delta: Buffer.alloc(32768).toString('base64') })
  socket.read = () => {
    throw failure
  }
  socket.deliverJson({ type: 'response.done', response: { status: 'completed' } })
  await new Promise<void>((resolve) => setImmediate(resolve))
  Timer.advance(0)
  await rejected
  assert.equal(socket.closed, 1)
  await session.close()
})
