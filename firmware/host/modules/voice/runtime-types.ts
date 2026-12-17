// Keep host composition types independent of optional platform implementations.
import type {
  AudioLevel,
  AudioRequirements,
  AudioRuntime,
  BufferedPcmWriter,
  DuplexLease,
  MediaBudget,
  Microphone,
  Scope,
  Speaker,
} from './contracts.js'

export type LeaseOptions = Scope & {
  onLevel?: (level: AudioLevel) => void
  requirements: AudioRequirements
  budget: MediaBudget
  microphone: Microphone
  speaker: Speaker
}
export type LeaseFactory = (options: LeaseOptions) => Promise<DuplexLease> | DuplexLease
export type RuntimeOptions = {
  acquireExclusive: (kind: 'conversation' | 'playback', interruptible?: boolean) => (() => void) | Promise<() => void>
  openNativeLease?: LeaseFactory
  volume?: number
}

export type PairedAudioRuntime = AudioRuntime & { microphone: Microphone; speaker: Speaker }
export type CreateAudioRuntime = (options: RuntimeOptions) => PairedAudioRuntime

export interface PcmOutput {
  readonly bufferedWriter?: BufferedPcmWriter
  write(bytes: Uint8Array, onAccepted?: (size: number) => void): void | Promise<void>
  readonly frames: number
  setVolume(gain: number): void
  drain(): Promise<void>
  close(): void
}
export interface PcmOutputModule {
  readonly minimumOutputBytes: number
  openBufferedOutput?(sampleRate: number, volume: number, limit: number): PcmOutput
  openOutput(sampleRate: number, volume: number, limit: number, onLevel?: (value: number) => void): PcmOutput
}
