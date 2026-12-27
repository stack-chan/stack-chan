import {
  createClosingClient,
  createRealtimeReader,
  guardRealtimeNetwork,
  guardSocketCallbacks,
} from 'realtimeConversation/http-core'
import type HTTPClient from 'embedded:network/http/client'
import type { HTTPClientProvider } from 'embedded:network/http/client'
import Headers from 'headers'
import type { PcmFormat, STT, TTS, VoiceSignal } from 'stackchan/voice/contracts'
import { createPcmSink, createPcmSource } from 'stackchan/voice/media'
import { createPcmBodyReader } from 'stackchan/voice/pcm-http'
import { createVoiceScope, requireActive, voiceError } from 'stackchan/voice/scope'
import Whisper from 'stt-whisper'
import Timer from 'timer'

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
  network: {
    https: { client: HTTPClientProvider }
    wss?: WebSocketNetwork
  }
}

export const DEFAULT_OPENAI_TTS_MODEL = 'gpt-realtime-2.1-mini'
const LEGACY_REALTIME_VOICE_FALLBACK: Readonly<Record<string, string>> = {
  fable: 'ballad',
  nova: 'coral',
  onyx: 'ash',
}
const BASE64_ALPHABET = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/'

function isRealtimeSpeechModel(model: string): boolean {
  const normalized = model.trim().toLowerCase()
  return normalized.startsWith('gpt-realtime') || normalized.includes('realtime')
}

function normalizeRealtimeVoice(voice: string): string {
  const trimmed = voice.trim()
  return LEGACY_REALTIME_VOICE_FALLBACK[trimmed.toLowerCase()] ?? trimmed
}

function decodeBase64(encoded: string): Uint8Array {
  const native = Uint8Array as typeof Uint8Array & { fromBase64?: (text: string) => Uint8Array }
  if (native.fromBase64) return native.fromBase64(encoded)
  const cleaned = encoded.replace(/\s+/g, '')
  if (cleaned.length % 4 !== 0) throw voiceError('provider_failed', 'invalid base64 audio delta')
  const padding = cleaned.endsWith('==') ? 2 : cleaned.endsWith('=') ? 1 : 0
  const output = new Uint8Array((cleaned.length * 3) / 4 - padding)
  let out = 0
  for (let i = 0; i < cleaned.length; i += 4) {
    const a = BASE64_ALPHABET.indexOf(cleaned[i])
    const b = BASE64_ALPHABET.indexOf(cleaned[i + 1])
    const c = cleaned[i + 2] === '=' ? 0 : BASE64_ALPHABET.indexOf(cleaned[i + 2])
    const d = cleaned[i + 3] === '=' ? 0 : BASE64_ALPHABET.indexOf(cleaned[i + 3])
    if (a < 0 || b < 0 || c < 0 || d < 0) throw voiceError('provider_failed', 'invalid base64 audio delta')
    const triple = (a << 18) | (b << 12) | (c << 6) | d
    output[out++] = (triple >> 16) & 0xff
    if (cleaned[i + 2] !== '=') output[out++] = (triple >> 8) & 0xff
    if (cleaned[i + 3] !== '=') output[out++] = triple & 0xff
  }
  return output
}

function decodeUtf8(buffer: ArrayBuffer): string {
  const fromArrayBuffer = (String as unknown as { fromArrayBuffer?: (value: ArrayBuffer) => string }).fromArrayBuffer
  if (typeof fromArrayBuffer === 'function') return fromArrayBuffer(buffer)
  const Decoder = (globalThis as unknown as { TextDecoder?: new () => { decode(value: Uint8Array): string } })
    .TextDecoder
  if (Decoder) return new Decoder().decode(new Uint8Array(buffer))
  throw voiceError('provider_failed', 'UTF-8 decoder unavailable')
}

