export const STACKCHAN_MAGIC = 0x5343
export const STACKCHAN_PROTOCOL_VERSION = 2
export const STACKCHAN_HEADER_BYTES = 20
export const STACKCHAN_CRC_BYTES = 4
export const STACKCHAN_MAX_PAYLOAD_BYTES = 4096

export {
  MediaSessionResult,
  STACKCHAN_CAPABILITIES,
  STACKCHAN_CONTROL_FRAME_INVARIANTS,
  STACKCHAN_MICROPHONE_SAMPLE_RATE,
  STACKCHAN_SPEAKER_SAMPLE_RATES,
  StackChanCapability,
  StackChanControl,
  StackChanErrorCode,
  StackChanStatus,
} from 'stackchan-usb-media-session'

export enum StackChanFrameType {
  CONTROL = 0,
  MICROPHONE_PCM = 1,
  SPEAKER_PCM = 2,
  EXPRESSION = 3,
  MOTION = 4,
  DIAGNOSTICS = 5,
  EVENT = 6,
}

export const StackChanEventFlag = {
  START: 1,
  END: 1 << 1,
} as const

export const STACKCHAN_MAX_EVENT_BYTES = 64 * 1024

export type StackChanFrame = {
  type: StackChanFrameType
  flags?: number
  streamId?: number
  sequence: number
  sampleRate?: number
  payload?: Uint8Array
}

export type StackChanCrc32 = (bytes: Uint8Array, end?: number) => number

const CRC32_TABLE = new Uint32Array(256)
for (let index = 0; index < CRC32_TABLE.length; index += 1) {
  let value = index
  for (let bit = 0; bit < 8; bit += 1) {
    value = value & 1 ? 0xedb88320 ^ (value >>> 1) : value >>> 1
  }
  CRC32_TABLE[index] = value >>> 0
}

export function crc32(bytes: Uint8Array, end = bytes.byteLength): number {
  let value = 0xffffffff
  for (let index = 0; index < end; index += 1) {
    value = CRC32_TABLE[(value ^ bytes[index]) & 0xff] ^ (value >>> 8)
  }
  return (value ^ 0xffffffff) >>> 0
}

export function encodeStackChanFrame(frame: StackChanFrame, checksum: StackChanCrc32 = crc32): Uint8Array {
  const payload = frame.payload ?? new Uint8Array(0)
  if (payload.byteLength > STACKCHAN_MAX_PAYLOAD_BYTES) throw new RangeError('payload is too large')
  if ((frame.streamId ?? 0) < 0 || (frame.streamId ?? 0) > 0xffff) throw new RangeError('stream ID is out of range')

  const result = new Uint8Array(STACKCHAN_HEADER_BYTES + payload.byteLength + STACKCHAN_CRC_BYTES)
  const view = new DataView(result.buffer)
  view.setUint16(0, STACKCHAN_MAGIC, true)
  view.setUint8(2, STACKCHAN_PROTOCOL_VERSION)
  view.setUint8(3, frame.type)
  view.setUint16(4, frame.flags ?? 0, true)
  view.setUint16(6, frame.streamId ?? 0, true)
  view.setUint32(8, frame.sequence >>> 0, true)
  view.setUint32(12, frame.sampleRate ?? 0, true)
  view.setUint32(16, payload.byteLength, true)
  result.set(payload, STACKCHAN_HEADER_BYTES)
  view.setUint32(
    STACKCHAN_HEADER_BYTES + payload.byteLength,
    checksum(result, STACKCHAN_HEADER_BYTES + payload.byteLength),
    true,
  )
  return result
}

export function decodeStackChanFrame(bytes: Uint8Array, checksum: StackChanCrc32 = crc32): StackChanFrame {
  if (bytes.byteLength < STACKCHAN_HEADER_BYTES + STACKCHAN_CRC_BYTES) throw new RangeError('frame is too short')
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength)
  if (view.getUint16(0, true) !== STACKCHAN_MAGIC) throw new Error('invalid magic')
  if (view.getUint8(2) !== STACKCHAN_PROTOCOL_VERSION) throw new Error('unsupported protocol version')
  const type = view.getUint8(3)
  if (type > StackChanFrameType.EVENT) throw new Error('unknown frame type')
  const length = view.getUint32(16, true)
  if (length > STACKCHAN_MAX_PAYLOAD_BYTES) throw new RangeError('payload is too large')
  const expectedLength = STACKCHAN_HEADER_BYTES + length + STACKCHAN_CRC_BYTES
  if (bytes.byteLength !== expectedLength) throw new RangeError('frame length mismatch')
  const expectedCrc = view.getUint32(STACKCHAN_HEADER_BYTES + length, true)
  if (checksum(bytes, STACKCHAN_HEADER_BYTES + length) !== expectedCrc) throw new Error('CRC mismatch')
  return {
    type,
    flags: view.getUint16(4, true),
    streamId: view.getUint16(6, true),
    sequence: view.getUint32(8, true),
    sampleRate: view.getUint32(12, true),
    payload: bytes.slice(STACKCHAN_HEADER_BYTES, STACKCHAN_HEADER_BYTES + length),
  }
}

export class StackChanFrameParser {
  readonly #checksum: StackChanCrc32
  // Keep one wire frame in the worker. USB can deliver a single frame in
  // dozens of reads; copying the entire prefix on each read exhausts XS.
  readonly #pending = new Uint8Array(STACKCHAN_HEADER_BYTES + STACKCHAN_MAX_PAYLOAD_BYTES + STACKCHAN_CRC_BYTES)
  readonly #view = new DataView(this.#pending.buffer)
  #used = 0

