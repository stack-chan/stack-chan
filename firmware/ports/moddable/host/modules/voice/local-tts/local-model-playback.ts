import type { SpeakerSpeechPlayback } from 'speech-playback-types'
import type { AudioLevel, Speaker } from 'stackchan/voice/contracts'
import { createLocalModelTTS, type ModelPreset } from 'stackchan/voice/local-model-tts'
import { playSpeech } from 'stackchan/voice/play-speech'
import { createStackchanVoiceTTS } from 'stackchan/voice/stackchan-voice'

export class SpeechPlayback implements SpeakerSpeechPlayback {
  readonly #tts
  readonly #sing
  readonly #volume: number
  constructor(preset: ModelPreset, options: { volume?: number; speed?: number; voice?: string } = {}) {
    const savedSpeed = (options.speed ?? 100) & 0xffff || 100
    const speed = savedSpeed >= 25 && savedSpeed <= 400 ? savedSpeed : 100
    this.#tts = createLocalModelTTS(preset, preset === 'mame' ? 1 : 0, speed)
    this.#sing = createStackchanVoiceTTS({ speed: savedSpeed, voice: options.voice === 'cute' ? 'cute' : 'normal' })
    this.#volume = options.volume ?? 0.1
  }
  playUtterance(
    speaker: Speaker,
    kind: 'text' | 'koe',
    text: string,
    volume: number | undefined,
    onLevel: (level: AudioLevel) => void,
  ) {
    return playSpeech(
      speaker,
      kind === 'koe' ? this.#sing.openKoe : this.#tts.open,
      text,
      volume ?? this.#volume,
      onLevel,
    )
  }
}
