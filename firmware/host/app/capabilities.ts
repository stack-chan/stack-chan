import type { BorrowedAudioBuffer, OwnedAudioBuffer } from 'audio-buffer'
import type { ModCameraFrame, RobotCamera } from 'camera'
import type { DrawerButtonViewSpec, DrawerOption, IconName } from 'drawer'
import type { Emotion, FaceEyeKey, FaceState, FaceThemeKey } from 'face-state'
import type { HandAnimationName } from 'hands'
import type IMU from 'imu'
import type { ButtonInputEvent } from 'input-event'
import type { LocalPeerCapability, LocalPeerOpenOptions, LocalPeerSession } from 'local-peer-types'
import type { I18nCapability } from 'localization'
import type { MiniAppRegistryCapability } from 'mini-app'
import type { MotionControllerPose, MotionDurationSeconds } from 'motion-controller'
import type { Container as PiuContainer, Content as PiuContent } from 'piu/MC'
import type { RealtimeConversationPerformance } from 'realtime-qos'
import type { SpeakerSpeechPlayback, SpeechPlayback } from 'speech-playback-types'
import type { SceneFactory } from 'stackchan/scene'
import type { AsyncResult, Result } from 'stackchan-result'
import type { Pose, Vector3 } from 'stackchan-util'
import type Touch from 'touch'
import type TouchPanel from 'touch-panel'
import type { HttpListener, HttpRoute, HttpServer, HttpServerCreateOptions } from '../../typings/mod-http.js'
import type { ModOperationError } from '../../typings/mod-operation-error.js'
import type { ModMediaCapability, ModWebRadioCapability } from '../modules/audio/media-types.js'
import type {
  VoiceSignal as AbortSignal,
  AudioSink,
  CascadedOptions,
  ConversationPipeline,
  PcmFormat,
  PcmProducer,
  PipelineOptions,
  PushToTalkController,
  Microphone as VoiceMicrophone,
  VoiceScope,
  VoiceSignal,
  Speaker as VoiceSpeaker,
} from '../modules/voice/contracts.js'
import type { LiveOptions } from '../modules/voice/live-options.js'

export type {
  JsonValue,
  LocalPeerBroadcastReceipt,
  LocalPeerCapability,
  LocalPeerDeliveryReceipt,
  LocalPeerErrorCode,
  LocalPeerInfo,
  LocalPeerMessage,
  LocalPeerOpenOptions,
  LocalPeerSession,
} from 'local-peer-types'
export { LocalPeerError } from 'local-peer-types'

export type { RealtimeConversationPerformance } from 'realtime-qos'
export type { SpeakerSpeechPlayback, SpeechPlayback } from 'speech-playback-types'
export type { ModOperationError } from '../../typings/mod-operation-error.js'

export type UIEffect = PiuContent
export type RobotLed = {
  on(r: number, g: number, b: number, duration?: number, index?: number, count?: number): void
  off(index?: number, count?: number): void
  blink(r: number, g: number, b: number, duration: number, index?: number, count?: number): void
  rainbow(index?: number, count?: number): void
}

export type { I18nCapability } from 'localization'
export type {
  MiniAppContext,
  MiniAppDefinition,
  MiniAppRegistryCapability,
  MiniAppScope,
} from 'mini-app'
export type { DrawerButtonViewSpec, DrawerOption }

export type MainScreenOptions = {
  onClose?: () => void
}

export type RobotUI = {
  readonly miniApps: MiniAppRegistryCapability
  update: (interval: number, faceState: FaceState) => void
  addEffect(effect: UIEffect, key?: string | symbol): void
  removeEffect(effect: UIEffect): void
  application?: unknown
  setFace(face: PiuContainer): void
  /** Select one of the built-in hand animations shown around the face. */
  setHandAnimation(animation: HandAnimationName): void
  /** Enable or disable periodic face motions without replacing or hiding the current face. */
  setFaceMotionEnabled?(enabled: boolean): void
  /** Show or hide the connection indicator in the status bar. */
  setConnectionIndicator?(visible: boolean): void
  /**
   * Replace the swappable main component (e.g. a full-area dialog) while keeping AppBar/Drawer active.
   * When options.onClose (or an onClose callback) is provided, it runs once whenever this screen is
   * replaced by showFace(), another setMain(), the mini-app launcher, or context shutdown.
   * Returns an idempotent close function that restores the face if this screen is still active.
   */
  setMain(content: PiuContainer, options?: MainScreenOptions | (() => void)): () => void
  /** Restore the face as the main component after a dialog was shown via setMain. */
  showFace(): void
  setDrawerButtons(buttons: DrawerButtonViewSpec[]): void
  addDrawerButton(button: DrawerButtonViewSpec): void
  removeDrawerButton(key: string): void
  setDrawerButtonState(key: string, active: boolean): void
  bindDrawerAction(key: string, callback: (value?: string) => void): boolean
  unbindDrawerAction(key: string): void
  openDrawer(): void
  closeDrawer(): void
  toggleDrawer(): void
}

