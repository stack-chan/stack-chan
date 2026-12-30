import { createRealtimeReader, guardRealtimeNetwork } from 'realtimeConversation/http-core'
import Timer from 'timer'

export const DEFAULT_OPENAI_TTS_MODEL = 'gpt-realtime-2.1-mini'
const LEGACY_REALTIME_VOICE_FALLBACK: Readonly<Record<string, string>> = {
  fable: 'ballad',
  nova: 'coral',
  onyx: 'ash',
}
const BASE64_ALPHABET = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/'

export function isRealtimeSpeechModel(model: string): boolean {
  const normalized = model.trim().toLowerCase()
  return normalized.startsWith('gpt-realtime') || normalized.includes('realtime')
}

export function normalizeRealtimeVoice(voice: string): string {
  const trimmed = voice.trim()
  return LEGACY_REALTIME_VOICE_FALLBACK[trimmed.toLowerCase()] ?? trimmed
}

export function decodeBase64(encoded: string, makeError: (message: string) => Error = Error): Uint8Array {
  const native = Uint8Array as typeof Uint8Array & { fromBase64?: (text: string) => Uint8Array }
  if (native.fromBase64) return native.fromBase64(encoded)
  const cleaned = encoded.replace(/\s+/g, '')
  if (cleaned.length % 4 !== 0) throw makeError('invalid base64 audio delta')
  const padding = cleaned.endsWith('==') ? 2 : cleaned.endsWith('=') ? 1 : 0
  const output = new Uint8Array((cleaned.length * 3) / 4 - padding)
  let out = 0
  for (let i = 0; i < cleaned.length; i += 4) {
    const a = BASE64_ALPHABET.indexOf(cleaned[i])
    const b = BASE64_ALPHABET.indexOf(cleaned[i + 1])
    const c = cleaned[i + 2] === '=' ? 0 : BASE64_ALPHABET.indexOf(cleaned[i + 2])
    const d = cleaned[i + 3] === '=' ? 0 : BASE64_ALPHABET.indexOf(cleaned[i + 3])
    if (a < 0 || b < 0 || c < 0 || d < 0) throw makeError('invalid base64 audio delta')
    const triple = (a << 18) | (b << 12) | (c << 6) | d
    output[out++] = (triple >> 16) & 0xff
    if (cleaned[i + 2] !== '=') output[out++] = (triple >> 8) & 0xff
    if (cleaned[i + 3] !== '=') output[out++] = triple & 0xff
  }
  return output
}

export function decodeUtf8(buffer: ArrayBuffer, makeError: (message: string) => Error = Error): string {
  const fromArrayBuffer = (String as unknown as { fromArrayBuffer?: (value: ArrayBuffer) => string }).fromArrayBuffer
  if (typeof fromArrayBuffer === 'function') return fromArrayBuffer(buffer)
  const Decoder = (globalThis as unknown as { TextDecoder?: new () => { decode(value: Uint8Array): string } })
    .TextDecoder
  if (Decoder) return new Decoder().decode(new Uint8Array(buffer))
  throw makeError('UTF-8 decoder unavailable')
}

export function concatBuffers(chunks: Uint8Array[]): ArrayBuffer {
  if (chunks.length === 1 && chunks[0].byteOffset === 0 && chunks[0].byteLength === chunks[0].buffer.byteLength) {
    return chunks[0].buffer as ArrayBuffer
  }
  let total = 0
  for (const chunk of chunks) total += chunk.byteLength
  const merged = new Uint8Array(total)
  let offset = 0
  for (const chunk of chunks) {
    merged.set(chunk, offset)
    offset += chunk.byteLength
  }
  return merged.buffer
}

type WebSocketInstance = {
  read(count: number): ArrayBuffer
  write(data: ArrayBuffer, options?: { binary?: boolean; more?: boolean }): number
  close(): void
}
type WebSocketConstructor = {
  new (options: {
    host: string
    port: number
    path: string
    headers?: Array<[string, string]>
    onReadable(count: number, options?: { binary?: boolean; more?: boolean }): void
    onWritable(count: number): void
    onControl?(opcode: number, data: ArrayBuffer): void
    onError(error?: unknown): void
    onClose?(): void
  }): WebSocketInstance
  readonly close?: number
}
type WebSocketNetwork = {
  io?: WebSocketConstructor
  [key: string]: unknown
}

declare const device: {
  network?: {
    wss?: WebSocketNetwork
  }
}

function buildRealtimeInstructions(instructions: string): string {
  const base = 'Read the user text verbatim without adding, omitting, answering, or translating anything.'
  const extra = instructions.trim()
  return extra ? `${base}\n${extra}` : base
}

type RealtimeSpeechOptions = {
  apiKey: string
  model: string
  voice: string
  text: string
  speed?: number
  instructions?: string
  providerError?: (message: string) => Error
  unsupportedError?: (message: string) => Error
  timeoutError?: () => Error
  partialError?: () => Error
  isFull(): boolean
  onPcm(chunk: Uint8Array): void
  onDone(error?: Error): void
  onError(error: unknown): void
}

