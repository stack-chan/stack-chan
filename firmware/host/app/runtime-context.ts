import type { BorrowedAudioBuffer, OwnedAudioBuffer } from 'audio-buffer'
import type {
  AudioCallCapability,
  AudioCallListener,
  AudioCapability,
  ConnectivityCapability,
  ConversationCapability,
  ConversationCreateOptions,
  FaceCapability,
  HostConnectivity,
  I18nCapability,
  InputCapability,
  LifecycleCapability,
  LightingCapability,
  ModOperationError,
  MotionCapability,
  MotionTorqueLease,
  RemoteConversationSession,
  RobotUI,
  RuntimeUICapability,
  ShowBalloonOptions,
  StackchanContext,
} from 'capabilities'
import {
  closeContextChildren,
  contextLog,
  createContextLifecycle,
  createScopedContext,
  createTorqueHolds,
  errorMessage,
} from 'context-scope'
import type { Emotion, FaceEyeKey, FaceThemeKey } from 'face-state'
import { LocalPeerError, type LocalPeerSession } from 'local-peer-types'
import { createI18nCapability } from 'localization'
import type { openModConversation } from 'mod-conversation'
import Modules from 'modules'
import {
  MotionController,
  type MotionControllerConstructorParam,
  type MotionDriver,
  MotionTorqueCanceled,
} from 'motion-controller'
import { OwnedResources } from 'owned-resources'
import { createRealtimePerformanceScope, type RealtimeQoSPort } from 'realtime-qos'
import { type RuntimeAudioConstructorParam, StackchanRuntimeAudio } from 'runtime-audio'
import {
  type RuntimeCameraCapability,
  type RuntimeCameraConstructorParam,
  StackchanRuntimeCamera,
} from 'runtime-camera'
import { type RuntimeInputConstructorParam, StackchanRuntimeInput } from 'runtime-input'
import { type RuntimeLightingConstructorParam, StackchanRuntimeLighting } from 'runtime-lighting'
import { StackchanRuntimeUI } from 'runtime-ui'
import type { createRuntimeScene } from 'scene-runtime'
import { type ScreenChangeListener, ScreenKind } from 'screen-coordinator'
import type { SceneFactory } from 'stackchan/scene'
import type { Conversation, InputItem, Microphone, Speaker } from 'stackchan/voice/contracts'
import type { LiveOptions, TranscriptDecisionTrigger } from 'stackchan/voice/live-options'
import { createPcmSink, createPcmSource } from 'stackchan/voice/media'
import { createVoiceScope, deferred } from 'stackchan/voice/scope'
import { type AsyncResult, err, fromMaybe, fromPromise, ok, type Result } from 'stackchan-result'
import { type Maybe, type Pose, type Vector3, waitForCompletion } from 'stackchan-util'
import Timer from 'timer'
import type { HttpServerService } from '../../typings/mod-http.js'

const INTERVAL_FACE = 1000 / 30

const contextClosed = () => err<ModOperationError>({ code: 'context-closed', message: 'Stack-chan context is closed' })

const audioError = (cause: unknown): ModOperationError => {
  const message = errorMessage(cause, 'audio operation failed')
  return {
    code: message === 'audio busy' ? 'audio-busy' : 'audio-failed',
    message,
  }
}
function attempt<T>(
  operation: () => T,
  code: ModOperationError['code'],
  fallback = code === 'conversation-failed' ? 'conversation operation failed' : code,
): Result<T, ModOperationError> {
  try {
    return ok(operation())
  } catch (cause) {
    return err({ code, message: errorMessage(cause, fallback) })
  }
}

function snapshotDelegation(delegation: unknown): unknown {
  if (delegation === null || typeof delegation !== 'object') return delegation
  const { kind } = delegation as { kind?: unknown }
  if (kind === 'none') return { kind: 'none' }
  if (kind === 'client') return { kind: 'client', delegate: (delegation as { delegate?: unknown }).delegate }
  if (kind === 'hosted') {
    const { model, instructions, tools } = delegation as { model?: unknown; instructions?: unknown; tools?: unknown }
    return {
      kind: 'hosted',
      ...(model !== undefined ? { model } : {}),
      ...(instructions !== undefined ? { instructions } : {}),
      ...(tools !== undefined ? { tools } : {}),
    }
  }
  return { kind }
}

function snapshotTriggers(triggers: readonly TranscriptDecisionTrigger[]): TranscriptDecisionTrigger[] {
  return triggers.map((trigger) => {
    if (!trigger || typeof trigger !== 'object') return trigger
    const { type, event_type, decisions } = trigger
    if (!decisions || !Array.isArray(decisions.questions)) return trigger
    return {
      type,
      event_type,
      decisions: {
        questions: decisions.questions.map((question) => {
          if (!question || typeof question !== 'object') return question
          const { type, name, instructions, choices } = question
          if (!Array.isArray(choices)) return question
          return {
            type,
            name,
            instructions,
            choices: choices.map((choice) => (choice && typeof choice === 'object' ? { value: choice.value } : choice)),
          }
        }),
      },
    }
  })
}

function bindProviderAccessors(descriptor: PropertyDescriptor, provider: object): void {
  const { get, set } = descriptor
  if (get) descriptor.get = () => get.call(provider)
  if (set) descriptor.set = (value: unknown) => set.call(provider, value)
}

const liveCallbackKeys = [
  'onToolResult',
  'onStateChanged',
  'onTranscript',
  'onDecisionEvent',
  'onEvent',
  'onError',
] as const satisfies readonly (keyof LiveOptions)[]

const LIVE_CALLBACK_KEYS = new Set<PropertyKey>(liveCallbackKeys)

const LIVE_OPTION_KEYS = new Set<PropertyKey>([
  'apiKey',
  'signaling',
  'delegation',
  'model',
  'voice',
  'instructions',
  'triggers',
  'toolTimeout',
  ...liveCallbackKeys,
] satisfies (keyof LiveOptions)[])