export type Button = {
  subscribe(handler: (event: ButtonInputEvent) => void): () => void
}

export type DrawerButtonSpec = {
  key: string
  label: string
  callback: (value?: string) => unknown
  kind?: 'action' | 'choice' | 'swatch' | 'toggle'
  initialState?: boolean
  value?: string
  options?: DrawerOption[]
  icon?: IconName
}

export type DrawerCapability = {
  addDrawerButton: (button: DrawerButtonSpec) => Disposable
  removeDrawerButton: (key: string) => void
  clearDrawerButtons: () => void
  setDrawerButtonState: (key: string, active: boolean) => void
}

export type FaceCapability = {
  setColor(key: FaceThemeKey, r: number, g: number, b: number): void
  setEmotion(emotion: Emotion): void
  setEyeOpen(key: FaceEyeKey, value: number): void
  setMouthOpen(value: number, immediate?: boolean): void
}

export type MotionTorqueLease = Readonly<{
  readYaw?(): AsyncResult<number, ModOperationError>
  readYawSpeed?(): AsyncResult<number, ModOperationError>
  readPitch?(): AsyncResult<number, ModOperationError>
  prepareYawPWM?(): AsyncResult<void, ModOperationError>
  renewYawPWM?(receivedAt: number): void
  writeYawPWM?(velocity: number): AsyncResult<void, ModOperationError>
  setPitch?(pitch: number, time: MotionDurationSeconds): AsyncResult<void, ModOperationError>
  readRotation?(): AsyncResult<Pose['rotation'], ModOperationError>
  setPose(pose: Pose, time?: MotionDurationSeconds): AsyncResult<void, ModOperationError>
  close(): AsyncResult<void, ModOperationError>
  [Symbol.asyncDispose](): Promise<void>
}>

export type MotionCapability = {
  pose: MotionControllerPose
  /** Requests a feedback sample. The pose cache updates when the driver completes the read. */
  refreshPose?(): void
  lookAt(position: Vector3): void
  lookAway(): void
  setPose(pose: Pose, time?: MotionDurationSeconds): AsyncResult<void, ModOperationError>
  setTorque(torque: boolean): AsyncResult<void, ModOperationError>
  acquireTorque(mode?: 'yaw-pwm'): AsyncResult<MotionTorqueLease, ModOperationError>
  withTemporaryTorque(
    move: (setPose: MotionCapability['setPose']) => AsyncResult<void, ModOperationError>,
  ): AsyncResult<void, ModOperationError>
}

export type AudioCapability = {
  createCancelScope(parent?: VoiceSignal): VoiceScope
  pcm: {
    createSink(format: PcmFormat, write: (bytes: Uint8Array) => void | Promise<void>): AudioSink
    createSource(format: PcmFormat, historyBytes?: number): PcmProducer
  }
  /** Shared saved audio volume, 0..1 linear gain. Media scales it to its output limit. */
  volume?: number
  speaker: VoiceSpeaker
  microphone?: VoiceMicrophone
  /** Borrows the player while installed and returns the detached previous player for restoration. Audio must be idle. */
  setSpeechPlayback(
    playback: SpeechPlayback | SpeakerSpeechPlayback,
  ): Result<SpeechPlayback | SpeakerSpeechPlayback, ModOperationError>
  say(text: string, volume?: number): AsyncResult<string, ModOperationError>
  /** Sings raw koe notation. Returns a failure when the active player does not support singing. */
  sing(koe: string, volume?: number): AsyncResult<string, ModOperationError>
  record(durationMilliSec?: number): AsyncResult<OwnedAudioBuffer, ModOperationError>
  tone(hz: number, duration: number, volume?: number): AsyncResult<void, ModOperationError>
  /**
   * Attempts to play an audio buffer.
   * Returns an error when playback is unsupported, the buffer is empty, or playback fails.
   */
  playAudio(buffer: BorrowedAudioBuffer): AsyncResult<void, ModOperationError>
  /** Continuous MP3 streaming, available only on supported targets. */
  webRadio?: ModWebRadioCapability
  /** Live or finite MP3 playback on supported targets. */
  media?: ModMediaCapability
}

