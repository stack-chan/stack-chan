import AudioOut from 'embedded:io/audio/out'
import Timer from 'timer'
import { pcmMagnitudeSum } from 'stackchan/voice/pcm-magnitude'
import { deferred, voiceError } from 'stackchan/voice/scope'
import type { PcmOutput } from './runtime-types.js'

// CoreS3 sets I2S_DMA_BUFFER_MAX_SIZE to 2048. The ESP32 ECMA-419 driver exposes five writable descriptors.
const dmaBlockBytes = 2048
export const minimumOutputBytes = dmaBlockBytes * 5

/** Prefer this much PCM before starting I2S so Wi‑Fi jitter does not underrun the DMA ring. */
export const playbackPrefillMs = 180

/** Start anyway after this delay so a slow first packet cannot mute half-duplex Live. */
export const playbackPrefillDeadlineMs = 60

/** Fail a stalled DMA credit wait so Chat half-duplex can leave LISTENING/WAITING. */
export const hardwareWaitTimeoutMs = 2000

export function playbackPrefillBytes(sampleRate: number): number {
  const timed = Math.floor((sampleRate * 2 * playbackPrefillMs) / 1000) & ~1
  return Math.max(minimumOutputBytes, timed)
}

export function openOutput(
  sampleRate: number,
  volume: number,
  limit: number,
  onLevel?: (value: number) => void,
): PcmOutput {
  const levels: { end: number; sum: number; count: number }[] = []
  let capacity = 0
  let blockBytes = dmaBlockBytes
  let writable = 0
  let submitted = 0
  let audioBytes = 0
  let confirmed = 0
  let closed = false
  let started = false
  const prefillTarget = playbackPrefillBytes(sampleRate)
  const pending: { bytes: Uint8Array; onAccepted?: (size: number) => void }[] = []
  let pendingBytes = 0
  let prefillDeadline: ReturnType<typeof Timer.set> | undefined
  let change: ReturnType<typeof deferred<void>> | undefined
  const clearPrefillDeadline = () => {
    if (prefillDeadline === undefined) return
    try {
      Timer.clear(prefillDeadline)
    } catch {
      // Timer may already have fired.
    }
    prefillDeadline = undefined
  }
  const armPrefillDeadline = () => {
    if (started || prefillDeadline !== undefined) return
    prefillDeadline = Timer.set(() => {
      prefillDeadline = undefined
      if (!closed && !started && pendingBytes) void pump(true)
    }, playbackPrefillDeadlineMs)
  }
  const signal = () => {
    change?.resolve()
    change = undefined
  }
  const wait = () => {
    change ??= deferred<void>()
    const gate = change
    const timer = Timer.set(() => {
      if (change !== gate) return
      change = undefined
      gate.reject(voiceError('deadline_exceeded', 'speaker hardware wait timed out'))
    }, hardwareWaitTimeoutMs)
    return gate.promise.finally(() => {
      try {
        Timer.clear(timer)
      } catch {
        // Timer may already have fired.
      }
    })
  }
  function emitLevel(value: number) {
    try {
      onLevel?.(value)
    } catch {}
  }
  function publishLevels() {
    while (levels.length && levels[0].end <= confirmed) {
      const level = levels.shift()
      if (level) emitLevel(level.sum / level.count)
    }
  }
  const requireOpen = () => {
    if (closed) throw voiceError('cancelled')
  }
  const audio = new AudioOut({
    sampleRate,
    bitsPerSample: 16,
    channels: 1,
    onWritable(size) {
      if (closed) return
      if (!capacity) {
        capacity = size
        // The driver reports space for the five pipelined DMA descriptors.
        blockBytes = Math.max(2, Math.floor(size / 5) & ~1)
      }
      writable = size
      confirmed = Math.max(confirmed, Math.min(audioBytes, submitted - (capacity - writable) - blockBytes))
      publishLevels()
      signal()
    },
  })
  try {
    if (audio.sampleRate !== sampleRate || audio.channels !== 1 || audio.bitsPerSample !== 16)
      throw voiceError('unsupported_capability', 'speaker format negotiation failed')
    const amp = (globalThis as typeof globalThis & { amp?: { sampleRate: number } }).amp
    if (amp) amp.sampleRate = audio.sampleRate
    audio.volume = volume
  } catch (error) {
    audio.close()
    throw error
  }

  function submit(bytes: Uint8Array, offset: number, onAccepted?: (size: number) => void) {
    requireOpen()
    const credit = Math.min(writable, limit - (capacity - writable)) & ~1
    const size = Math.min(Math.max(0, credit), bytes.length - offset)
    if (size) {
      audio.write(size === bytes.length ? bytes : bytes.subarray(offset, offset + size))
      writable -= size
      submitted += size
      audioBytes += size
      if (onLevel) {
        let start = audioBytes - size
        while (start < audioBytes) {
          const end = Math.min(audioBytes, (Math.floor(start / blockBytes) + 1) * blockBytes)
          const count = end - start
          const from = offset + start - (audioBytes - size)
          const sum = (pcmMagnitudeSum(bytes, from, count) / 32768) * volume
          const frames = count / 2
          const previous = levels[levels.length - 1]
          if (previous && Math.floor((previous.end - 1) / blockBytes) === Math.floor(start / blockBytes)) {
            previous.end = end
            previous.sum += sum
            previous.count += frames
          } else levels.push({ end, sum, count: frames })
          start = end
        }
      }
      onAccepted?.(size)
    }
    return offset + size
  }

  async function writeRemainder(bytes: Uint8Array, offset: number, onAccepted?: (size: number) => void) {
    while (offset < bytes.length) {
      requireOpen()
      await wait()
      offset = submit(bytes, offset, onAccepted)
    }
  }

  function writeHardware(bytes: Uint8Array, onAccepted?: (size: number) => void) {
    const offset = submit(bytes, 0, onAccepted)
    if (offset < bytes.length) return writeRemainder(bytes, offset, onAccepted)
  }

  let pumping = false

  async function pump(force = false) {
    requireOpen()
    if (pumping) return
    pumping = true
    try {
      if (!started) {
        if (!force && pendingBytes < prefillTarget) return
        clearPrefillDeadline()
        started = true
        audio.start()
        // First onWritable arrives after start; wait if the driver has not credited yet.
        if (!writable) await wait()
        requireOpen()
      }
      while (pending.length) {
        requireOpen()
        const chunk = pending.shift()
        if (!chunk) break
        pendingBytes -= chunk.bytes.length
        // Chunks queued under the prefill target already credited the Chat ring.
        await writeHardware(chunk.bytes, chunk.onAccepted)
      }
      // close() clears `pending` then wakes waiters — fail instead of resolving mute.
      requireOpen()
      pendingBytes = 0
    } finally {
      pumping = false
    }
  }

  function write(bytes: Uint8Array, onAccepted?: (size: number) => void) {
    requireOpen()
    if (!started) {
      // Private copies keep a DMA cushion. Credit under-target writes immediately —
      // pcm-device only allows one in-flight write, so awaiting prefill here
      // deadlocks and Gemini Live never reaches the start threshold (mute).
      const copy = new Uint8Array(bytes)
      pendingBytes += bytes.length
      armPrefillDeadline()
      if (pendingBytes >= prefillTarget) {
        pending.push({ bytes: copy, onAccepted })
        return pump()
      }
      pending.push({ bytes: copy })
      onAccepted?.(bytes.length)
      return
    }
    return writeHardware(bytes, onAccepted)
  }

  return {
    write,
    get frames() {
      return confirmed / 2
    },
    setVolume(gain: number) {
      volume = gain
      audio.volume = gain
    },
    async drain() {
      requireOpen()
      if (!started) {
        if (!pendingBytes) return
        // Short final utterances still need I2S started to drain the cushion.
        await pump(true)
      }
      requireOpen()
      if (!audioBytes) return
      // Flush the partial native block, then replace the DMA ring with silence. Only a subsequent
      // hardware credit confirms the last real descriptor has left the peripheral.
      let padding = capacity + blockBytes + ((blockBytes - (audioBytes % blockBytes)) % blockBytes)
      const silence = new Uint8Array(blockBytes)
      while (padding > 0) {
        requireOpen()
        if (!writable) {
          await wait()
          continue
        }
        const size = Math.min(padding, writable, silence.length)
        audio.write(size === silence.length ? silence : silence.subarray(0, size))
        writable -= size
        submitted += size
        padding -= size
      }
      await wait()
      requireOpen()
      confirmed = audioBytes
      publishLevels()
      emitLevel(0)
    },
    close() {
      if (closed) return
      closed = true
      clearPrefillDeadline()
      pending.length = 0
      pendingBytes = 0
      levels.length = 0
      emitLevel(0)
      signal()
      try {
        if (started) audio.stop()
      } finally {
        audio.close()
      }
    },
  }
}
