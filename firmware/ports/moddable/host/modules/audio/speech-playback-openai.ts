/* eslint-disable prefer-const */

import OpenAIStreamer from 'openaistreamer'
import AudioOut from 'pins/audioout'
import { runSpeechPlayback } from 'speech-playback-lifecycle'
import type { SpeechCompletion, SpeechDoneListener, SpeechPlaybackListener } from 'speech-playback-types'
import { createRealtimeSpeech, DEFAULT_OPENAI_TTS_MODEL, isRealtimeSpeechModel } from 'stackchan/voice/openai-tts'
import Timer from 'timer'

/* global trace, SharedArrayBuffer */

export { DEFAULT_OPENAI_TTS_MODEL }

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
      const TAIL_SILENCE_BYTES = 4096
      const MAX_QUEUED_PCM_BYTES = 192 * 1024
      let closed = false
      let started = false
      let doneReceived = false
      let tailQueued = false
      let drainError: Error | undefined
      const capacity = audio.length(0)
      let queuedBytes = 0
      const pendingChunks: SharedArrayBuffer[] = []
      const inFlight: SharedArrayBuffer[] = []
      let poll: ReturnType<typeof Timer.repeat> | undefined
      let playing: SharedArrayBuffer | undefined
      let timer: ReturnType<typeof Timer.set> | undefined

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
          if (!closed && consumed > 0) session.resume()
          if (!closed && poll === undefined && inFlight.length) poll = Timer.repeat(drainAudioQueue, 10)
        } catch (error) {
          lifecycle.onError(error)
        }
      }

      const session = createRealtimeSpeech({
        apiKey: this.token,
        model: this.model,
        voice: this.voice,
        speed: this.speed,
        instructions: this.instructions,
        text,
        isFull: () => queuedBytes >= 32768 || pendingChunks.length >= 32,
        onPcm(chunk) {
          if (queuedBytes + chunk.length > MAX_QUEUED_PCM_BYTES) {
            throw new Error('realtime speech playback buffer exceeded')
          }
          const blockBytes = 4096
          for (let offset = 0; offset < chunk.length; offset += blockBytes) {
            const pcm = chunk.subarray(offset, offset + blockBytes)
            const shared = new SharedArrayBuffer(pcm.byteLength)
            new Uint8Array(shared).set(pcm)
            pendingChunks.push(shared)
          }
          queuedBytes += chunk.length
          drainAudioQueue()
        },
        onDone(error) {
          doneReceived = true
          drainError = error
          timer = Timer.set(() => lifecycle.onError(new Error('Realtime audio drain timeout')), 15000)
          drainAudioQueue()
        },
        onError: lifecycle.onError,
      })
      lifecycle.addCleanup(() => {
        closed = true
        if (poll !== undefined) Timer.clear(poll)
        if (timer !== undefined) Timer.clear(timer)
        pendingChunks.length = 0
        session.close()
      })
      session.start()
    })
  }
}