export type * from '../modules/audio/media-types.js'

export type InputCapability = {
  button?: Partial<Record<'a' | 'b' | 'c' | 'power', Button>>
  /** Present only when the target platform exposes a screen touch driver as `config.Touch`. */
  touch?: Touch
  /** Present only when the target platform exposes a top touch-panel driver as `config.TouchPanel`. */
  touchPanel?: Pick<TouchPanel, keyof TouchPanel>
  /** Present only when the target platform exposes an IMU through the device sensor environment. */
  imu?: Pick<IMU, keyof IMU>
}

export type LightingCapability = {
  led: Record<string, RobotLed>
  lightOn(ledName: string, r: number, g: number, b: number, duration?: number, index?: number, count?: number): void
  lightOff(ledName: string, index?: number, count?: number): void
  lightBlink(ledName: string, r: number, g: number, b: number, duration: number, index?: number, count?: number): void
  lightRainbow(ledName: string, index?: number, count?: number): void
}

export type CameraSession = {
  capture(options?: Parameters<RobotCamera['capture']>[0]): AsyncResult<ModCameraFrame | undefined, ModOperationError>
  close(): AsyncResult<void, ModOperationError>
  [Symbol.asyncDispose](): Promise<void>
}

export type ModCameraCapability = {
  open(options?: Parameters<RobotCamera['start']>[0]): AsyncResult<CameraSession, ModOperationError>
}

export type RemoteConversationState = 'standby' | 'connecting' | 'listening' | 'recognizing' | 'speaking' | 'blocked'
export type RemoteConversationTransportState = 'disconnected' | 'unsupported' | 'ready'
export type RemoteConversationActivationState = 'inactive' | 'active'
export type RemoteConversationListener = (state: RemoteConversationState, error?: string) => void
export type RemoteConversationTransportListener = (state: RemoteConversationTransportState) => void

export type RemoteConversationSessionDelegate = {
  readonly state: RemoteConversationState
  readonly lastError?: string
  readonly transportState: RemoteConversationTransportState
  requestStart(): string
  requestStop(): string
  subscribe(listener: RemoteConversationListener): () => void
  subscribeTransport(listener: RemoteConversationTransportListener): () => void
}

export type RemoteConversationSession = RemoteConversationSessionDelegate & {
  readonly activationState: RemoteConversationActivationState
  activate(): void
  deactivate(): void
}

export type ModRemoteConversationSession = Omit<
  RemoteConversationSession,
  'activate' | 'deactivate' | 'requestStart' | 'requestStop'
> & {
  activate(): Result<void, ModOperationError>
  deactivate(): Result<void, ModOperationError>
  requestStart(): Result<string, ModOperationError>
  requestStop(): Result<string, ModOperationError>
}

type SessionCommand<K extends 'submit' | 'interrupt' | 'setMicrophoneMuted' | 'close'> = (
  ...args: Parameters<ConversationPipeline[K]>
) => AsyncResult<Awaited<ReturnType<ConversationPipeline[K]>>, ModOperationError>

export type ModConversation = {
  readonly capabilities: ConversationPipeline['capabilities']
  submit: SessionCommand<'submit'>
  interrupt: SessionCommand<'interrupt'>
  setVolume: ConversationPipeline['setVolume']
  setMicrophoneMuted: SessionCommand<'setMicrophoneMuted'>
  close: SessionCommand<'close'>
  [Symbol.asyncDispose](): Promise<void>
}

export type ConversationCreateOptions<Provider> = Omit<PipelineOptions, 'microphone' | 'speaker' | 'conversation'> & {
  readonly provider: Provider
}

export type PreparedConversation = {
  start(signal?: VoiceSignal): AsyncResult<ModConversation, ModOperationError>
}

export type ConversationCapability = {
  readonly PushToTalk: { create(): Result<PushToTalkController, ModOperationError> }
  readonly CascadedConversation: {
    create(options: ConversationCreateOptions<CascadedOptions>): Result<PreparedConversation, ModOperationError>
  }
  readonly LiveConversation: {
    create(options: ConversationCreateOptions<LiveOptions>): Result<PreparedConversation, ModOperationError>
  }
  remoteSession?: ModRemoteConversationSession
  /** Open after network readiness, before connecting. The host also closes the session at context shutdown. */
  openRealtimePerformance?(): RealtimeConversationPerformance
}

export type NetworkReadyResult =
  | {
      status: 'connected'
    }
  | {
      status: 'skipped'
      reason: string
    }
  | {
      status: 'failed'
      reason: string
    }

