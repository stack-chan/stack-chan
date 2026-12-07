import type { BorrowedAudioBuffer, OwnedAudioBuffer } from 'audio-buffer'
import type {
  FiniteMediaSession,
  FiniteMediaSource,
  LiveMediaSource,
  MediaCapability,
  MediaOpenOptions,
  MediaSession,
  ModMediaCapability,
  ModWebRadioCapability,
  WebRadioCapability,
  WebRadioSession,
  WebRadioStartOptions,
  WebRadioState,
} from '../modules/audio/media-types.js'
import type { ModOperationError } from '../modules/util/mod-operation-error.js'
import { isNormalizedGain } from 'domain-values'
import type Microphone from 'microphone'
import type Speaker from 'speaker'
import type { SpeakerSpeechPlayback, SpeechPlayback, UtterancePlayback } from 'speech-playback-types'
import { AudioArbiter, AudioArbiterState, type AudioRole } from 'stackchan/voice/audio-arbiter'
import type { AudioLevel, Speaker as VoiceSpeaker } from 'stackchan/voice/contracts'
import { createVoiceScope } from 'stackchan/voice/scope'
import { type AsyncResult, err, ok } from 'stackchan-result'
import { type Maybe, noop, waitForCompletion } from 'stackchan-util'
import { DEFAULT_VOLUME, MAX_MEDIA_VOLUME } from 'volume-model'

function operationError(code: ModOperationError['code'], message: string) {
  return err<ModOperationError>({ code, message })
}

function audioFailure(cause: unknown) {
  let message = 'Audio operation failed'
  try {
    if (cause != null) message = String(cause)
  } catch {}
  return operationError('audio-failed', message)
}

function radioState(state: MediaSession['state']): WebRadioState {
  return state === 'ended' || state === 'paused' ? 'idle' : state
}

type StandalonePlayback = SpeechPlayback | SpeakerSpeechPlayback
type LazySpeechPlayback = SpeechPlayback & { readonly playUtterance?: SpeakerSpeechPlayback['playUtterance'] }

export function lazySpeechPlayback(create: () => StandalonePlayback): LazySpeechPlayback {
  let playback: StandalonePlayback | undefined
  function getPlayback() {
    if (!playback) {
      const created = create()
      if ('stream' in created) {
        created.onPlayed = (power) => lazy.onPlayed?.(power)
        created.onDone = () => lazy.onDone?.()
      }
      playback = created
    }
    return playback
  }
  const lazy: LazySpeechPlayback = {
    get playUtterance() {
      const player = getPlayback()
      return 'playUtterance' in player ? player.playUtterance.bind(player) : undefined
    },
    stream(text, volume, callback) {
      const player = getPlayback()
      if (!('stream' in player)) throw new Error('The active speech player requires a speaker lease.')
      player.stream(text, volume, callback)
    },
    streamKoe(koe, volume, callback) {
      const player = getPlayback()
      if (!('stream' in player) || !player.streamKoe)
        throw new Error('The active speech player does not support singing.')
      player.streamKoe(koe, volume, callback)
    },
  }
  return lazy
}

export type RuntimeAudioConstructorParam = {
  speechPlayback: StandalonePlayback
  microphone?: Microphone
  speaker?: Speaker
  webRadio?: WebRadioCapability
  media?: MediaCapability
  volume?: number
  onVolumeChanged?: (volume: number) => void
}

type RuntimeAudioOptions = {
  isContextClosed?: () => boolean
  getVoiceSpeaker?: () => VoiceSpeaker
  onMouthOpenChanged?: (value: number) => void
}

export class StackchanRuntimeAudio {
  #microphone: Microphone | undefined
  #options: RuntimeAudioOptions
  #speaker: Speaker | undefined
  #speechPlayback: StandalonePlayback
  #webRadio: WebRadioCapability | undefined
  #media: MediaCapability | undefined
  #radioOwner?: object
  #radioStarting?: object
  #radioStopping?: Promise<void>
  #activeOperations = 0
  #exclusiveTone = false
  #utterance?: Promise<UtterancePlayback>
  #closed = false
  #volume: number | undefined
  #onVolumeChanged: RuntimeAudioConstructorParam['onVolumeChanged']
  #arbiter = new AudioArbiter()