function concatBuffers(chunks: Uint8Array[]): ArrayBuffer {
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

function waveHeader(bytes: Uint8Array, format: PcmFormat, length: number) {
  const header = new DataView(bytes.buffer, bytes.byteOffset, 44)
  const tag = (at: number, s: string) => {
    for (let i = 0; i < s.length; i++) bytes[at + i] = s.charCodeAt(i)
  }
  tag(0, 'RIFF')
  header.setUint32(4, 36 + length, true)
  tag(8, 'WAVEfmt ')
  header.setUint32(16, 16, true)
  header.setUint16(20, 1, true)
  header.setUint16(22, format.channels, true)
  header.setUint32(24, format.sampleRate, true)
  header.setUint32(28, format.sampleRate * format.channels * 2, true)
  header.setUint16(32, format.channels * 2, true)
  header.setUint16(34, 16, true)
  tag(36, 'data')
  header.setUint32(40, length, true)
}

function createWhisperSTT(options: { apiKey: string; model?: string; language?: string; maxAudioBytes?: number }): STT {
  const whisper = new Whisper(options)
  const limit = options.maxAudioBytes ?? 192000
  if (!Number.isSafeInteger(limit) || limit <= 0) throw new RangeError('invalid speech buffer size')
  return {
    async open({ signal, format, onTranscript, utteranceId }) {
      requireActive(signal)
      // 録音PCMで固定容量のXS chunk領域を使い切らず、HTTPや応答解析の領域を残す
      let recording: Uint8Array = new Uint8Array(new SharedArrayBuffer(44 + limit))
      const scope = createVoiceScope(signal)
      let used = 44
      let completion: Promise<void> | undefined
      return {
        input: createPcmSink(format, (bytes) => {
          requireActive(scope.signal)
          if (completion || used + bytes.length > recording.length) throw voiceError('input_overrun')
          recording.set(bytes, used)
          used += bytes.length
        }),
        finish() {
          completion ??= Promise.resolve()
            .then(async () => {
              requireActive(scope.signal)
              if (used === 44) {
                onTranscript({ utteranceId, text: '', final: true })
                return
              }
              waveHeader(recording, format, used - 44)
              const result = await whisper.transcribe(recording.subarray(0, used), scope.signal)
              requireActive(scope.signal)
              if (result.success === false) throw voiceError('provider_failed', result.reason)
              onTranscript({ utteranceId, text: result.value, final: true })
            })
            .finally(scope.dispose)
          return completion
        },
        async close() {
          scope.abort()
          recording = new Uint8Array(0)
          await completion?.catch(() => {})
        },
      }
    },
  }
}

function streamSpeech(
  apiKey: string,
  body: ArrayBuffer,
  signal: VoiceSignal,
  consume: (bytes: Uint8Array) => void | Promise<void>,
) {
  return new Promise<void>((resolve, reject) => {
    let client: Pick<HTTPClient, 'request' | 'close'>,
      timer: ReturnType<typeof Timer.set>,
      offset = 0,
      receivedHeaders = false,
      closed = false
    const receiver = createPcmBodyReader(consume, finish)
    function finish(error?: unknown) {
      if (closed) return
      closed = true
      receiver.close()
      signal.removeEventListener('abort', abort)
      if (timer !== undefined) Timer.clear(timer)
      // TLSのコールバックを抜けてからソケットを閉じる
      Timer.set(() => {
        try {
          client?.close()
        } catch (closeError) {
          error ??= closeError
        }
        if (error) reject(error)
        else resolve()
      })
    }
    const abort = () => finish(signal.reason ?? voiceError('cancelled'))
    try {
      requireActive(signal)
      signal.addEventListener('abort', abort)
      timer = Timer.set(() => finish(voiceError('deadline_exceeded')), 45000)
      const provider = device.network.https.client
      const socket = provider.socket
      client = createClosingClient(provider.io, {
        ...provider,
        host: 'api.openai.com',
        port: 443,
        ...('TCP' in socket && socket.TCP
          ? { socket: { ...socket, TCP: { ...socket.TCP, io: guardSocketCallbacks(socket.TCP.io) } } }
          : {}),
        onError: (error) => receiver.done(error ?? voiceError('provider_failed')),
      })
      if (closed) return
      client.request({
        method: 'POST',
        path: '/v1/audio/speech',
        headers: new Headers([
          ['Authorization', `Bearer ${apiKey}`],
          ['Content-Type', 'application/json'],
          ['Content-Length', String(body.byteLength)],
        ]),
        onHeaders(status) {
          if (status !== 200) finish(voiceError('provider_failed', `speech HTTP ${status}`))
          else receivedHeaders = true
        },
        onWritable(count) {
          if (closed) return
          const size = Math.min(count, body.byteLength - offset)
          if (size > 0) {
            try {
              this.write(new DataView(body, offset, size))
              offset += size
            } catch (error) {
              finish(error)
            }
          }
        },
        onReadable(count) {
          receiver.ready(this, count)
        },
        onDone(error) {
          receiver.done(
            error ?? (receivedHeaders ? undefined : voiceError('provider_failed', 'speech HTTP closed early')),
          )
        },
      })
    } catch (error) {
      finish(error)
    }
  })
}

const MAX_REALTIME_PCM_BACKLOG_BYTES = 32768 + 65536

function streamRealtimeSpeech(
  apiKey: string,
  model: string,
  voice: string,
  text: string,
  signal: VoiceSignal,
  consume: (bytes: Uint8Array) => void | Promise<void>,
) {
  return new Promise<void>((resolve, reject) => {
    let ws: WebSocketInstance | undefined
    let timer: ReturnType<typeof Timer.set> | undefined
    let closed = false
    let receivedAudio = false
    let doneReceived = false
    let socketClosed = false
    let writable = 0
    let textChunks: Uint8Array[] = []
    let pendingByte: Uint8Array | undefined
    let pendingSend: ArrayBuffer | undefined
    let sendOffset = 0
    let bufferedBytes = 0
    let bufferedChunks = 0
    let consumeChain: Promise<void> = Promise.resolve()

    function clearTimer() {
      if (timer !== undefined) {
        Timer.clear(timer)
        timer = undefined
      }
    }

    function finish(error?: unknown) {
      if (closed) return
      closed = true
      signal.removeEventListener('abort', abort)
      clearTimer()
      Timer.set(() => {
        try {
          if (!socketClosed) ws?.close()
        } catch (closeError) {
          error ??= closeError
        }
        if (error) reject(error)
        else resolve()
      })
    }

    function flushSend() {
      if (closed || !ws || !pendingSend || writable <= 0) return
      const remaining = pendingSend.byteLength - sendOffset
      const size = Math.min(writable, remaining)
      if (size <= 0) return
      const slice = pendingSend.slice(sendOffset, sendOffset + size)
      sendOffset += size
      const more = sendOffset < pendingSend.byteLength
      if (!more) {
        pendingSend = undefined
        sendOffset = 0
      }
      try {
        writable = ws.write(slice, { binary: false, more })
      } catch (error) {
        finish(error)
      }
    }

    function sendEvent(event: Record<string, unknown>) {
      pendingSend = ArrayBuffer.fromString(JSON.stringify(event))
      sendOffset = 0
      flushSend()
    }

    const abort = () => finish(signal.reason ?? voiceError('cancelled'))
    try {
      requireActive(signal)
      const network = device.network.wss
      const WebSocketClient = network?.io
      if (!network || !WebSocketClient) {
        throw voiceError('unsupported_capability', 'OpenAI Realtime TTS requires device.network.wss')
      }
      signal.addEventListener('abort', abort)
      timer = Timer.set(() => finish(voiceError('deadline_exceeded')), 45000)
      const reader = createRealtimeReader(
        () => bufferedBytes >= 32768 || bufferedChunks >= 32,
        (count, options) => {
          if (closed || !ws) return
          try {
            const frame = ws.read(count)
            if (!frame) throw voiceError('provider_failed', 'missing Realtime frame')
            if (options?.binary || doneReceived) return
            if (frame.byteLength > 0) textChunks.push(new Uint8Array(frame))
          } catch (error) {
            finish(error)
            return
          }
          if (options?.more) return
          const chunks = textChunks
          textChunks = []
          let event: Record<string, unknown>
          try {
            const raw = decodeUtf8(concatBuffers(chunks))
            event = JSON.parse(raw) as Record<string, unknown>
          } catch {
            finish(voiceError('provider_failed', 'invalid realtime speech JSON'))
            return
          }
          if (event.type === 'error') {
            const detail =
              event.error && typeof event.error === 'object'
                ? String((event.error as { message?: unknown }).message ?? 'realtime speech error')
                : 'realtime speech error'
            finish(voiceError('provider_failed', detail))
            return
          }
          if (event.type === 'session.created') {
            sendEvent({
              type: 'response.create',
              response: {
                conversation: 'none',
                output_modalities: ['audio'],
                instructions:
                  'Read the user text verbatim without adding, omitting, answering, or translating anything.',
                input: [
                  {
                    type: 'message',
                    role: 'user',
                    content: [{ type: 'input_text', text }],
                  },
                ],
                audio: {
                  output: {
                    format: { type: 'audio/pcm', rate: 24000 },
                    voice: normalizeRealtimeVoice(voice),
                  },
                },
              },
            })
            return
          }
          if (
            (event.type === 'response.output_audio.delta' || event.type === 'response.audio.delta') &&
            typeof event.delta === 'string' &&
            event.delta.length > 0
          ) {
            try {
              const decoded = decodeBase64(event.delta)
              const combined = pendingByte
                ? (() => {
                    const merged = new Uint8Array(pendingByte.length + decoded.length)
                    merged.set(pendingByte)
                    merged.set(decoded, pendingByte.length)
                    return merged
                  })()
                : decoded
              const evenLength = combined.length - (combined.length % 2)
              pendingByte = evenLength < combined.length ? combined.slice(evenLength) : undefined
              if (evenLength > 0) {
                if (bufferedBytes + evenLength > MAX_REALTIME_PCM_BACKLOG_BYTES) {
                  finish(voiceError('resource_exhausted', 'realtime speech buffer exceeded'))
                  return
                }
                receivedAudio = true
                bufferedBytes += evenLength
                bufferedChunks++
                const chunk = combined.subarray(0, evenLength)
                consumeChain = consumeChain.then(async () => {
                  if (closed) return
                  try {
                    await consume(chunk)
                  } catch (error) {
                    finish(error)
                  } finally {
                    bufferedBytes -= evenLength
                    bufferedChunks--
                    if (!closed && !doneReceived) {
                      if (timer !== undefined) Timer.schedule(timer, 45000)
                      reader.resume()
                    }
                  }
                })
              }
            } catch (error) {
              finish(error)
            }
            return
          }
          if (event.type === 'response.done') {
            const response =
              event.response && typeof event.response === 'object'
                ? (event.response as { status?: unknown })
                : undefined
            if (response?.status !== 'completed') {
              finish(voiceError('provider_failed', `realtime speech ${String(response?.status ?? 'unknown')}`))
              return
            }
            if (pendingByte) {
              finish(voiceError('provider_failed', 'realtime speech ended with a partial PCM sample'))
              return
            }
            if (!receivedAudio) {
              finish(voiceError('provider_failed', 'realtime speech produced no audio'))
              return
            }
            doneReceived = true
            clearTimer()
            timer = Timer.set(() => finish(voiceError('deadline_exceeded')), 45000)
            consumeChain.then(
              () => finish(),
              (error) => finish(error),
            )
          }
        },
      )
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
          if (WebSocketClient.close !== undefined && opcode === WebSocketClient.close && !closed && !doneReceived) {
            finish(voiceError('provider_failed', 'realtime speech closed early'))
          }
        },
        onError(error) {
          socketClosed = true
          if (!doneReceived) finish(error ?? voiceError('provider_failed', 'realtime speech error'))
        },
        onClose() {
          socketClosed = true
          if (!closed && !doneReceived) finish(voiceError('provider_failed', 'realtime speech closed early'))
        },
      })
    } catch (error) {
      finish(error)
    }
  })
}

