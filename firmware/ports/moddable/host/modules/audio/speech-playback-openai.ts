/* eslint-disable prefer-const */

import { createRealtimeReader, guardRealtimeNetwork } from 'realtimeConversation/http-core'
import OpenAIStreamer from 'openaistreamer'
import AudioOut from 'pins/audioout'
import { runSpeechPlayback } from 'speech-playback-lifecycle'
import type { SpeechCompletion, SpeechDoneListener, SpeechPlaybackListener } from 'speech-playback-types'
import Timer from 'timer'

/* global trace, SharedArrayBuffer */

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
  if (cleaned.length % 4 !== 0) throw new Error('invalid base64 audio delta')
  const padding = cleaned.endsWith('==') ? 2 : cleaned.endsWith('=') ? 1 : 0
  const output = new Uint8Array((cleaned.length * 3) / 4 - padding)
  let out = 0
  for (let i = 0; i < cleaned.length; i += 4) {
    const a = BASE64_ALPHABET.indexOf(cleaned[i])
    const b = BASE64_ALPHABET.indexOf(cleaned[i + 1])
    const c = cleaned[i + 2] === '=' ? 0 : BASE64_ALPHABET.indexOf(cleaned[i + 2])
    const d = cleaned[i + 3] === '=' ? 0 : BASE64_ALPHABET.indexOf(cleaned[i + 3])
    if (a < 0 || b < 0 || c < 0 || d < 0) throw new Error('invalid base64 audio delta')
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
  throw new Error('UTF-8 decoder unavailable')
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

function buildRealtimeInstructions(instructions: string): string {
  const base = 'Read the user text verbatim without adding, omitting, answering, or translating anything.'
  const extra = instructions.trim()
  return extra ? `${base}\n${extra}` : base
}

export type SpeechPlaybackOptions = {
  onPlayed?: SpeechPlaybackListener
  onDone?: SpeechDoneListener
  token: string
  model?: string
  voice?: string
  speed?: number
  instructions?: string
  volume?: number
}

export class SpeechPlayback {
  audio?: AudioOut
  onPlayed?: SpeechPlaybackListener
  onDone?: SpeechDoneListener
  token: string
  model: string
  voice: string
  speed: number
  instructions: string
  volume: number
  streaming: boolean
  cancel?: () => void
  constructor(props: SpeechPlaybackOptions) {
    this.onPlayed = props.onPlayed
    this.onDone = props.onDone
    this.streaming = false
    this.token = props.token
    this.model = props.model ?? DEFAULT_OPENAI_TTS_MODEL
    this.voice = props.voice ?? 'alloy'
    this.speed = props.speed ?? 1
    this.instructions = props.instructions ?? ''
    this.volume = props.volume ?? 0.5
  }
  stream(text: string, volume?: number, callback?: SpeechCompletion): void {
    runSpeechPlayback(this, callback, (lifecycle) => {
      const audio = lifecycle.openAudio({ streams: 1, bitsPerSample: 16, sampleRate: 24000 }, volume ?? this.volume)
      if (!isRealtimeSpeechModel(this.model)) {
        lifecycle.attach(
          new OpenAIStreamer({
            input: text,
            key: this.token,
            model: this.model,
            voice: this.voice,
            speed: this.speed,
            instructions: this.instructions,
            response_format: 'wav',
            audio: {
              out: audio,
              stream: 0,
            },
            onPlayed: lifecycle.onPlayed,
            onReady: lifecycle.onReady,
            onError: lifecycle.onError,
            onDone: lifecycle.onDone,
          }),
        )
        return
      }

      this.cancel = () => lifecycle.fail(new Error('speech playback cancelled'))
      lifecycle.addCleanup(() => {
        this.cancel = undefined
      })
      const network = device.network?.wss
      const WebSocketClient = network?.io
      if (!network || !WebSocketClient) {
        throw new Error('OpenAI Realtime TTS requires device.network.wss')
      }

      const TAIL_SILENCE_BYTES = 4096
      const MAX_QUEUED_PCM_BYTES = 192 * 1024
      let ws: WebSocketInstance | undefined
      let closed = false
      let started = false
      let receivedAudio = false
      let doneReceived = false
      let tailQueued = false
      let drainError: Error | undefined
      let writable = 0
      const capacity = audio.length(0)
      let queuedBytes = 0
      let responseRequested = false
      let textChunks: Uint8Array[] = []
      let pendingByte: Uint8Array | undefined
      const pendingSends: ArrayBuffer[] = []
      let sendOffset = 0
      const pendingChunks: SharedArrayBuffer[] = []
      const inFlight: SharedArrayBuffer[] = []
      let poll: ReturnType<typeof Timer.repeat> | undefined
      let playing: SharedArrayBuffer | undefined
      let timer: ReturnType<typeof Timer.set> | undefined

      const clearTimer = () => {
        if (timer !== undefined) {
          Timer.clear(timer)
          timer = undefined
        }
      }

      const closeSocket = () => {
        if (closed) return
        closed = true
        clearTimer()
        pendingSends.length = 0
        pendingChunks.length = 0
        if (poll !== undefined) Timer.clear(poll)
        queuedBytes = 0
        if (ws) {
          Timer.set(() => {
            try {
              ws?.close()
              ws = undefined
            } catch {
              // Ignore close errors on already-closed sockets.
            }
          })
        }
      }

      const flushSend = () => {
        if (closed || !ws || pendingSends.length === 0 || writable <= 0) return
        while (!closed && ws && pendingSends.length > 0 && writable > 0) {
          const current = pendingSends[0]
          const remaining = current.byteLength - sendOffset
          const size = Math.min(writable, remaining)
          if (size <= 0) return
          const slice = current.slice(sendOffset, sendOffset + size)
          sendOffset += size
          const more = sendOffset < current.byteLength
          if (!more) {
            pendingSends.shift()
            sendOffset = 0
          }
          try {
            writable = ws.write(slice, { binary: false, more })
          } catch (error) {
            lifecycle.onError(error)
            return
          }
        }
      }

      const sendEvent = (event: Record<string, unknown>) => {
        pendingSends.push(ArrayBuffer.fromString(JSON.stringify(event)))
        flushSend()
      }

      const sendResponseCreate = () => {
        if (responseRequested) return
        responseRequested = true
        sendEvent({
          type: 'response.create',
          response: {
            conversation: 'none',
            output_modalities: ['audio'],
            instructions: buildRealtimeInstructions(this.instructions),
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
                voice: normalizeRealtimeVoice(this.voice),
              },
            },
          },
        })
      }

      const drainAudioQueue = () => {
        if (closed) return
        try {
          const free = audio.length(0)
          const consumed = inFlight.length - (capacity - free)
          for (const completed of inFlight.splice(0, consumed)) queuedBytes -= completed.byteLength
          while (pendingChunks.length && inFlight.length < capacity) {
            const pcm = pendingChunks.shift()
            if (!pcm) break
            audio.enqueue(0, AudioOut.RawSamples, pcm as unknown as HostBuffer)
            inFlight.push(pcm)
          }
          if (doneReceived && !tailQueued && inFlight.length < capacity) {
            const silence = new SharedArrayBuffer(TAIL_SILENCE_BYTES)
            audio.enqueue(0, AudioOut.RawSamples, silence as unknown as HostBuffer)
            inFlight.push(silence)
            queuedBytes += silence.byteLength
            tailQueued = true
          }
          if (!started && inFlight.length) {
            started = true
            lifecycle.onReady(true)
          }
          if (tailQueued && !inFlight.length) {
            if (drainError) lifecycle.onError(drainError)
            else lifecycle.onDone()
            return
          }
          if (playing !== inFlight[0]) {
            playing = inFlight[0]
            if (playing && !(tailQueued && inFlight.length === 1)) lifecycle.onPlayed(playing)
            else lifecycle.onPower(0)
          }
          if (!closed && consumed > 0) {
            if (!doneReceived && timer !== undefined) Timer.schedule(timer, 45000)
            reader.resume()
          }
          if (!closed && poll === undefined && inFlight.length) poll = Timer.repeat(drainAudioQueue, 10)
        } catch (error) {
          lifecycle.onError(error)
        }
      }

      lifecycle.addCleanup(closeSocket)
      timer = Timer.set(() => lifecycle.onError(new Error('OpenAI Realtime TTS timeout')), 45000)

      const reader = createRealtimeReader(
        () => queuedBytes >= 32768 || pendingChunks.length >= 32,
        (count, options) => {
          if (closed || !ws) return
          const frame = ws.read(count)
          if (options?.binary || doneReceived) return
          if (frame.byteLength > 0) textChunks.push(new Uint8Array(frame))
          if (options?.more) return
          const chunks = textChunks
          textChunks = []
          let event: Record<string, unknown>
          try {
            const raw = decodeUtf8(concatBuffers(chunks))
            event = JSON.parse(raw) as Record<string, unknown>
          } catch {
            lifecycle.onError(new Error('invalid realtime speech JSON'))
            return
          }
          if (event.type === 'error') {
            const detail =
              event.error && typeof event.error === 'object'
                ? String((event.error as { message?: unknown }).message ?? 'realtime speech error')
                : 'realtime speech error'
            lifecycle.onError(new Error(detail))
            return
          }
          if (event.type === 'session.created') {
            if (this.speed !== 1) {
              sendEvent({
                type: 'session.update',
                session: {
                  type: 'realtime',
                  audio: {
                    output: {
                      format: { type: 'audio/pcm', rate: 24000 },
                      voice: normalizeRealtimeVoice(this.voice),
                      speed: Number.isFinite(this.speed) ? Math.min(1.5, Math.max(0.25, this.speed)) : 1,
                    },
                  },
                },
              })
            } else {
              sendResponseCreate()
            }
            return
          }
          if (event.type === 'session.updated') {
            sendResponseCreate()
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
                if (queuedBytes + evenLength > MAX_QUEUED_PCM_BYTES) {
                  lifecycle.onError(new Error('realtime speech playback buffer exceeded'))
                  return
                }
                receivedAudio = true
                const blockBytes = 4096
                for (let offset = 0; offset < evenLength; offset += blockBytes) {
                  const pcm = combined.subarray(offset, Math.min(offset + blockBytes, evenLength))
                  const shared = new SharedArrayBuffer(pcm.byteLength)
                  new Uint8Array(shared).set(pcm)
                  pendingChunks.push(shared)
                }
                queuedBytes += evenLength
                drainAudioQueue()
              }
            } catch (error) {
              lifecycle.onError(error)
            }
            return
          }
          if (event.type === 'response.done') {
            const response =
              event.response && typeof event.response === 'object'
                ? (event.response as { status?: unknown })
                : undefined
            if (response?.status !== 'completed') {
              lifecycle.onError(new Error(`realtime speech ${String(response?.status ?? 'unknown')}`))
              return
            }
            if (pendingByte) {
              drainError = new Error('realtime speech ended with an incomplete PCM sample')
            }
            if (!receivedAudio) {
              lifecycle.onError(drainError ?? new Error('realtime speech produced no audio'))
              return
            }
            doneReceived = true
            clearTimer()
            timer = Timer.set(() => lifecycle.onError(new Error('Realtime audio drain timeout')), 15000)
            drainAudioQueue()
          }
        },
      )
      ws = new WebSocketClient({
        ...guardRealtimeNetwork(network, () => closed),
        host: 'api.openai.com',
        port: 443,
        path: `/v1/realtime?model=${encodeURIComponent(this.model)}`,
        headers: [['Authorization', `Bearer ${this.token}`]],
        onWritable(count) {
          writable = count
          flushSend()
        },
        onReadable: reader.onReadable,
        onControl(opcode) {
          if (WebSocketClient.close !== undefined && opcode === WebSocketClient.close && !closed && !doneReceived) {
            lifecycle.onError(new Error('realtime speech closed early'))
          }
        },
        onError(error) {
          ws = undefined
          if (!closed && !doneReceived) lifecycle.onError(error ?? new Error('realtime speech error'))
        },
        onClose() {
          ws = undefined
          if (!closed && !doneReceived) lifecycle.onError(new Error('realtime speech closed early'))
        },
      })
    })
  }
}