  constructor(params: RuntimeAudioConstructorParam, options: RuntimeAudioOptions = {}) {
    this.#options = options
    this.#microphone = params.microphone
    this.#speaker = params.speaker
    this.#webRadio = params.webRadio
    this.#media = params.media
    this.#volume = params.volume
    this.#onVolumeChanged = params.onVolumeChanged
    this.#speechPlayback = params.speechPlayback
    this.setSpeechPlayback(params.speechPlayback)
  }

  get volume(): number {
    return this.#volume ?? DEFAULT_VOLUME
  }

  set volume(volume: number) {
    if (!isNormalizedGain(volume)) throw new Error('Volume must be between 0 and 1')
    if (volume === this.#volume) return
    this.#onVolumeChanged?.(volume)
    this.#volume = volume
    // WASM speakers accept tone volume per call but have no mutable volume property.
    if (this.#speaker && 'volume' in this.#speaker) this.#speaker.volume = volume
    this.#media?.setVolume(volume * MAX_MEDIA_VOLUME)
    if (!this.#media) this.#webRadio?.setVolume(volume * MAX_MEDIA_VOLUME)
  }

  get hasMicrophone() {
    return this.#microphone !== undefined
  }

  get hasSpeaker() {
    return this.#speaker !== undefined
  }

  get #unavailable() {
    return (
      this.#closed ||
      this.#exclusiveTone ||
      this.#arbiter.state !== AudioArbiterState.Free ||
      this.#utterance !== undefined
    )
  }

  get #busy() {
    return this.#unavailable || this.#activeOperations > 0
  }

  #stopMedia() {
    const stopped = this.#media?.stop()
    this.#radioOwner = undefined
    this.#radioStarting = undefined
    const radio = this.#radioStopping ?? this.#webRadio?.stop()
    if (stopped && radio) return Promise.all([stopped, radio]).then(() => {})
    return stopped || radio
  }

