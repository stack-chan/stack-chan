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
