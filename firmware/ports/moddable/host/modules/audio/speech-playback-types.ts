import type { AudioLevel, Speaker } from '../voice/contracts.js'

export type SpeechCompletion = (error?: unknown) => void
export type SpeechPlaybackListener = (power: number) => void
export type SpeechDoneListener = () => void

export type SpeechPlayback = {
  stream(text: string, volume?: number, callback?: SpeechCompletion): void
  cancel?(): void
  streamKoe?(koe: string, volume?: number, callback?: SpeechCompletion): void
  onPlayed?: SpeechPlaybackListener
  onDone?: SpeechDoneListener
}

export type UtterancePlayback = {
  done: Promise<void>
  close(): Promise<void>
}

export interface SpeakerSpeechPlayback {
  playUtterance(
    speaker: Speaker,
    kind: 'text' | 'koe',
    text: string,
    volume: number | undefined,
    onLevel: (level: AudioLevel) => void,
  ): UtterancePlayback
}
