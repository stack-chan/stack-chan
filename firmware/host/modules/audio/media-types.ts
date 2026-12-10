import type { ModOperationError } from '../util/mod-operation-error.js'
import type { AsyncResult } from '../util/result.js'
import type { Scope } from '../voice/contracts.js'

export type MediaState = WebRadioState | 'ended' | 'paused'

export type MediaProgress = {
  position: number
  duration?: number
  estimated: boolean
  positionEstimated?: boolean
  seekable: boolean
}

export type MediaStartOptions = {
  url: string
  mode: 'live' | 'finite'
  seekAccuracy?: 'exact' | 'approximate'
  volume?: number
  /** Optional RSS duration hint in seconds. */
  duration?: number
  onProgress?: (progress: MediaProgress) => void
  /** Applies only to live playback. Finite playback never restarts automatically. */
  reconnect?: boolean
  onStateChanged?: (state: MediaState, reason?: string) => void
}

export type LiveMediaSource = { mode: 'live'; url: string; reconnect?: boolean }
export type FiniteMediaSource = {
  mode: 'finite'
  url: string
  duration?: number
  seekAccuracy?: 'exact' | 'approximate'
}
export type MediaOpenOptions = Scope & Pick<MediaStartOptions, 'volume' | 'onStateChanged' | 'onProgress'>
export interface DeviceMediaSession {
  readonly state: MediaState
  readonly progress: MediaProgress
  readonly done: Promise<'ended' | 'stopped'>
  setVolume(volume: number): void
  stop(): Promise<void>
}
export interface DeviceFiniteMediaSession extends DeviceMediaSession {
  pause(): Promise<void>
  resume(): Promise<void>
  seek(seconds: number): Promise<void>
}
export interface MediaPlayer {
  open(source: LiveMediaSource, options: MediaOpenOptions): Promise<DeviceMediaSession>
  open(source: FiniteMediaSource, options: MediaOpenOptions): Promise<DeviceFiniteMediaSession>
}
export type MediaCapability = MediaPlayer & {
  readonly state: MediaState
  start(options: MediaStartOptions): Promise<void>
  readonly progress: MediaProgress
  pause(): Promise<void> | void
  resume(): Promise<void>
  seek(seconds: number): Promise<void>
  stop(): Promise<void> | void
  setVolume(volume: number): void
}

export type WebRadioState = 'idle' | 'connecting' | 'buffering' | 'playing' | 'stalled' | 'retrying' | 'error'

export type WebRadioStartOptions = {
  url: string
  volume?: number
  sampleRate?: number
  reconnect?: boolean
  onStateChanged?: (state: WebRadioState, reason?: string) => void
}

export type WebRadioCapability = {
  readonly state: WebRadioState
  start(options: WebRadioStartOptions): Promise<void>
  stop(): Promise<void> | void
  setVolume(volume: number): void
}

export interface MediaSession extends Omit<DeviceMediaSession, 'stop'> {
  close(): AsyncResult<void, ModOperationError>
  [Symbol.asyncDispose](): Promise<void>
}

export interface FiniteMediaSession extends MediaSession, Pick<DeviceFiniteMediaSession, 'pause' | 'resume' | 'seek'> {}

export interface ModMediaCapability {
  open(source: LiveMediaSource, options: MediaOpenOptions): AsyncResult<MediaSession, ModOperationError>
  open(source: FiniteMediaSource, options: MediaOpenOptions): AsyncResult<FiniteMediaSession, ModOperationError>
}

export interface WebRadioSession {
  readonly state: WebRadioState
  setVolume(volume: number): void
  close(): AsyncResult<void, ModOperationError>
  [Symbol.asyncDispose](): Promise<void>
}

export interface ModWebRadioCapability {
  open(options: WebRadioStartOptions): AsyncResult<WebRadioSession, ModOperationError>
}
