import type { PreferenceConfig } from 'loadPreference'
import { createAppControllerApplication } from 'app-controller'
import { DogFace, SimpleFace, SmallFace } from 'behaviors/face'
import Camera from 'camera'
import type {
  HostConnectivity,
  MediaCapability,
  RemoteConversationSession,
  RobotLed,
  RobotUI,
  SpeechPlayback,
  StackchanContext,
} from 'capabilities'
import { type BatteryLevelReader, ChatStatusBar } from 'chat-status-bar'
import { DOMAIN } from 'consts'
import type { DrawerButtonViewSpec } from 'drawer'
import { DynamixelDriver } from 'dynamixel-driver'
import IMU from 'imu'
import { createJitomeFace } from 'jitome-face'
import Led from 'led'
import { M5StackChanServoDriver } from 'm5stackchan-servo-driver'
import config from 'mc/config'
import Microphone from 'microphone'
import Modules from 'modules'
import type { MotionDriver } from 'motion-controller'
import { NoneDriver } from 'none-driver'
import { DealWithItFace } from 'parts/image/deal-with-it-face'
import { ImageAvatarFace } from 'parts/image/image-avatar-face'
import type { Container as PiuContainer } from 'piu/MC'
import Preference from 'preference'
import PY32Led from 'py32-led'
import type { RealtimeQoSPort } from 'realtime-qos'
import { RS30XDriver } from 'rs30x-driver'
import { lazySpeechPlayback } from 'runtime-audio'
import { StackchanRuntimeContext } from 'runtime-context'
import { SCServoDriver } from 'scservo-driver'
import { PWMServoDriver } from 'sg90-driver'
import Speaker from 'speaker'
import { SpeechPlayback as ElevenLabsPlayback } from 'speech-playback-elevenlabs'
import { SpeechPlayback as LocalPlayback } from 'speech-playback-local'
import { SpeechPlayback as OpenAIPlayback } from 'speech-playback-openai'
import { SpeechPlayback as RemotePlayback } from 'speech-playback-remote'
import { SpeechPlayback as StackchanVoicePlayback } from 'speech-playback-stackchan-voice'
import type { SpeakerSpeechPlayback } from 'speech-playback-types'
import { SpeechPlayback as VoiceVoxPlayback } from 'speech-playback-voicevox'
import { SpeechPlayback as VoiceVoxWebPlayback } from 'speech-playback-voicevox-web'
import Touch, { type TouchOptions } from 'touch'
import TouchPanel from 'touch-panel'
import { canonicalizeVolume } from 'volume-model'
import type { CreateAudioRuntime, LeaseFactory, RuntimeOptions } from '../modules/voice/runtime-types.js'

type DeviceButton = {
  read: () => number
  onChanged: (this: DeviceButton) => void
}

type UIOptions = {
  avatar?: string
  drawerButtons?: DrawerButtonViewSpec[]
  displayListLength?: number
}

export type StackchanContextOptions = {
  connectivity?: HostConnectivity
  remoteConversationSession?: RemoteConversationSession
  realtimeQoS?: RealtimeQoSPort
  closeHandlers?: ReadonlyArray<() => void | Promise<void>>
}

type GlobalEnvironment = {
  button?: Partial<Record<'a' | 'b' | 'c' | 'power', DeviceButton>>
  device?: {
    sensor?: {
      IMU?: new (options: unknown) => unknown
      TouchPanel?: ConstructorParameters<typeof TouchPanel>[0]
    }
  }
}

const globalEnv = globalThis as typeof globalThis & GlobalEnvironment

export type HostDeviceEnvironment = GlobalEnvironment['device']

type MediaPlayerConstructor = new (getSpeaker: () => StackchanContext['audio']['speaker']) => MediaCapability

// Leave room for a multiline balloon and the face in the same dirty region.
const DEFAULT_UI_DISPLAY_LIST_LENGTH = 8192

function asUIOptions(param: unknown): UIOptions {
  return (param ?? {}) as UIOptions
}