  constructor(checksum: StackChanCrc32 = crc32) {
    this.#checksum = checksum
  }

  push(chunk: Uint8Array): StackChanFrame[] {
    const frames: StackChanFrame[] = []
    let offset = 0
    while (offset < chunk.byteLength) {
      const count = Math.min(this.#pending.byteLength - this.#used, chunk.byteLength - offset)
      this.#pending.set(chunk.subarray(offset, offset + count), this.#used)
      this.#used += count
      offset += count
      this.#parse(frames)
    }
    return frames
  }

  reset(): void {
    this.#used = 0
  }

  #parse(frames: StackChanFrame[]): void {
    let start = 0
    while (this.#used - start >= STACKCHAN_HEADER_BYTES + STACKCHAN_CRC_BYTES) {
      if (
        this.#view.getUint16(start, true) !== STACKCHAN_MAGIC ||
        this.#view.getUint8(start + 2) !== STACKCHAN_PROTOCOL_VERSION ||
        this.#view.getUint8(start + 3) > StackChanFrameType.EVENT
      ) {
        start++
        continue
      }
      const length = this.#view.getUint32(start + 16, true)
      if (length > STACKCHAN_MAX_PAYLOAD_BYTES) {
        start++
        continue
      }
      const end = start + STACKCHAN_HEADER_BYTES + length + STACKCHAN_CRC_BYTES
      if (end > this.#used) break
      try {
        // decodeStackChanFrame copies the payload, so queued PCM stays valid.
        frames.push(decodeStackChanFrame(this.#pending.subarray(start, end), this.#checksum))
        start = end
      } catch {
        start++
      }
    }
    if (start > 0) {
      if (start < this.#used) this.#pending.copyWithin(0, start, this.#used)
      this.#used -= start
    }
  }
}

export class StackChanEventEncoder {
  #messageId = 0

  encode(payload: Uint8Array, maxPayload = STACKCHAN_MAX_PAYLOAD_BYTES): StackChanFrame[] {
    if (maxPayload < 1 || maxPayload > STACKCHAN_MAX_PAYLOAD_BYTES) throw new RangeError('invalid event chunk size')
    if (payload.byteLength > STACKCHAN_MAX_EVENT_BYTES) throw new RangeError('event is too large')
    this.#messageId = this.#messageId >= 0xffff ? 1 : this.#messageId + 1
    const frames: StackChanFrame[] = []
    const chunks = Math.max(1, Math.ceil(payload.byteLength / maxPayload))
    for (let sequence = 0; sequence < chunks; sequence += 1) {
      const start = sequence * maxPayload
      const end = Math.min(payload.byteLength, start + maxPayload)
      frames.push({
        type: StackChanFrameType.EVENT,
        streamId: this.#messageId,
        sequence,
        flags: (sequence === 0 ? StackChanEventFlag.START : 0) | (sequence === chunks - 1 ? StackChanEventFlag.END : 0),
        payload: payload.slice(start, end),
      })
    }
    return frames
  }

  reset(): void {
    this.#messageId = 0
  }
}

type PendingEvent = { nextSequence: number; chunks: Uint8Array[]; size: number }

export class StackChanEventDecoder {
  #pending = new Map<number, PendingEvent>()

  push(frame: StackChanFrame): Uint8Array | undefined {
    if (frame.type !== StackChanFrameType.EVENT) throw new TypeError('event frame is required')
    const streamId = frame.streamId ?? 0
    if (streamId === 0) throw new RangeError('event stream ID must not be zero')
    const starts = ((frame.flags ?? 0) & StackChanEventFlag.START) !== 0
    const ends = ((frame.flags ?? 0) & StackChanEventFlag.END) !== 0
    let pending = this.#pending.get(streamId)
    if (starts) {
      if (frame.sequence !== 0) throw new RangeError('first event sequence must be zero')
      pending = { nextSequence: 0, chunks: [], size: 0 }
      this.#pending.set(streamId, pending)
    }
    if (!pending) throw new Error('event continuation has no start chunk')
    if (frame.sequence !== pending.nextSequence) {
      this.#pending.delete(streamId)
      throw new RangeError('event sequence mismatch')
    }
    const payload = frame.payload ?? new Uint8Array(0)
    if (pending.size + payload.byteLength > STACKCHAN_MAX_EVENT_BYTES) {
      this.#pending.delete(streamId)
      throw new RangeError('event is too large')
    }
    pending.chunks.push(payload)
    pending.size += payload.byteLength
    pending.nextSequence += 1
    if (!ends) return
    this.#pending.delete(streamId)
    const result = new Uint8Array(pending.size)
    let offset = 0
    for (const chunk of pending.chunks) {
      result.set(chunk, offset)
      offset += chunk.byteLength
    }
    return result
  }

  reset(): void {
    this.#pending.clear()
  }
}

export function uint32Payload(value: number): Uint8Array {
  const payload = new Uint8Array(4)
  new DataView(payload.buffer).setUint32(0, value >>> 0, true)
  return payload
}

export function readUint32Payload(payload: Uint8Array | undefined): number {
  if (payload?.byteLength !== 4) throw new RangeError('expected a four-byte payload')
  return new DataView(payload.buffer, payload.byteOffset, payload.byteLength).getUint32(0, true)
}