function snapshotConversationProvider<Provider>(provider: Provider, snapshotLiveFields: boolean): Provider {
  if (provider === null || (typeof provider !== 'object' && typeof provider !== 'function')) return provider
  const prototype = Object.getPrototypeOf(provider)
  const snapshot = Object.create(null)
  const descriptors = Object.getOwnPropertyDescriptors(provider)
  const ownKeys = Reflect.ownKeys(descriptors)
  const seenKeys = new Set(ownKeys)

  for (
    let ancestor = prototype;
    ancestor !== null && ancestor !== Object.prototype && ancestor !== Function.prototype;
    ancestor = Object.getPrototypeOf(ancestor)
  ) {
    for (const key of Reflect.ownKeys(ancestor)) {
      if (key === 'constructor' || seenKeys.has(key)) continue
      seenKeys.add(key)
      const descriptor = Object.getOwnPropertyDescriptor(ancestor, key)
      if (!descriptor) continue
      if (snapshotLiveFields && LIVE_OPTION_KEYS.has(key)) descriptor.enumerable = true
      if (descriptor.get || descriptor.set) {
        bindProviderAccessors(descriptor, provider)
      } else {
        if (snapshotLiveFields && LIVE_CALLBACK_KEYS.has(key) && typeof descriptor.value === 'function') {
          descriptor.value = descriptor.value.bind(provider)
        }
        if (snapshotLiveFields && key === 'delegation') descriptor.value = snapshotDelegation(descriptor.value)
        if (snapshotLiveFields && key === 'triggers' && Array.isArray(descriptor.value)) {
          descriptor.value = snapshotTriggers(descriptor.value)
        }
      }
      Object.defineProperty(snapshot, key, descriptor)
    }
  }

  for (const key of ownKeys) {
    const descriptor = Reflect.get(descriptors, key)
    if (snapshotLiveFields && LIVE_OPTION_KEYS.has(key)) descriptor.enumerable = true
    bindProviderAccessors(descriptor, provider)
    if (snapshotLiveFields && LIVE_CALLBACK_KEYS.has(key) && typeof descriptor.value === 'function') {
      descriptor.value = descriptor.value.bind(provider)
    }
  }
  if (snapshotLiveFields) {
    const delegation = descriptors.delegation
    if (delegation && Object.hasOwn(delegation, 'value')) delegation.value = snapshotDelegation(delegation.value)
    const triggers = descriptors.triggers
    if (Array.isArray(triggers?.value)) triggers.value = snapshotTriggers(triggers.value)
  }
  return Object.defineProperties(snapshot, descriptors)
}

function snapshotProviderValue(value: unknown, seen: Map<object, unknown>): unknown {
  if (value === null || typeof value !== 'object') return value
  if (seen.has(value)) return seen.get(value)
  if (value instanceof ArrayBuffer || ArrayBuffer.isView(value)) {
    let copy: ArrayBuffer | ArrayBufferView
    if (value instanceof ArrayBuffer) {
      copy = value.slice(0)
    } else {
      const bytes = new Uint8Array(value.byteLength)
      bytes.set(new Uint8Array(value.buffer, value.byteOffset, value.byteLength))
      const View = value.constructor as new (buffer: ArrayBuffer) => ArrayBufferView
      copy = new View(bytes.buffer)
    }
    seen.set(value, copy)
    return copy
  }
  const prototype = Object.getPrototypeOf(value)
  if (!Array.isArray(value) && prototype !== Object.prototype && prototype !== null) return value
  const copy = Array.isArray(value) ? new Array(value.length) : Object.create(prototype)
  seen.set(value, copy)
  for (const [key, entry] of Object.entries(value)) {
    Object.defineProperty(copy, key, {
      value: snapshotProviderValue(entry, seen),
      enumerable: true,
      configurable: true,
      writable: true,
    })
  }
  return copy
}

function snapshotHistory(history: readonly InputItem[]): InputItem[] {
  return history.map((item) => {
    if (item.type === 'provider_item') return { ...item, value: snapshotProviderValue(item.value, new Map()) }
    if (item.type !== 'message') return { ...item }
    if (item.role === 'assistant') return { ...item, content: item.content.map((part) => ({ ...part })) }
    return {
      ...item,
      content: item.content.map((part) =>
        part.type === 'input_image' && 'image' in part
          ? { ...part, image: { ...part.image, data: new Uint8Array(part.image.data) } }
          : { ...part },
      ),
    }
  })
}

async function speechResult(operation: Promise<Maybe<string>>): Promise<Result<string, ModOperationError>> {
  try {
    return fromMaybe(await operation, audioError)
  } catch (cause) {
    return err(audioError(cause))
  }
}

const motionError = (cause: unknown): ModOperationError => ({
  code: 'motion-failed',
  message: errorMessage(cause, 'motion operation failed'),
})

type HostControllerUI = RobotUI & {
  readonly isFaceForeground?: boolean
  subscribeScreenChange?: (listener: ScreenChangeListener) => () => void
  exitMiniApp?: () => void
  createMiniAppContext?: () => StackchanContext
}

type RuntimeContextConstructorParam = RuntimeAudioConstructorParam &
  RuntimeCameraConstructorParam &
  RuntimeInputConstructorParam &
  RuntimeLightingConstructorParam &
  MotionControllerConstructorParam & {
    createVoiceRuntime: (acquireExclusive: StackchanRuntimeAudio['acquireExclusive']) => {
      microphone: NonNullable<AudioCapability['microphone']>
      speaker: AudioCapability['speaker']
    }
    connectivity?: HostConnectivity
    remoteConversationSession?: RemoteConversationSession
    realtimeQoS?: RealtimeQoSPort
    closeHandlers?: ReadonlyArray<() => void | Promise<void>>
    ui: HostControllerUI
  }

export class StackchanRuntimeContext implements StackchanContext {
  /**
   * App-owned runtime context that delegates each capability to a focused runtime.
   */
  #audioCapability: AudioCapability
  #audioRuntime: StackchanRuntimeAudio
  #connectivityCapability: ConnectivityCapability
  #conversationCapability: ConversationCapability
  #cameraRuntime: StackchanRuntimeCamera
  #faceCapability: FaceCapability
  #i18nCapability: I18nCapability
  #inputCapability: InputCapability
  #inputRuntime: StackchanRuntimeInput
  #lifecycleCapability: LifecycleCapability
  #lightingCapability: LightingCapability
  #lightingRuntime: StackchanRuntimeLighting
  #httpListeners = new Set<() => void>()
  #audioCallListeners = new Set<AudioCallListener>()
  #pendingConversationClosers = new Set<() => Promise<void>>()
  #conversationClosers = new Set<() => Promise<void>>()
  #localPeerSessions = new Set<LocalPeerSession>()
  #motionCapability: MotionCapability
  #motionController: MotionController
  #sceneRuntime?: ReturnType<typeof createRuntimeScene>
  #paused: boolean
  #faceForeground: boolean
  #realtimePerformance?: ReturnType<typeof createRealtimePerformanceScope>
  #uiCapability: RuntimeUICapability
  #uiRuntime: StackchanRuntimeUI
  #unsubscribeScreenChange: (() => void) | undefined
  #updateFaceHandler: Timer | undefined
  #closed = false
  #releasingOwnedResources = false
  #torquePending: Promise<void> | undefined
  #setTorqueHold = createTorqueHolds((torque) => fromPromise(this.#setTorque(torque), motionError))
  #torqueHeld = false
  #torqueAcquisitions = new Set<() => AsyncResult<void, ModOperationError>>()
  #children = new Set<LifecycleCapability>()
  readonly log = contextLog
  #ownedResources: OwnedResources