function loadBatteryLevelReader(): BatteryLevelReader | undefined {
  if (!Modules.has('battery-status')) return undefined
  try {
    return Modules.importNow('battery-status') as BatteryLevelReader
  } catch (error) {
    trace(`[ui] battery status unavailable: ${String(error)}\n`)
    return undefined
  }
}

function createStackchanUI(face: PiuContainer, options: UIOptions = {}): RobotUI {
  // All startup paths share a configurable default. Capacity is exercised by Piu tests.
  return createAppControllerApplication(
    {
      face,
      appBar: new ChatStatusBar({ readBatteryLevel: loadBatteryLevelReader() }),
      drawerButtons: options.drawerButtons,
    },
    { displayListLength: options.displayListLength ?? DEFAULT_UI_DISPLAY_LIST_LENGTH },
  )
}

function configNumber(value: unknown): number | undefined {
  return typeof value === 'number' && Number.isFinite(value) ? value : undefined
}

function createTouchOptions(): TouchOptions {
  return {
    count: configNumber(config.touchCount),
    intervalMs: configNumber(config.touchIntervalMs),
    idleIntervalMs: configNumber(config.touchIdleIntervalMs),
    activeIntervalMs: configNumber(config.touchActiveIntervalMs),
    releaseDebounceMs: configNumber(config.touchReleaseDebounceMs),
  }
}

export function getHostDeviceEnvironment(): HostDeviceEnvironment {
  return globalEnv.device
}