  acquireExclusive(
    kind: 'conversation' | 'playback' = 'conversation',
    interruptible = false,
  ): (() => void) | Promise<() => void> {
    if (
      this.#closed ||
      this.#activeOperations ||
      this.#microphone?.recording ||
      (this.#utterance && (kind === 'conversation' || interruptible))
    )
      throw new Error('audio busy')
    if (interruptible) {
      if (this.#arbiter.state !== AudioArbiterState.Free) throw new Error('audio busy')
      return noop
    }
    const role: AudioRole = kind === 'conversation' ? 'realtime-conversation' : 'short-utterance'
    if (!this.#arbiter.beginAcquire(role)) throw new Error('audio busy')
    let released = false
    const release = () => {
      if (released) return
      released = true
      this.#arbiter.release(role)
    }
    try {
      const stopping = this.#stopMedia()
      if (stopping)
        return stopping.then(
          () => {
            this.#arbiter.confirmAcquire(role)
            return release
          },
          (error) => {
            release()
            throw error
          },
        )
      this.#arbiter.confirmAcquire(role)
      return release
    } catch (error) {
      release()
      throw error
    }
  }

  #closedContext() {
    if (this.#closed || this.#options.isContextClosed?.())
      return operationError('context-closed', 'Stack-chan context is closed')
  }

  #mediaUnavailable() {
    const closed = this.#closedContext()
    if (closed) return closed
    if (this.#busy || this.#radioStarting || this.#radioStopping) return operationError('audio-busy', 'audio busy')
  }

  #mediaVolume(volume?: number) {
    return volume ?? (this.#volume === undefined ? undefined : this.#volume * MAX_MEDIA_VOLUME)
  }

  get media(): ModMediaCapability | undefined {
    const player = this.#media
    if (!player) return undefined
    const runtime = this

    function requireAvailable() {
      const failure = runtime.#mediaUnavailable()
      if (failure) throw new Error(failure.error.message)
    }

    function open(source: LiveMediaSource, options: MediaOpenOptions): AsyncResult<MediaSession, ModOperationError>
    function open(
      source: FiniteMediaSource,
      options: MediaOpenOptions,
    ): AsyncResult<FiniteMediaSession, ModOperationError>
    async function open(source: LiveMediaSource | FiniteMediaSource, options: MediaOpenOptions) {
      const unavailable = runtime.#mediaUnavailable()
      if (unavailable) return unavailable
      try {
        const settings = { ...options, volume: runtime.#mediaVolume(options.volume) }
        const { live, finite } =
          source.mode === 'live'
            ? { live: await player.open(source, settings) }
            : { finite: await player.open(source, settings) }
        const session = finite ?? live
        const closed = runtime.#closedContext()
        if (closed) {
          await session.stop()
          return closed
        }
        let closing: AsyncResult<void, ModOperationError> | undefined
        const handle: MediaSession = {
          get state() {
            return session.state
          },
          get progress() {
            return session.progress
          },
          done: session.done,
          setVolume: (volume) => session.setVolume(volume),
          close: () =>
            (closing ??= Promise.resolve().then(async () => {
              try {
                await session.stop()
                return ok(undefined)
              } catch (cause) {
                return audioFailure(cause)
              }
            })),
          async [Symbol.asyncDispose]() {
            const closed = await this.close()
            if (!closed.ok) throw Object.assign(new Error(closed.error.message), { code: closed.error.code })
          },
        }
        if (!finite) return ok(handle)
        return ok(
          Object.assign(handle, {
            pause: () => finite.pause(),
            async resume() {
              requireAvailable()
              await finite.resume()
            },
            async seek(seconds: number) {
              requireAvailable()
              await finite.seek(seconds)
            },
          }),
        )
      } catch (cause) {
        return runtime.#closedContext() ?? audioFailure(cause)
      }
    }
    return { open }
  }

  get webRadio(): ModWebRadioCapability | undefined {
    const media = this.media
    const radio = this.#webRadio
    if (!media && !radio) return undefined
    return {
      open: async (options) => {
        const unavailable = this.#mediaUnavailable()
        if (unavailable) return unavailable
        try {
          if ((options.sampleRate ?? 44100) !== 44100)
            return operationError('unsupported', 'WebRadio supports only 44100 Hz sampleRate options')
          if (media) {
            const opened = await media.open(
              { mode: 'live', url: options.url, reconnect: options.reconnect },
              {
                signal: createVoiceScope().signal,
                volume: options.volume,
                onStateChanged: (state, reason) => options.onStateChanged?.(radioState(state), reason),
              },
            )
            if (opened.ok === false) return opened
            const session = opened.value
            return ok<WebRadioSession>({
              get state() {
                return radioState(session.state)
              },
              setVolume: (volume) => session.setVolume(volume),
              close: () => session.close(),
              async [Symbol.asyncDispose]() {
                const closed = await this.close()
                if (!closed.ok) throw Object.assign(new Error(closed.error.message), { code: closed.error.code })
              },
            })
          }
          if (radio) return this.#openStandaloneRadio(radio, options)
          return operationError('unsupported', 'WebRadio is unavailable')
        } catch (cause) {
          return audioFailure(cause)
        }
      },
    }
  }

  async #openStandaloneRadio(
    radio: WebRadioCapability,
    options: WebRadioStartOptions,
  ): AsyncResult<WebRadioSession, ModOperationError> {
    const owner = {}
    this.#radioStarting = owner
    const isCurrent = () => this.#radioOwner === owner
    try {
      await radio.start({
        ...options,
        volume: this.#mediaVolume(options.volume),
        onStateChanged: (state, reason) => {
          if (this.#radioStarting === owner || isCurrent()) options.onStateChanged?.(state, reason)
        },
      })
    } catch (cause) {
      if (this.#radioStarting === owner) this.#radioStarting = undefined
      return this.#closedContext() ?? audioFailure(cause)
    }
    if (this.#radioStarting === owner) {
      this.#radioStarting = undefined
      this.#radioOwner = owner
    }
    const closed = this.#closedContext()
    if (closed) return closed
    let closing: AsyncResult<void, ModOperationError> | undefined
    return ok<WebRadioSession>({
      get state() {
        return isCurrent() ? radio.state : 'idle'
      },
      setVolume(volume) {
        if (isCurrent()) radio.setVolume(volume)
      },
      close: () => {
        if (closing) return closing
        if (!isCurrent()) return Promise.resolve(ok(undefined))
        this.#radioOwner = undefined
        this.#radioStarting = undefined
        const stopping = Promise.resolve().then(() => radio.stop())
        this.#radioStopping = stopping
        closing = stopping
          .then(() => ok(undefined), audioFailure)
          .finally(() => {
            this.#radioStopping = undefined
          })
        return closing
      },
      async [Symbol.asyncDispose]() {
        const closed = await this.close()
        if (!closed.ok) throw Object.assign(new Error(closed.error.message), { code: closed.error.code })
      },
    })
  }

  setSpeechPlayback(speechPlayback: StandalonePlayback): StandalonePlayback {
    if (this.#busy) throw new Error('audio busy')
    const previous = this.#speechPlayback
    if ('stream' in previous) {
      previous.onDone = noop
      previous.onPlayed = noop
    }
    this.#speechPlayback = speechPlayback
    if ('stream' in speechPlayback) {
      speechPlayback.onPlayed = this.#onPlayed
      speechPlayback.onDone = () => this.#onPlayed(0)
    }
    return previous
  }

  #onPlayed = (power: number) => {
    try {
      this.#options.onMouthOpenChanged?.(Math.min(power / 2000, 1))
    } catch {}
  }

  #onLevel = (level: AudioLevel) => {
    if (level.direction === 'output') this.#onPlayed(level.value * 32768)
  }

  say(text: string, volume?: number) {
    return this.#speak('text', text, volume)
  }

  sing(koe: string, volume?: number) {
    return this.#speak('koe', koe, volume)
  }

  async #speak(kind: 'text' | 'koe', text: string, volume?: number): Promise<Maybe<string>> {
    if (this.#unavailable) return { success: false, reason: 'audio busy' }
    const playback = this.#speechPlayback
    const gain = volume ?? this.#volume
    try {
      const play = 'playUtterance' in playback ? playback.playUtterance : undefined
      if (play) {
        const starting = Promise.resolve().then(() => {
          if (this.#closed) throw new Error('audio closed')
          const speaker = this.#options.getVoiceSpeaker?.()
          if (!speaker) throw new Error('speaker unavailable')
          return play.call(playback, speaker, kind, text, gain, this.#onLevel)
        })
        this.#utterance = starting
        try {
          await (await starting).done
        } finally {
          this.#onPlayed(0)
          this.#utterance = undefined
        }
      } else if ('stream' in playback) {
        this.#activeOperations += 1
        try {
          const stopping = this.#stopMedia()
          if (stopping) await stopping
          const stream = kind === 'text' ? playback.stream : playback.streamKoe
          if (!stream) throw new Error('The active speech player does not support singing.')
          await waitForCompletion((callback) => stream.call(playback, text, gain, callback))
        } finally {
          this.#activeOperations -= 1
        }
      }
      return { success: true, value: text }
    } catch (reason) {
      return { success: false, reason: String(reason) }
    }
  }

  async record(durationMilliSec?: number): Promise<OwnedAudioBuffer> {
    if (this.#unavailable) throw new Error('audio busy')
    if (!this.#microphone) {
      throw Error('This device does not support a microphone.')
    }
    this.#activeOperations += 1
    try {
      const stopping = this.#stopMedia()
      if (stopping) await stopping
      return await this.#microphone.record(durationMilliSec)
    } finally {
      this.#activeOperations -= 1
    }
  }

  async tone(hz: number, duration: number, volume?: number, exclusive = false): Promise<void> {
    if (exclusive ? this.#busy : this.#unavailable) throw new Error('audio busy')
    if (volume !== undefined && !isNormalizedGain(volume)) {
      throw new Error('Volume must be between 0 and 1')
    }
    this.#activeOperations += 1
    this.#exclusiveTone = exclusive
    try {
      const stopping = this.#stopMedia()
      if (stopping) await stopping
      await this.#speaker?.tone(hz, duration, volume ?? this.#volume)
    } finally {
      this.#exclusiveTone = false
      this.#activeOperations -= 1
    }
  }

  async playAudio(buffer: BorrowedAudioBuffer): Promise<boolean> {
    if (this.#unavailable) return false
    if (!this.#speaker) return false
    this.#activeOperations += 1
    try {
      const stopping = this.#stopMedia()
      if (stopping) await stopping
      return await this.#speaker.play(buffer)
    } finally {
      this.#activeOperations -= 1
    }
  }

  async close(): Promise<void> {
    this.#closed = true
    const closing = this.#utterance?.then(
      (utterance) => utterance.close(),
      () => {},
    )
    try {
      const stopping = this.#stopMedia()
      if (stopping) await stopping
    } finally {
      try {
        this.#microphone?.stop()
      } finally {
        if ('stream' in this.#speechPlayback) {
          this.#speechPlayback.onPlayed = noop
          this.#speechPlayback.onDone = noop
        }
        await closing
      }
    }
  }
}