  constructor(params: RuntimeContextConstructorParam) {
    this.#ownedResources = new OwnedResources(params.closeHandlers)
    this.#paused = false
    this.#faceForeground = params.ui.isFaceForeground !== false
    if (params.realtimeQoS) this.#realtimePerformance = createRealtimePerformanceScope(params.realtimeQoS)
    this.#motionController = new MotionController(params, {
      isPaused: () => this.#paused,
    })
    this.#uiRuntime = new StackchanRuntimeUI(params.ui, {
      getPose: () => this.#motionController.pose,
      getGazePoint: () => this.#motionController.gazePoint,
      isPaused: () => this.#paused || !this.#faceForeground,
      onFaceMotionChanged: () => this.#syncFaceUpdateTimer(),
    })
    this.#audioRuntime = new StackchanRuntimeAudio(params, {
      isContextClosed: () => this.#closed,
      getVoiceSpeaker: () => this.#audioCapability.speaker,
      onMouthOpenChanged: (value) => this.#setMouthOpen(value),
    })
    this.#inputRuntime = new StackchanRuntimeInput(params)
    this.#cameraRuntime = new StackchanRuntimeCamera(params, () => this.#closed)
    this.#lightingRuntime = new StackchanRuntimeLighting(params)
    this.#syncFaceUpdateTimer()
    this.#unsubscribeScreenChange = params.ui.subscribeScreenChange?.((next) => {
      this.#onScreenForegroundChanged(next.kind === ScreenKind.Face)
    })
    this.#faceCapability = this.createFaceCapability()
    this.#motionCapability = this.createMotionCapability()
    this.#audioCapability = this.createAudioCapability(params.createVoiceRuntime)
    // Capture the host-owned localization service after boot selected a locale;
    // MODs receive this stable boundary instead of importing host UI internals.
    this.#i18nCapability = createI18nCapability()
    this.#inputCapability = this.createInputCapability()
    this.#lifecycleCapability = this.createLifecycleCapability()
    this.#lightingCapability = this.createLightingCapability()
    this.#conversationCapability = this.createConversationCapability(params.remoteConversationSession)
    this.#connectivityCapability = this.createConnectivityCapability(params.connectivity ?? {})
    this.#uiCapability = this.createUICapability()
    if ('createMiniAppContext' in params.ui) params.ui.createMiniAppContext = () => this.createScopedContext()
  }

  get face(): FaceCapability {
    return this.#faceCapability
  }

  get motion(): MotionCapability {
    return this.#motionCapability
  }

  readonly scene: SceneFactory = {
    create: (source) => {
      if (this.#closed) return err({ code: 'closed' })
      if (!this.#sceneRuntime) {
        const { createRuntimeScene: create } = Modules.importNow('scene-runtime', true) as {
          createRuntimeScene: typeof createRuntimeScene
        }
        this.#sceneRuntime = create({
          getOverlayPort: () => this.#uiRuntime.ui,
          openSceneExpression: () => this.#uiRuntime.openSceneExpression(),
          withTemporaryTorque: (move, done) => {
            const acquire = () => {
              if (this.#closed) done(new MotionTorqueCanceled())
              else if (this.#torquePending) void this.#torquePending.then(acquire, done)
              else this.#motionController.withTemporaryTorque(move, done)
            }
            acquire()
          },
        })
      }
      return this.#sceneRuntime.create(source)
    },
  }

  get audio(): AudioCapability {
    return this.#audioCapability
  }

  get i18n(): I18nCapability {
    return this.#i18nCapability
  }

  get input(): InputCapability {
    return this.#inputCapability
  }

  get lighting(): LightingCapability {
    return this.#lightingCapability
  }

  get conversation(): ConversationCapability {
    return this.#conversationCapability
  }

  get connectivity(): ConnectivityCapability {
    return this.#connectivityCapability
  }

  get lifecycle(): LifecycleCapability {
    return this.#lifecycleCapability
  }

  /**
   * get Buttons
   *
   * @returns Button instances
   */
  get #button() {
    return this.#inputRuntime.button
  }

  /**
   * get Touch
   *
   * @returns Touch instances
   */
  get #touch() {
    return this.#inputRuntime.touch
  }

  /**
   * get top touch panel
   *
   * @returns TouchPanel instance
   */
  get #touchPanel() {
    return this.#inputRuntime.touchPanel
  }

  /**
   * get IMU sensor
   *
   * @returns IMU instance
   */
  get #imu() {
    return this.#inputRuntime.imu
  }

  /**
   * get Pose
   *
   * @returns pose instances
   */
  get #pose() {
    return this.#motionController.pose
  }

  /**
   * get Camera
   *
   * @returns Camera instance
   */
  get camera(): StackchanContext['camera'] {
    return this.#cameraRuntime.camera
  }

  /**
   * get LED
   *
   * @returns Led instances
   */
  get #led() {
    return this.#lightingRuntime.led
  }

  /**
   * let the robot say things
   *
   * @param text - the key or speech text itself to say
   * @returns the text when speech finishes, otherwise the reason why it fails.
   */
  async #say(text: string, volume?: number): Promise<Maybe<string>> {
    return this.#audioRuntime.say(text, volume)
  }

  /**
   * Sing raw stackchan-voice koe notation when the configured speech player supports it.
   *
   * @param koe - romanized koe notation with `#` note annotations
   * @returns the koe notation when singing finishes, otherwise the reason why it fails.
   */
  async #sing(koe: string, volume?: number): Promise<Maybe<string>> {
    return this.#audioRuntime.sing(koe, volume)
  }

  async #record(durationMilliSec?: number): Promise<OwnedAudioBuffer> {
    return this.#audioRuntime.record(durationMilliSec)
  }

  /**
   * let the robot sound a tone
   * @param hz frequency of tone
   * @param duration duration (unit: millisecond)
   * @returns return when the playback of the tone is completed.
   */
  async #tone(hz: number, duration: number, volume?: number): Promise<void> {
    return this.#audioRuntime.tone(hz, duration, volume)
  }

  async #playAudio(buffer: BorrowedAudioBuffer): Promise<boolean> {
    return this.#audioRuntime.playAudio(buffer)
  }

  /**
   * Move the focus point of the robot.
   * When the robot looks somewhere, it moves its gaze or face direction
   * toward that point.
   * The function lookAt completes synchronously,
   * and the function does not know when to start or finish moving the gaze.
   *
   * @param position - the position of the point to look at
   */
  #lookAt(position: Vector3) {
    this.#motionController.lookAt(position)
  }

  /**
   * Show balloon decorator
   *
   * @param text - the text on the balloon
   */
  #showBalloon(text: string, option: ShowBalloonOptions = {}) {
    return this.#uiRuntime.showBalloon(text, option)
  }

  /**
   * Hide balloon decorator
   */
  #hideBalloon() {
    this.#uiRuntime.hideBalloon()
  }

  /**
   * Unregister the focus point.
   */
  #lookAway() {
    this.#motionController.lookAway()
  }

  /**
   * Set the pose.
   *
   * @returns void when the robot start moving
   * @experimental
   */
  async #setPose(pose: Pose, time?: number): Promise<void> {
    return waitForCompletion((callback) => this.#motionController.setPose(pose, time, callback))
  }

  /**
   * Set the actuator torque.
   *
   * @returns void when the robot completes setting the torque
   */
  async #setTorque(torque: boolean): Promise<void> {
    const apply = () => {
      if (torque) {
        if (this.#closed) throw new Error('Stack-chan context is closed')
        this.#torqueHeld = true
      }
      return waitForCompletion((done) => this.#motionController.setTorque(torque, done)).then(
        () => {
          this.#torqueHeld = torque
        },
        (cause) => {
          if (cause instanceof MotionTorqueCanceled) this.#torqueHeld = false
          throw cause
        },
      )
    }
    const pending = this.#torquePending ? this.#torquePending.then(apply, apply) : apply()
    this.#torquePending = pending
    try {
      await pending
    } finally {
      if (this.#torquePending === pending) this.#torquePending = undefined
    }
  }

  /**
   * Set the color
   * @param{key} - 'primary' or 'secondary'
   * @param{r} - red value [0-255]
   * @param{g} - green value [0-255]
   * @param{b} - blue value [0-255]
   */
  #setColor(key: FaceThemeKey, r: number, g: number, b: number): void {
    this.#uiRuntime.setColor(key, r, g, b)
    if (this.#faceForeground && this.#updateFaceHandler === undefined) this.#uiRuntime.updateFace(0)
  }

  /**
   * Set the emotion of the robot.
   * The emotion may (or may not) affect the way the robot moves
   * and its facial expressions.
   *
   * @param emotion - emotion
   */
  #setEmotion(emotion: Emotion) {
    this.#uiRuntime.setEmotion(emotion)
    if (this.#faceForeground && this.#updateFaceHandler === undefined) this.#uiRuntime.updateFace(0)
  }

  #setEyeOpen(key: FaceEyeKey, value: number) {
    this.#uiRuntime.setEyeOpen(key, value)
    if (this.#faceForeground && this.#updateFaceHandler === undefined) this.#uiRuntime.updateFace(0)
  }

  #setMouthOpen(value: number, immediate = false) {
    this.#uiRuntime.setMouthOpen(value)
    if (this.#faceForeground && (immediate || this.#updateFaceHandler === undefined)) this.#uiRuntime.updateFace(0)
  }

  get ui(): RuntimeUICapability {
    return this.#uiCapability
  }

  get #drawer() {
    return this.#uiRuntime.drawer
  }

  /**
   * Turns on an Led with the specified color and optional animation parameters.
   * @param ledName - The name identifier of the Led to control
   * @param r - Red color value (0-255)
   * @param g - Green color value (0-255)
   * @param b - Blue color value (0-255)
   * @param duration - Optional duration in milliseconds for the animation
   * @param index - Optional starting index for the Led animation
   * @param count - Optional number of LEDs to animate
   */
  #lightOn(ledName: string, r: number, g: number, b: number, duration?: number, index?: number, count?: number) {
    this.#lightingRuntime.lightOn(ledName, r, g, b, duration, index, count)
  }

  /**
   * Turns off the specified Led.
   *
   * @param ledName - The name of the Led to turn off.
   * @param index - Optional index of the Led to turn off. If not provided, all LEDs of the specified name will be turned off.
   * @param count - Optional number of Led to turn off starting from the index. If not provided, all LEDs will be turned off.
   *
   * @remarks
   * This method checks if the Led with the given name exists before attempting to turn it off.
   */
  #lightOff(ledName: string, index?: number, count?: number) {
    this.#lightingRuntime.lightOff(ledName, index, count)
  }

  /**
   * Blinks an Led with the specified color and interval.
   *
   * @param ledName - The name of the Led to blink.
   * @param r - The red component of the color (0-255).
   * @param g - The green component of the color (0-255).
   * @param b - The blue component of the color (0-255).
   * @param duration - The time in milliseconds between blinks.
   * @param index - Optional index to specify which Led to control if multiple LEDs are present.
   * @param count - Optional number of LEDs to blink. If not provided, it will affect all LEDs from the index to the end.
   */
  #lightBlink(ledName: string, r: number, g: number, b: number, duration: number, index?: number, count?: number) {
    this.#lightingRuntime.lightBlink(ledName, r, g, b, duration, index, count)
  }

  /**
   * Displays a rainbow light effect on the specified Led.
   * @param ledName - The name of the Led to apply the rainbow effect to.
   * @param index - Optional starting index for the rainbow effect.
   * @param count - Optional number of Leds to apply the rainbow effect to.
   */
  #lightRainbow(ledName: string, index?: number, count?: number) {
    this.#lightingRuntime.lightRainbow(ledName, index, count)
  }

  private createFaceCapability(): FaceCapability {
    return {
      setColor: (key, r, g, b) => this.#setColor(key, r, g, b),
      setEmotion: (emotion) => this.#setEmotion(emotion),
      setEyeOpen: (key, value) => this.#setEyeOpen(key, value),
      setMouthOpen: (value, immediate) => this.#setMouthOpen(value, immediate),
    }
  }

  private createMotionCapability(): MotionCapability {
    const context = this
    return {
      get pose() {
        return context.#pose
      },
      refreshPose() {
        if (!context.#closed) context.#motionController.updatePose()
      },
      lookAt(position) {
        if (!context.#closed) context.#lookAt(position)
      },
      lookAway() {
        context.#lookAway()
      },
      setPose(pose, time) {
        if (context.#closed) return Promise.resolve(contextClosed())
        return fromPromise(context.#setPose(pose, time), motionError)
      },
      setTorque(torque) {
        if (context.#closed && (torque || !context.#releasingOwnedResources)) return Promise.resolve(contextClosed())
        return context.#setTorqueHold(context, torque, true)
      },
      async acquireTorque(mode) {
        if (context.#closed) return contextClosed()
        const acquired = deferred<Result<MotionTorqueLease, ModOperationError>>()
        const completion = deferred<Result<void, ModOperationError>>()
        let lease: MotionTorqueLease | undefined
        let closing = false
        const release = () => lease?.close() ?? completion.promise
        context.#torqueAcquisitions.add(release)
        context.#motionController.withTemporaryTorque(
          (setPose, finish, assertCurrent) => {
            const driver = context.#motionController.driver
            const readAxis = (read: MotionDriver['readYaw']) =>
              read &&
              (async () => {
                if (closing || context.#closed) return contextClosed()
                try {
                  assertCurrent()
                  const sample = await new Promise<Maybe<number>>((resolve) => read.call(driver, resolve))
                  if (closing || context.#closed) return contextClosed()
                  assertCurrent()
                  return fromMaybe(sample, motionError)
                } catch (cause) {
                  return err(motionError(cause))
                }
              })
            lease = {
              readYaw: readAxis(driver.readYaw),
              readYawSpeed: readAxis(driver.readYawSpeed),
              readPitch: readAxis(driver.readPitch),
              prepareYawPWM:
                driver.prepareYawPWM &&
                (async () => {
                  if (closing || context.#closed) return contextClosed()
                  return fromPromise(
                    waitForCompletion((done) => {
                      assertCurrent()
                      driver.prepareYawPWM(done)
                    }),
                    motionError,
                  )
                }),
              renewYawPWM:
                mode === 'yaw-pwm' &&
                driver.renewYawPWM &&
                ((receivedAt) => {
                  if (closing || context.#closed) return
                  assertCurrent()
                  driver.renewYawPWM(receivedAt)
                }),
              writeYawPWM:
                driver.writeYawPWM &&
                (async (velocity) => {
                  if (closing || context.#closed) return contextClosed()
                  return fromPromise(
                    waitForCompletion((done) => {
                      assertCurrent()
                      driver.writeYawPWM(velocity, done)
                    }),
                    motionError,
                  )
                }),
              setPitch:
                driver.applyPitch &&
                (async (pitch, time) => {
                  if (closing || context.#closed) return contextClosed()
                  return fromPromise(
                    waitForCompletion((done) => {
                      assertCurrent()
                      driver.applyPitch(pitch, time, done)
                    }),
                    motionError,
                  )
                }),
              async readRotation() {
                if (closing || context.#closed) return contextClosed()
                try {
                  assertCurrent()
                  const sample = await new Promise<Maybe<Pose['rotation']>>((resolve) =>
                    context.#motionController.driver.getRotation(resolve),
                  )
                  if (closing || context.#closed) return contextClosed()
                  assertCurrent()
                  const result = fromMaybe(sample, motionError)
                  return result.ok ? ok({ ...result.value }) : result
                } catch (cause) {
                  return err(motionError(cause))
                }
              },
              async setPose(pose, time) {
                if (closing || context.#closed) return contextClosed()
                return fromPromise(
                  waitForCompletion((done) => setPose(pose, time, done)),
                  motionError,
                )
              },
              close() {
                if (!closing) {
                  closing = true
                  finish()
                }
                return completion.promise
              },
              async [Symbol.asyncDispose]() {
                const result = await this.close()
                if (result.ok === false) throw new Error(result.error.message)
              },
            }
            acquired.resolve(ok(lease))
          },
          (cause) => {
            if (!context.#closed) context.#torqueAcquisitions.delete(release)
            const result =
              cause == null || (context.#closed && cause instanceof MotionTorqueCanceled)
                ? ok(undefined)
                : err(motionError(cause))
            completion.resolve(result)
            if (!lease) acquired.resolve(result.ok ? contextClosed() : result)
          },
          mode === 'yaw-pwm',
        )
        const result = await acquired.promise
        if (context.#closed) {
          if (result.ok) await result.value.close()
          return contextClosed()
        }
        return result
      },
      withTemporaryTorque(move) {
        if (context.#closed) return Promise.resolve(contextClosed())
        return new Promise((resolve) => {
          context.#motionController.withTemporaryTorque(
            (setPose, finish) => {
              const fail = (cause: unknown) => finish(cause ?? new Error('Temporary motion callback failed'))
              try {
                void move(
                  (pose, time) =>
                    new Promise((applied) => {
                      try {
                        setPose(pose, time, (cause) => applied(cause == null ? ok(undefined) : err(motionError(cause))))
                      } catch (cause) {
                        applied(err(motionError(cause)))
                      }
                    }),
                )
                  .then((result) => {
                    if (result?.ok === true && 'value' in result) {
                      finish()
                    } else if (result?.ok === false && typeof result.error?.message === 'string') {
                      finish(new Error(result.error.message))
                    } else {
                      fail(new Error('Temporary motion callback must return a Result'))
                    }
                  })
                  .catch(fail)
              } catch (cause) {
                fail(cause)
              }
            },
            (cause) => resolve(cause == null ? ok(undefined) : err(motionError(cause))),
          )
        })
      },
    }
  }

  private createAudioCapability(createRuntime: RuntimeContextConstructorParam['createVoiceRuntime']): AudioCapability {
    const context = this
    let endpoints: ReturnType<typeof createRuntime>
    const getEndpoints = () =>
      (endpoints ??= createRuntime((kind, interruptible) => this.#audioRuntime.acquireExclusive(kind, interruptible)))
    return {
      createCancelScope: createVoiceScope,
      pcm: { createSink: createPcmSink, createSource: createPcmSource },
      get volume() {
        return context.#audioRuntime.volume
      },
      set volume(volume: number) {
        context.#audioRuntime.volume = volume
      },
      get microphone() {
        return context.#audioRuntime.hasMicrophone ? getEndpoints().microphone : undefined
      },
      get speaker() {
        return getEndpoints().speaker
      },
      setSpeechPlayback(playback) {
        if (context.#closed) return contextClosed()
        try {
          return ok(context.#audioRuntime.setSpeechPlayback(playback))
        } catch (cause) {
          return err(audioError(cause))
        }
      },
      async say(text, volume) {
        if (context.#closed) return contextClosed()
        return speechResult(context.#say(text, volume))
      },
      async sing(koe, volume) {
        if (context.#closed) return contextClosed()
        return speechResult(context.#sing(koe, volume))
      },
      record(durationMilliSec) {
        if (context.#closed) return Promise.resolve(contextClosed())
        return fromPromise(context.#record(durationMilliSec), audioError)
      },
      tone(hz, duration, volume) {
        if (context.#closed) return Promise.resolve(contextClosed())
        return fromPromise(context.#tone(hz, duration, volume), audioError)
      },
      async playAudio(buffer) {
        if (context.#closed) return contextClosed()
        const played = await fromPromise(context.#playAudio(buffer), audioError)
        if (played.ok === false) return played
        return played.value ? ok(undefined) : err(audioError('audio was not played'))
      },
      get media() {
        return context.#audioRuntime.media
      },
      get webRadio() {
        return context.#audioRuntime.webRadio
      },
    }
  }

  private createInputCapability(): InputCapability {
    const context = this
    return {
      get button() {
        return context.#button
      },
      get touch() {
        return context.#touch
      },
      get touchPanel() {
        return context.#touchPanel
      },
      get imu() {
        return context.#imu
      },
    }
  }

  createScopedContext(): StackchanContext {
    if (this.#closed) throw new Error('Stack-chan context is closed')
    return createScopedContext(this, this.#children, this.#setTorqueHold)
  }

  private createLifecycleCapability(): LifecycleCapability {
    let motionClosed: Promise<void>
    let audioCallsClosed: Promise<Result<void, ModOperationError>[]>
    const { lifecycle } = createContextLifecycle(() => closeContextChildren(this.#children))
    lifecycle.signal.addEventListener('abort', () => {
      this.#closed = true
      audioCallsClosed = Promise.all(
        [...this.#audioCallListeners].map((listener) =>
          listener
            .close()
            .catch(() => err<ModOperationError>({ code: 'lifecycle-failed', message: 'Audio call shutdown failed' })),
        ),
      )
      this.#motionController.cancelTorqueRestore()
      this.#cameraRuntime.cancelPendingStart()
      motionClosed = waitForCompletion((done) => this.#motionController.close(done))
      void motionClosed.catch(() => {})
    })
    lifecycle.onClose(() => this.#close(motionClosed, audioCallsClosed))
    return lifecycle
  }

  private createLightingCapability(): LightingCapability {
    const context = this
    return {
      get led() {
        return context.#led
      },
      lightOn(ledName, r, g, b, duration, index, count) {
        context.#lightOn(ledName, r, g, b, duration, index, count)
      },
      lightOff(ledName, index, count) {
        context.#lightOff(ledName, index, count)
      },
      lightBlink(ledName, r, g, b, duration, index, count) {
        context.#lightBlink(ledName, r, g, b, duration, index, count)
      },
      lightRainbow(ledName, index, count) {
        context.#lightRainbow(ledName, index, count)
      },
    }
  }

  private createConversationCapability(remoteSession?: RemoteConversationSession): ConversationCapability {
    const voice = () => Modules.importNow('stackchan/voice', true) as typeof import('stackchan/voice')
    const start = async <Provider>(
      options: ConversationCreateOptions<Provider>,
      resolve: (provider: Provider, microphone: Microphone, speaker: Speaker) => Conversation | undefined,
      signal?: LifecycleCapability['signal'],
    ) => {
      if (this.#closed) return contextClosed()
      const prepared = attempt(() => {
        const { microphone, speaker } = this.audio
        if (!microphone || microphone.runtime !== speaker.runtime) return undefined
        const { provider, ...session } = options
        const conversation = resolve(provider, microphone, speaker)
        return conversation && { ...session, microphone, speaker, conversation }
      }, 'conversation-failed')
      if (prepared.ok === false) return prepared
      if (!prepared.value) {
        return err<ModOperationError>({ code: 'unsupported', message: 'Conversation is not supported by this host' })
      }
      if (this.#closed) return contextClosed()
      const module = attempt(
        () => Modules.importNow('mod-conversation', true) as { openModConversation: typeof openModConversation },
        'conversation-failed',
      )
      if (module.ok === false) return module
      const opened = await module.value.openModConversation(
        prepared.value,
        this.#conversationClosers,
        () => this.#closed || signal?.aborted === true,
        signal,
        this.#pendingConversationClosers,
      )
      if (this.#closed || signal?.aborted) {
        if (opened.ok) await opened.value.close({ mode: 'abort' }).catch(() => {})
        return contextClosed()
      }
      return opened
    }
    const create = <Provider>(
      options: ConversationCreateOptions<Provider>,
      resolve: (provider: Provider, microphone: Microphone, speaker: Speaker) => Conversation | undefined,
      snapshotLiveFields: boolean,
      defaultMediaBudget?: ConversationCreateOptions<Provider>['mediaBudget'],
    ) => {
      if (this.#closed) return contextClosed()
      return attempt(() => {
        if (options === null || typeof options !== 'object') {
          throw new TypeError('Conversation options must be an object')
        }
        const { provider, mediaBudget, microphoneMuted, history, onEvent, shutdownTimeoutMs } = options
        if (mediaBudget != null && typeof mediaBudget !== 'object') {
          throw new TypeError('Conversation media budget must be an object')
        }
        const configuration = {
          microphoneMuted,
          shutdownTimeoutMs,
          history: history === undefined ? undefined : snapshotHistory(history),
          onEvent: onEvent?.bind(options),
          provider: snapshotConversationProvider(provider, snapshotLiveFields),
          mediaBudget:
            mediaBudget == null
              ? defaultMediaBudget
              : { maxBufferedMs: mediaBudget.maxBufferedMs, maxBufferedBytes: mediaBudget.maxBufferedBytes },
        }
        return { start: (signal?: LifecycleCapability['signal']) => start(configuration, resolve, signal) }
      }, 'conversation-failed')
    }
    const capability: ConversationCapability = {
      PushToTalk: {
        create: () =>
          this.#closed ? contextClosed() : attempt(() => voice().PushToTalk.create(), 'conversation-failed'),
      },
      CascadedConversation: {
        create: (options) => create(options, (provider) => voice().CascadedConversation.create(provider), false),
      },
      LiveConversation: {
        create: (options) =>
          create(
            options,
            (provider, microphone, speaker) => voice().getLiveConversation(microphone, speaker)?.create(provider),
            true,
            { maxBufferedBytes: 128 * 1024, maxBufferedMs: 1000 },
          ),
      },
      ...(remoteSession
        ? {
            remoteSession: {
              get state() {
                return remoteSession.state
              },
              get lastError() {
                return remoteSession.lastError
              },
              get transportState() {
                return remoteSession.transportState
              },
              get activationState() {
                return remoteSession.activationState
              },
              subscribe: (listener) => remoteSession.subscribe(listener),
              subscribeTransport: (listener) => remoteSession.subscribeTransport(listener),
              activate: () => attempt(() => remoteSession.activate(), 'conversation-failed'),
              deactivate: () => attempt(() => remoteSession.deactivate(), 'conversation-failed'),
              requestStart: () => attempt(() => remoteSession.requestStart(), 'conversation-failed'),
              requestStop: () => attempt(() => remoteSession.requestStop(), 'conversation-failed'),
            },
          }
        : {}),
    }
    const performance = this.#realtimePerformance
    if (performance) {
      capability.openRealtimePerformance = () => {
        if (this.#closed) throw new Error('Stack-chan context is closed')
        return performance.open()
      }
    }
    return capability
  }

  private createConnectivityCapability(connectivity: HostConnectivity): ConnectivityCapability {
    const localPeer = connectivity.localPeer
    const context = this
    let audioCall: AudioCallCapability | undefined
    const openAudioCall = () => {
      const { createAudioCall } = Modules.importNow('realtimeConversation/audioCall', true) as {
        createAudioCall(options: {
          microphone: AudioCapability['microphone']
          speaker: AudioCapability['speaker']
          motion: MotionCapability
          openPerformance: ConversationCapability['openRealtimePerformance']
          openCamera?: RuntimeCameraCapability['openScoped']
        }): AudioCallCapability
      }
      const camera = this.#cameraRuntime.camera
      return createAudioCall({
        microphone: this.#audioCapability.microphone,
        speaker: this.#audioCapability.speaker,
        motion: this.#motionCapability,
        openPerformance: this.#conversationCapability.openRealtimePerformance,
        openCamera: camera ? (options, signal) => camera.openScoped(options, signal, true) : undefined,
      })
    }
    return {
      ...connectivity,
      ...(Modules.has('realtimeConversation/audioCall') && {
        audioCall: {
          listen(options: Parameters<AudioCallCapability['listen']>[0]) {
            if (context.#closed) return contextClosed()
            audioCall ??= openAudioCall()
            const opened = audioCall.listen(options)
            if (!opened.ok) return opened
            const listener = opened.value
            const close = listener.close.bind(listener)
            listener.close = async () => {
              const result = await close()
              if (result.ok) context.#audioCallListeners.delete(listener)
              return result
            }
            context.#audioCallListeners.add(listener)
            return opened
          },
        },
      }),
      HttpServer: {
        create(configuration) {
          if (context.#closed) return contextClosed()
          if (!Modules.has('http-server-service'))
            return err({ code: 'unsupported', message: 'HTTP server is not supported' })
          return attempt(() => {
            const { routes, port, maxRequestBodyBytes, onNotFound } = configuration
            if (port !== undefined && (!Number.isInteger(port) || port < 0 || port > 65535)) {
              throw new RangeError('port must be an integer from 0 to 65535')
            }
            if (
              maxRequestBodyBytes !== undefined &&
              (!Number.isSafeInteger(maxRequestBodyBytes) || maxRequestBodyBytes < 0)
            ) {
              throw new RangeError('maxRequestBodyBytes must be a non-negative safe integer')
            }
            if (onNotFound !== undefined && typeof onNotFound !== 'function') {
              throw new TypeError('onNotFound must be a function')
            }
            const methods = { GET: 'get', POST: 'post', PUT: 'put', PATCH: 'patch', DELETE: 'delete' } as const
            const seen = new Set<string>()
            const registered = routes.map(({ method, path, handle }) => {
              if (typeof method !== 'string' || typeof path !== 'string' || !Object.hasOwn(methods, method)) {
                throw new TypeError('Invalid HTTP route method or path')
              }
              const key = `${method} ${path}`
              if (!path.startsWith('/') || typeof handle !== 'function' || seen.has(key))
                throw new TypeError(`Invalid or duplicate HTTP route: ${key}`)
              seen.add(key)
              return { serverMethod: methods[method], path, handle }
            })
            return {
              start() {
                if (context.#closed) return contextClosed()
                return attempt(() => {
                  const { HttpServerService: Server } = Modules.importNow('http-server-service', true) as {
                    HttpServerService: typeof HttpServerService
                  }
                  if (context.#closed) throw new Error('Stack-chan context is closed')
                  const server = new Server({ port, maxRequestBodyBytes, onNotFound })
                  const release = () => {
                    if (!context.#httpListeners.has(release)) return
                    server.close()
                    context.#httpListeners.delete(release)
                  }
                  context.#httpListeners.add(release)
                  try {
                    for (const { serverMethod, path, handle } of registered) server[serverMethod](path, handle)
                    return {
                      port: server.port,
                      close: () => attempt(release, 'lifecycle-failed'),
                      [Symbol.dispose]() {
                        const closed = this.close()
                        if (closed.ok === false)
                          throw Object.assign(new Error(closed.error.message), { code: closed.error.code })
                      },
                    }
                  } catch (cause) {
                    release()
                    throw cause
                  }
                }, 'http-listen-failed')
              },
            }
          }, 'http-invalid-options')
        },
      },
      localPeer: localPeer && {
        get id() {
          return localPeer.id
        },
        async open(options) {
          if (context.#closed) return contextClosed()
          try {
            const session = await localPeer.open(options)
            if (context.#closed) {
              session.close()
              return contextClosed()
            }
            const trackedSession: LocalPeerSession = {
              discover: (discoverOptions) => session.discover(discoverOptions),
              send: (peerId, type, payload) => session.send(peerId, type, payload),
              broadcast: (type, payload) => session.broadcast(type, payload),
              subscribe: (type, handler) => session.subscribe(type, handler),
              close() {
                if (!context.#localPeerSessions.delete(trackedSession)) return
                session.close()
              },
              [Symbol.dispose]() {
                this.close()
              },
            }
            context.#localPeerSessions.add(trackedSession)
            return ok(trackedSession)
          } catch (cause) {
            if (context.#closed) return contextClosed()
            return err<ModOperationError>({
              code:
                cause instanceof LocalPeerError && cause.code === 'not-supported'
                  ? 'unsupported'
                  : 'connectivity-failed',
              message: errorMessage(cause, 'Local peer open failed'),
            })
          }
        },
      },
    }
  }

  private createUICapability(): RuntimeUICapability {
    const context = this
    return {
      get controller() {
        return context.#uiRuntime.ui
      },
      get miniApps() {
        return context.#uiRuntime.ui.miniApps
      },
      addEffect(effect, key) {
        context.#uiRuntime.ui.addEffect(effect, key)
      },
      removeEffect(effect) {
        context.#uiRuntime.ui.removeEffect(effect)
      },
      get application() {
        return context.#uiRuntime.ui.application
      },
      setFace(face) {
        context.#uiRuntime.ui.setFace(face)
      },
      setHandAnimation(animation) {
        context.#uiRuntime.ui.setHandAnimation(animation)
      },
      get faceMotionEnabled() {
        return context.#uiRuntime.faceMotionEnabled
      },
      setFaceMotionEnabled(enabled) {
        context.#uiRuntime.setFaceMotionEnabled(enabled)
      },
      pauseFaceMotion() {
        return context.#uiRuntime.pauseFaceMotion()
      },
      setConnectionIndicator(visible) {
        context.#uiRuntime.setConnectionIndicator(visible)
      },
      setMain(content, options) {
        return context.#uiRuntime.ui.setMain(content, options)
      },
      showFace() {
        context.#uiRuntime.ui.showFace()
      },
      openDrawer() {
        context.#uiRuntime.ui.openDrawer()
      },
      closeDrawer() {
        context.#uiRuntime.ui.closeDrawer()
      },
      toggleDrawer() {
        context.#uiRuntime.ui.toggleDrawer()
      },
      get drawer() {
        return context.#drawer
      },
      showBalloon(text, option) {
        return context.#showBalloon(text, option)
      },
      showBalloonLines(lines, option) {
        return context.#uiRuntime.showBalloonLines(lines, option)
      },
      hideBalloon() {
        context.#hideBalloon()
      },
    }
  }

  /**
   * Update the robot face.
   * Process the robot's emotion, pose, gaze point and so on
   * to modify the face state and pass it to RobotUI#update.
   */
  #syncFaceUpdateTimer(): void {
    if (this.#closed || !this.#faceForeground || !this.#uiRuntime.faceMotionAllowed) {
      if (this.#updateFaceHandler !== undefined) {
        Timer.clear(this.#updateFaceHandler)
        this.#updateFaceHandler = undefined
      }
      return
    }
    if (this.#updateFaceHandler === undefined) {
      this.#updateFaceHandler = Timer.repeat(this.#updateFace, INTERVAL_FACE)
    }
  }

  #onScreenForegroundChanged(isFaceForeground: boolean): void {
    if (this.#faceForeground === isFaceForeground) return
    this.#faceForeground = isFaceForeground
    this.#syncFaceUpdateTimer()
    if (isFaceForeground && !this.#closed) {
      this.#uiRuntime.updateFace(0, true)
    }
  }

  #updateFace = () => {
    this.#uiRuntime.updateFace(INTERVAL_FACE)
    // Old poses have no value to the renderer. Do not catch up missed frames.
    if (this.#updateFaceHandler !== undefined) Timer.schedule(this.#updateFaceHandler, INTERVAL_FACE, INTERVAL_FACE)
  }

  async #close(
    motionClosed: Promise<void>,
    audioCallsClosed: Promise<Result<void, ModOperationError>[]>,
  ): Promise<void> {
    this.#unsubscribeScreenChange?.()
    this.#unsubscribeScreenChange = undefined
    if (this.#updateFaceHandler) {
      Timer.clear(this.#updateFaceHandler)
      this.#updateFaceHandler = undefined
    }
    let closeError: unknown
    let hasCloseError = false
    const rememberCloseError = (error: unknown) => {
      if (hasCloseError) return
      closeError = error
      hasCloseError = true
    }
    const pendingConversations = Promise.all(
      Array.from(this.#pendingConversationClosers, async (close) => {
        try {
          await close()
        } catch (error) {
          rememberCloseError(error)
        }
      }),
    )
    try {
      ;(this.#uiRuntime.ui as HostControllerUI).exitMiniApp?.()
      this.#uiRuntime.ui.showFace()
    } catch (error) {
      rememberCloseError(error)
    }
    try {
      const result = await this.#sceneRuntime?.close()
      if (result?.ok === false) {
        const error = result.error
        rememberCloseError(error.code === 'output-failed' ? error.cause : new Error(error.code))
      }
    } catch (error) {
      rememberCloseError(error)
    }
    for (const release of this.#torqueAcquisitions) {
      const result = await release()
      if (result.ok === false) rememberCloseError(new Error(result.error.message))
    }
    this.#torqueAcquisitions.clear()
    try {
      await motionClosed
    } catch (error) {
      rememberCloseError(error)
    }
    this.#releasingOwnedResources = true
    try {
      await this.#ownedResources.close()
    } catch (error) {
      rememberCloseError(error)
    } finally {
      this.#releasingOwnedResources = false
    }
    await pendingConversations
    for (const result of await audioCallsClosed) {
      if (result.ok === false) rememberCloseError(new Error(result.error.message))
    }
    this.#audioCallListeners.clear()
    await this.#torquePending?.catch(() => {})
    if (this.#torqueHeld) {
      try {
        await waitForCompletion((done) => this.#motionController.releaseExplicitTorque(done))
      } catch (error) {
        rememberCloseError(error)
      }
    }
    try {
      this.#realtimePerformance?.close()
    } catch (error) {
      rememberCloseError(error)
    }
    for (const session of this.#localPeerSessions) {
      try {
        session.close()
      } catch (error) {
        rememberCloseError(error)
      }
    }
    this.#localPeerSessions.clear()
    for (const close of this.#httpListeners) {
      try {
        close()
      } catch (error) {
        rememberCloseError(error)
      }
    }
    for (const close of this.#conversationClosers) {
      try {
        await close()
      } catch (error) {
        rememberCloseError(error)
      }
    }
    try {
      await this.#cameraRuntime.close()
    } catch (error) {
      rememberCloseError(error)
    } finally {
      for (const closeRuntime of [
        () => this.#inputRuntime.close(),
        () => this.#audioRuntime.close(),
        () => this.#lightingRuntime.close(),
      ]) {
        try {
          await closeRuntime()
        } catch (error) {
          rememberCloseError(error)
        }
      }
    }
    if (hasCloseError) throw closeError
    // connectivity is owned by boot-services, not this context, so it stays open.
  }
}
