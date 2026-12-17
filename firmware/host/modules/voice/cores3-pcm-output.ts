import AudioOut from 'embedded:io/audio/out'
import { pcmMagnitudeSum } from 'stackchan/voice/pcm-magnitude'
import { deferred, voiceError } from 'stackchan/voice/scope'
import type { PcmOutput } from './runtime-types.js'

// CoreS3 sets I2S_DMA_BUFFER_MAX_SIZE to 2048. The ESP32 ECMA-419 driver exposes five writable descriptors.
const dmaBlockBytes = 2048
export const minimumOutputBytes = dmaBlockBytes * 5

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
  let change: ReturnType<typeof deferred<void>> | undefined
  const signal = () => {
    change?.resolve()
    change = undefined
  }
  const wait = () => {
    change ??= deferred<void>()
    return change.promise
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
      trace(
        `[out] t=${Date.now()} onWritable size=${size} capacity=${capacity} block=${blockBytes} submitted=${submitted}\n`,
      )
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
    audio.start()
  } catch (error) {
    audio.close()
    throw error
  }

  function submit(bytes: Uint8Array, offset: number, onAccepted?: (size: number) => void) {
    requireOpen()
    const credit = Math.min(writable, limit - (capacity - writable)) & ~1
    const size = Math.min(Math.max(0, credit), bytes.length - offset)
    trace(
      `[out] t=${Date.now()} submit bytes=${bytes.length - offset} credit=${credit} size=${size} writable=${writable}\n`,
    )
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

  function write(bytes: Uint8Array, onAccepted?: (size: number) => void) {
    const offset = submit(bytes, 0, onAccepted)
    if (offset < bytes.length) return writeRemainder(bytes, offset, onAccepted)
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
      levels.length = 0
      emitLevel(0)
      signal()
      try {
        audio.stop()
      } finally {
        audio.close()
      }
    },
  }
}