function createOpenAISpeechTTS(options: { apiKey: string; model?: string }): TTS {
  return {
    capabilities: { input: 'segmented', output: 'streaming' },
    async open({ signal, format, voice }) {
      requireActive(signal)
      if (format.sampleRate !== 24000 || format.channels !== 1)
        throw voiceError('unsupported_capability', 'OpenAI PCM uses 24 kHz mono')
      const scope = createVoiceScope(signal),
        source = createPcmSource(format)
      let text = '',
        sealed = false
      let active: Promise<void> | undefined
      let ending: Promise<void> | undefined
      let failure: unknown
      const abort = () => {
        sealed = true
        text = ''
        source.end(scope.signal.reason ?? voiceError('cancelled'))
      }
      scope.signal.addEventListener('abort', abort)
      function requireWritable() {
        requireActive(scope.signal)
        if (failure) throw failure
        if (sealed) throw voiceError('cancelled', 'speech input has ended')
      }
      function synthesize() {
        requireActive(scope.signal)
        if (failure) throw failure
        if (active) throw voiceError('device_busy', 'await the previous speech flush')
        if (!text) return Promise.resolve()
        const segment = text
        text = ''
        const model = options.model ?? DEFAULT_OPENAI_TTS_MODEL
        const stream = isRealtimeSpeechModel(model)
          ? streamRealtimeSpeech(options.apiKey, model, voice, segment, scope.signal, source.offer)
          : streamSpeech(
              options.apiKey,
              ArrayBuffer.fromString(JSON.stringify({ model, voice, input: segment, response_format: 'pcm' })),
              scope.signal,
              source.offer,
            )
        active = stream.then(
          () => {
            active = undefined
          },
          (error) => {
            active = undefined
            failure = error
            text = ''
            source.end(error)
            throw error
          },
        )
        return active
      }
      return {
        output: source.output,
        async write(part) {
          requireWritable()
          if (text.length + part.length > 4096) throw voiceError('resource_exhausted', 'speech text too long')
          text += part
        },
        async flush() {
          requireWritable()
          await synthesize()
        },
        endInput() {
          if (ending) return ending
          sealed = true
          ending = (async () => {
            try {
              if (active) await active
              await synthesize()
              source.end()
              scope.signal.removeEventListener('abort', abort)
              scope.dispose()
            } catch (error) {
              source.end(error)
              throw error
            }
          })()
          return ending
        },
        async close() {
          sealed = true
          text = ''
          scope.abort()
          source.end(voiceError('cancelled'))
          if (active) await active.catch(() => {})
        },
      }
    },
  }
}

export const WhisperSTT = { create: createWhisperSTT }
export const OpenAISpeechTTS = { create: createOpenAISpeechTTS }