export function createRealtimeSpeech(options: RealtimeSpeechOptions) {
  const { apiKey, model, voice, text, speed = 1, instructions = '', providerError = Error } = options
  let ws: WebSocketInstance | undefined
  let timer: ReturnType<typeof Timer.set> | undefined
  let closed = false
  let socketClosed = false
  let done = false
  let receivedAudio = false
  let responseRequested = false
  let writable = 0
  let sendOffset = 0
  const pendingSends: ArrayBuffer[] = []
  let textChunks: Uint8Array[] = []
  let pendingByte: number | undefined

  function close(onClosed?: (error?: unknown) => void) {
    if (closed) return
    closed = true
    if (timer !== undefined) Timer.clear(timer)
    pendingSends.length = 0
    textChunks.length = 0
    Timer.set(() => {
      try {
        if (!socketClosed) ws?.close()
      } catch (error) {
        onClosed?.(error)
        return
      }
      onClosed?.()
    })
  }

  function fail(error: unknown) {
    if (!closed && !done) options.onError(error)
  }

  function flushSend() {
    try {
      while (!closed && !done && ws && pendingSends.length && writable > 0) {
        const current = pendingSends[0]
        const end = Math.min(current.byteLength, sendOffset + writable)
        const slice = current.slice(sendOffset, end)
        const more = end < current.byteLength
        sendOffset = more ? end : 0
        if (!more) pendingSends.shift()
        writable = ws.write(slice, { binary: false, more })
      }
    } catch (error) {
      fail(error)
    }
  }

  function sendEvent(event: Record<string, unknown>) {
    pendingSends.push(ArrayBuffer.fromString(JSON.stringify(event)))
    flushSend()
  }

  function requestAudio(updateSpeed: boolean) {
    if (responseRequested) return
    const output = { format: { type: 'audio/pcm', rate: 24000 }, voice: normalizeRealtimeVoice(voice) }
    if (updateSpeed && speed !== 1) {
      const rate = Number.isFinite(speed) ? Math.min(1.5, Math.max(0.25, speed)) : 1
      sendEvent({
        type: 'session.update',
        session: { type: 'realtime', audio: { output: { ...output, speed: rate } } },
      })
      return
    }
    responseRequested = true
    sendEvent({
      type: 'response.create',
      response: {
        conversation: 'none',
        output_modalities: ['audio'],
        instructions: buildRealtimeInstructions(instructions),
        input: [{ type: 'message', role: 'user', content: [{ type: 'input_text', text }] }],
        audio: { output },
      },
    })
  }

  function acceptDelta(delta: string) {
    let pcm = decodeBase64(delta, providerError)
    if (pendingByte !== undefined) {
      const combined = new Uint8Array(pcm.length + 1)
      combined[0] = pendingByte
      combined.set(pcm, 1)
      pcm = combined
    }
    const length = pcm.length - (pcm.length % 2)
    pendingByte = length < pcm.length ? pcm[length] : undefined
    if (length) {
      receivedAudio = true
      options.onPcm(pcm.subarray(0, length))
    }
  }

  function handleEvent(event: Record<string, unknown>) {
    switch (event.type) {
      case 'error': {
        const error = event.error as { message?: unknown } | undefined
        throw providerError(String(error?.message ?? 'realtime speech error'))
      }
      case 'session.created':
      case 'session.updated':
        requestAudio(event.type === 'session.created')
        break
      case 'response.output_audio.delta':
      case 'response.audio.delta':
        if (typeof event.delta === 'string' && event.delta.length) acceptDelta(event.delta)
        break
      case 'response.done': {
        const status = (event.response as { status?: unknown } | undefined)?.status
        if (status !== 'completed') throw providerError(`realtime speech ${String(status ?? 'unknown')}`)
        const partial =
          pendingByte === undefined
            ? undefined
            : (options.partialError?.() ?? new Error('realtime speech ended with an incomplete PCM sample'))
        if (!receivedAudio) throw partial ?? providerError('realtime speech produced no audio')
        done = true
        if (timer !== undefined) Timer.clear(timer)
        timer = undefined
        options.onDone(partial)
        break
      }
    }
  }

  const reader = createRealtimeReader(options.isFull, (count, flags) => {
    if (closed || done || !ws || socketClosed) return
    try {
      const frame = ws.read(count)
      if (!frame) throw providerError('missing Realtime frame')
      if (flags?.binary) return
      if (frame.byteLength) textChunks.push(new Uint8Array(frame))
      if (flags?.more) return
      const chunks = textChunks
      textChunks = []
      let event: Record<string, unknown>
      try {
        event = JSON.parse(decodeUtf8(concatBuffers(chunks), providerError))
      } catch {
        throw providerError('invalid realtime speech JSON')
      }
      handleEvent(event)
    } catch (error) {
      options.onError(error)
    }
  })

  function start() {
    const network = device.network?.wss
    const WebSocketClient = network?.io
    if (!network || !WebSocketClient) {
      throw (options.unsupportedError ?? Error)('OpenAI Realtime TTS requires device.network.wss')
    }
    timer = Timer.set(() => fail(options.timeoutError?.() ?? new Error('OpenAI Realtime TTS timeout')), 45000)
    ws = new WebSocketClient({
      ...guardRealtimeNetwork(network, () => closed || socketClosed),
      host: 'api.openai.com',
      port: 443,
      path: `/v1/realtime?model=${encodeURIComponent(model)}`,
      headers: [['Authorization', `Bearer ${apiKey}`]],
      onWritable(count) {
        writable = count
        flushSend()
      },
      onReadable: reader.onReadable,
      onControl(opcode) {
        if (WebSocketClient.close !== undefined && opcode === WebSocketClient.close) {
          fail(providerError('realtime speech closed early'))
        }
      },
      onError(error) {
        socketClosed = true
        fail(error ?? providerError('realtime speech error'))
      },
      onClose() {
        socketClosed = true
        fail(providerError('realtime speech closed early'))
      },
    })
  }

  function resume() {
    if (closed || done) return
    if (timer !== undefined) Timer.schedule(timer, 45000)
    reader.resume()
  }

  return { start, resume, close }
}