export type NetworkCapability = {
  /**
   * Resolves when the host boot Wi-Fi attempt connects, is skipped because credentials are unavailable,
   * or fails with an observable reason.
   */
  ready: Promise<NetworkReadyResult>
}

export type HostConnectivity = {
  network?: NetworkCapability
  /** Nearby peer messaging over a platform-supported transport such as ESP-NOW or BLE Serial. */
  localPeer?: LocalPeerCapability
}

export type { HttpListener, HttpRoute, HttpServer, HttpServerCreateOptions }

export type ModLocalPeerCapability = Pick<LocalPeerCapability, 'id'> & {
  open(options: LocalPeerOpenOptions): AsyncResult<LocalPeerSession, ModOperationError>
}

export type AudioCallEndpoint = {
  origin: string
  deviceToken: string
  certificate?: string
}

export type AudioCallState = Readonly<{
  state: 'connecting' | 'connected' | 'closed'
  neckControl: 'disabled' | 'active' | 'unavailable'
}>

export type AudioCallSession = {
  readonly id: string
  subscribeState(listener: (state: AudioCallState) => void): () => void
  subscribePlaybackLevel(listener: (level: number) => void): () => void
  setMuted(muted: boolean): AsyncResult<void, ModOperationError>
  close(): AsyncResult<void, ModOperationError>
}

export type IncomingAudioCall = {
  readonly id: string
  readonly cameraAvailable?: true
  subscribeState(listener: (state: 'ringing' | 'accepting' | 'closed') => void): () => void
  accept(options: { neckControl: boolean; camera?: boolean }): AsyncResult<AudioCallSession, ModOperationError>
}

export type AudioCallListener = {
  subscribeIncoming(listener: (incoming: IncomingAudioCall) => void): () => void
  close(): AsyncResult<void, ModOperationError>
}

export type AudioCallCapability = {
  listen(options: { endpoint: AudioCallEndpoint }): Result<AudioCallListener, ModOperationError>
}

export type ConnectivityCapability = Omit<HostConnectivity, 'localPeer'> & {
  audioCall?: AudioCallCapability
  localPeer?: ModLocalPeerCapability
  readonly HttpServer: {
    create(options: HttpServerCreateOptions): Result<HttpServer, ModOperationError>
  }
}

export type LogCapability = Readonly<{
  info(message: string): void
  warn(message: string): void
  error(message: string): void
  debug(message: string): void
}>

export type LifecycleCapability = {
  readonly closed: boolean
  readonly signal: AbortSignal
  onClose(cleanup: () => void | Promise<void>): void

  /**
   * Releases resources owned by the app runtime context.
   * The method is idempotent and returns a failure when an owned resource cannot be closed.
   */
  close(): AsyncResult<void, ModOperationError>
}

export type BalloonTail = 'top-left' | 'top-right' | 'bottom-left' | 'bottom-right'

export type ShowBalloonOptions = {
  left?: number
  right?: number
  top?: number
  bottom?: number
  width?: number
  height?: number
  tail?: BalloonTail
}

export type RuntimeUICapability = Omit<
  RobotUI,
  | 'update'
  | 'setDrawerButtons'
  | 'addDrawerButton'
  | 'removeDrawerButton'
  | 'setDrawerButtonState'
  | 'bindDrawerAction'
  | 'unbindDrawerAction'
> & {
  controller: RobotUI
  /** Value requested via setFaceMotionEnabled, independent of scoped pauses. */
  readonly faceMotionEnabled?: boolean
  /** Pause automatic face motion. Calling the returned function releases only this pause. */
  pauseFaceMotion?(): () => void
  drawer: DrawerCapability
  showBalloon(text: string, option?: ShowBalloonOptions): Disposable
  /** Display pre-wrapped rows with fixed-height Labels; rows are reused. */
  showBalloonLines?(lines: readonly string[], option?: ShowBalloonOptions): Disposable
  hideBalloon(): void
}

export type StackchanCapabilityNamespaces = {
  face: FaceCapability
  motion: MotionCapability
  scene: SceneFactory
  audio: AudioCapability
  /**
   * Host-owned localization boundary for MOD UI. Keeping this on the context
   * lets the host select the locale and resolve installed MOD resources.
   */
  i18n: I18nCapability
  input: InputCapability
  lighting: LightingCapability
  camera?: ModCameraCapability
  conversation: ConversationCapability
  connectivity: ConnectivityCapability
  lifecycle: LifecycleCapability
  log: LogCapability
  ui: RuntimeUICapability
}

export type StackchanContext = StackchanCapabilityNamespaces
