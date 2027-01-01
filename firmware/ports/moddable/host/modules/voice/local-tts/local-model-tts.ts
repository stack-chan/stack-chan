import NativeLocalTTS from 'local-tts-native'
import type { Synthesis, TTS } from 'stackchan/voice/contracts'
import { createPcmSource } from 'stackchan/voice/media'
import { deferred, requireActive, voiceError } from 'stackchan/voice/scope'
import { openStreamingSynthesis } from 'stackchan/voice/synthesis'
import Timer from 'timer'

export type ModelPreset = 'kome-min' | 'kome' | 'mame'
const nativeBusy = 6
const presets: Record<ModelPreset, number> = { 'kome-min': 0, kome: 1, mame: 2 }

export function createLocalModelTTS(preset: ModelPreset, voice = 0, speedPercent = 100): TTS {
  if (!Number.isInteger(speedPercent) || speedPercent < 25 || speedPercent > 400)
    throw new RangeError('Invalid local model speech speed')
  let reserved = false
  async function openSegment({ signal, format }: Parameters<TTS['open']>[0]): Promise<Omit<Synthesis, 'flush'>> {
    requireActive(signal)
    const source = createPcmSource(format)
    const completion = deferred<void>()
    void completion.promise.catch(() => {})
    let native: NativeLocalTTS | undefined
    let timer: ReturnType<typeof Timer.set> | undefined
    let text = ''
    let ended = false
    let started = false
    function end(error?: unknown) {
      if (ended) return
      ended = true
      if (timer !== undefined) Timer.clear(timer)
      signal.removeEventListener('abort', abort)
      try {
        native?.close()
      } catch (cause) {
        error ??= cause
      }
      native = undefined
      source.end(error)
      if (error) completion.reject(error)
      else completion.resolve()
    }
    const abort = () => end(signal.reason ?? voiceError('cancelled'))
    signal.addEventListener('abort', abort)
    const buffer = new Uint8Array(1024)
    async function pump() {
      timer = undefined
      try {
        for (let i = 0; i < 4 && native && !ended; ++i) {
          const count = native.read(buffer.buffer)
          if (count === -1) return end()
          if (!count) break
          if (!Number.isInteger(count) || count < 0 || count * 2 > buffer.length)
            throw voiceError('provider_failed', 'invalid local model PCM length')
          const backpressure = source.offer(buffer.subarray(0, count * 2))
          if (backpressure) await backpressure
        }
        if (!ended) timer = Timer.set(pump, 5)
      } catch (error) {
        end(error)
      }
    }
    return {
      output: source.output,
      async write(part) {
        if (ended || started) throw voiceError('cancelled')
        if (part.includes('\0') || text.length + part.length > 512)
          throw voiceError('resource_exhausted', 'local model text limit')
        text += part
      },
      endInput() {
        if (!started && !ended) {
          started = true
          try {
            if (!text) end()
            else {
              native = new NativeLocalTTS()
              const status = native.start(text, presets[preset], voice, speedPercent)
              if (status !== 0)
                throw voiceError(status === nativeBusy ? 'device_busy' : 'provider_failed', 'local model start failed')
              void pump()
            }
          } catch (error) {
            end(error)
          }
        }
        return completion.promise
      },
      async close() {
        end(voiceError('cancelled'))
      },
    }
  }
  return {
    capabilities: { input: 'segmented', output: 'streaming' },
    async open(options) {
      requireActive(options.signal)
      if (
        options.format.encoding !== 'pcm_s16le' ||
        options.format.channels !== 1 ||
        options.format.sampleRate !== 24000
      )
        throw voiceError('unsupported_capability', 'local model renders 24 kHz mono PCM')
      if (reserved) throw voiceError('device_busy')
      reserved = true
      return openStreamingSynthesis(options, openSegment, 512, () => {
        reserved = false
      })
    },
  }
}