export function createStackchanContext(
  preferences: PreferenceConfig,
  options: StackchanContextOptions = {},
): StackchanContext {
  const drivers = new Map<string, (param: unknown) => MotionDriver>([
    ['scservo', (param) => new SCServoDriver(param as ConstructorParameters<typeof SCServoDriver>[0])],
    [
      'm5stackchan',
      (param) =>
        new M5StackChanServoDriver({
          ...(typeof param === 'object' && param !== null ? param : {}),
          exchange: Modules.has('m5stackchan-scservo-exchange')
            ? Modules.importNow('m5stackchan-scservo-exchange')
            : undefined,
        }),
    ],
    ['dynamixel', (param) => new DynamixelDriver(param as ConstructorParameters<typeof DynamixelDriver>[0])],
    ['pwm', (param) => new PWMServoDriver(param as ConstructorParameters<typeof PWMServoDriver>[0])],
    ['rs30x', (param) => new RS30XDriver(param as ConstructorParameters<typeof RS30XDriver>[0])],
    ['none', () => new NoneDriver()],
  ])
  const speechPlayers = new Map<string, (param: unknown) => SpeechPlayback | SpeakerSpeechPlayback>([
    ['local', (param) => new LocalPlayback(param as ConstructorParameters<typeof LocalPlayback>[0])],
    ['remote', (param) => new RemotePlayback(param as ConstructorParameters<typeof RemotePlayback>[0])],
    ['voicevox', (param) => new VoiceVoxPlayback(param as ConstructorParameters<typeof VoiceVoxPlayback>[0])],
    ['voicevox-web', (param) => new VoiceVoxWebPlayback(param as ConstructorParameters<typeof VoiceVoxWebPlayback>[0])],
    ['elevenlabs', (param) => new ElevenLabsPlayback(param as ConstructorParameters<typeof ElevenLabsPlayback>[0])],
    ['openai', (param) => new OpenAIPlayback(param as ConstructorParameters<typeof OpenAIPlayback>[0])],
    [
      'stackchan-voice',
      (param) => new StackchanVoicePlayback(param as ConstructorParameters<typeof StackchanVoicePlayback>[0]),
    ],
  ])
  if (Modules.has('speech-playback-sanotts')) {
    speechPlayers.set('sanotts', (param) => {
      const { SpeechPlayback } = Modules.importNow('speech-playback-sanotts', true) as {
        SpeechPlayback: new (options: unknown) => SpeakerSpeechPlayback
      }
      return new SpeechPlayback(param)
    })
  }
  const trialSpeechKeys = ['kome-min', 'kome', 'mame'] as const
  if (Modules.has('speech-playback-local-model')) {
    for (const preset of trialSpeechKeys)
      speechPlayers.set(preset, (param) => {
        const { SpeechPlayback } = Modules.importNow('speech-playback-local-model', true) as {
          SpeechPlayback: new (preset: (typeof trialSpeechKeys)[number], options: unknown) => SpeakerSpeechPlayback
        }
        return new SpeechPlayback(preset, param)
      })
  }
  const uiControllers = new Map<string, (param: unknown) => RobotUI>([
    ['dog', (param) => createStackchanUI(new DogFace(), asUIOptions(param))],
    ['jitome', (param) => createStackchanUI(createJitomeFace().content, asUIOptions(param))],
    ['deal-with-it', (param) => createStackchanUI(new DealWithItFace(), asUIOptions(param))],
    ['simple', (param) => createStackchanUI(new SimpleFace(), asUIOptions(param))],
    [
      'image',
      (param) => {
        const options = asUIOptions(param)
        return createStackchanUI(new ImageAvatarFace({ pack: options.avatar }), options)
      },
    ],
    ['small-face', (param) => createStackchanUI(new SmallFace(), asUIOptions(param))],
  ])

  if (Modules.has('guruguru-face')) {
    uiControllers.set('guruguru', (param) => {
      const { createGuruguruFace } = Modules.importNow('guruguru-face', true) as { createGuruguruFace(): PiuContainer }
      return createStackchanUI(createGuruguruFace(), asUIOptions(param))
    })
  }

  const errors: string[] = []

  // Servo Driver
  const driverPrefs = preferences.driver
  const driverKey = driverPrefs.type ?? 'scservo'
  const Driver = drivers.get(driverKey)

  // Standalone speech playback
  const ttsPrefs = preferences.tts
  const configuredTts = ttsPrefs.type ?? 'local'
  const ttsKey =
    (configuredTts === 'sanotts' || trialSpeechKeys.some((key) => key === configuredTts)) &&
    !speechPlayers.has(configuredTts)
      ? 'stackchan-voice'
      : configuredTts
  const createSpeechPlayback = speechPlayers.get(ttsKey)

  // UI
  const uiPrefs = preferences.ui
  const configuredFace = uiPrefs.type ?? 'simple'
  const uiKey = configuredFace === 'guruguru' && !uiControllers.has(configuredFace) ? 'simple' : configuredFace
  const UI = uiControllers.get(uiKey)

  if (!Driver || !UI) {
    for (const [key, klass] of [
      [driverKey, Driver],
      [uiKey, UI],
    ]) {
      if (klass == null) {
        errors.push(`type "${key}" does not exist`)
      }
    }
    throw new Error(errors.join('\n'))
  }

  trace(`[main] speech playback: ${ttsKey}\n`)

  const driver = Driver(driverPrefs)
  const ui = UI(uiPrefs)
  const speechPlayback = lazySpeechPlayback(() => {
    if (!createSpeechPlayback) throw new Error(`type "${ttsKey}" does not exist`)
    return createSpeechPlayback(ttsPrefs)
  })

  const touch = config.Touch ? new Touch(config.Touch, createTouchOptions()) : undefined
  const wasmSensors = Modules.has('wasm-button-bridge')
    ? (Modules.importNow('wasm-button-bridge') as {
        WasmTouchPanel: ConstructorParameters<typeof TouchPanel>[0]
        WasmIMU: ConstructorParameters<typeof IMU>[0]
      })
    : undefined
  const touchPanelConstructor = (config.TouchPanel ??
    globalEnv.device?.sensor?.TouchPanel ??
    wasmSensors?.WasmTouchPanel) as ConstructorParameters<typeof TouchPanel>[0] | undefined
  if (globalEnv.device?.sensor?.TouchPanel && !config.TouchPanel) {
    trace('[main] using device.sensor.TouchPanel fallback\n')
  }
  const touchPanel = touchPanelConstructor ? new TouchPanel(touchPanelConstructor) : undefined
  const imuConstructor = (globalEnv.device?.sensor?.IMU ?? wasmSensors?.WasmIMU) as
    | ConstructorParameters<typeof IMU>[0]
    | undefined
  const imu = imuConstructor ? new IMU(imuConstructor) : undefined
  const microphone = Modules.has('audio-in') ? new Microphone() : undefined
  const camera = new Camera()
  const speaker = new Speaker({ volume: ttsPrefs.volume })
  const media = Modules.has('media-player')
    ? new (Modules.importNow('media-player') as MediaPlayerConstructor)(() => context.audio.speaker)
    : undefined

  const configLed = preferences.led
  const ledEntries: [string, RobotLed][] = Object.entries(configLed).flatMap(
    ([key, ledConfig]): [string, RobotLed][] => {
      const candidate = ledConfig as {
        type?: unknown
        pin?: unknown
        length?: unknown
        order?: unknown
        ledPin?: unknown
        address?: unknown
      }
      if (
        typeof ledConfig !== 'object' ||
        ledConfig == null ||
        (candidate.length !== undefined && typeof candidate.length !== 'number') ||
        (candidate.order !== undefined && typeof candidate.order !== 'string') ||
        (candidate.ledPin !== undefined && typeof candidate.ledPin !== 'number') ||
        (candidate.address !== undefined && typeof candidate.address !== 'number')
      ) {
        trace(`[main] skip led config (invalid shape): ${key}\n`)
        return []
      }
      if (candidate.type === 'py32') {
        if (typeof candidate.ledPin !== 'number') {
          trace(`[main] skip py32 led config (missing/invalid ledPin): ${key}\n`)
          return []
        }
        return [[key, new PY32Led(candidate as { length?: number; ledPin?: number; address?: number })]]
      }
      if (typeof candidate.pin !== 'number') {
        trace(`[main] skip led config (missing/invalid pin): ${key}\n`)
        return []
      }
      return [[key, new Led(candidate as { pin: number; length?: number; order?: string })]]
    },
  )
  const led: Record<string, RobotLed> = {}
  for (const [key, value] of ledEntries) {
    led[key] = value
  }

  const contextParams = {
    createVoiceRuntime(acquireExclusive: RuntimeOptions['acquireExclusive']) {
      const { createAudioRuntime } = Modules.importNow('stackchan/voice/device', true) as {
        createAudioRuntime: CreateAudioRuntime
      }
      return createAudioRuntime({
        acquireExclusive,
        openNativeLease(options) {
          if (
            !['gpt-live-webrtc', 'gemini-live-webrtc'].includes(options.requirements.nativeBackend ?? '') ||
            !Modules.has('realtimeConversation/audioLease')
          )
            throw Object.assign(new Error('Unsupported native audio backend'), { code: 'unsupported_capability' })
          const backend = Modules.importNow('realtimeConversation/audioLease', true) as {
            openRealtimeAudioLease: LeaseFactory
          }
          return backend.openRealtimeAudioLease(options)
        },
      })
    },
    driver,
    ui,
    speechPlayback,
    button: globalEnv.button,
    touch,
    touchPanel,
    imu,
    connectivity: options.connectivity,
    remoteConversationSession: options.remoteConversationSession,
    realtimeQoS: options.realtimeQoS,
    closeHandlers: options.closeHandlers,
    speaker,
    media,
    volume: canonicalizeVolume(ttsPrefs.volume),
    onVolumeChanged: (volume: number) => Preference.set(DOMAIN.tts, 'volume', String(volume)),
    microphone,
    camera,
    led,
  } satisfies ConstructorParameters<typeof StackchanRuntimeContext>[0]
  const context: StackchanContext = new StackchanRuntimeContext(contextParams)
  return context
}
