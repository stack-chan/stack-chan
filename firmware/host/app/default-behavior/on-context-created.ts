import type { StackchanAppBehavior, StackchanAppBehaviorOption } from 'app-behavior'
import {
  type CameraPreviewFeatureError,
  type CameraPreviewImageType,
  createCameraPreviewFeature,
} from 'app-default-behavior/features/camera-preview-feature'
import { createEmotionControlFeature, type EmotionControlError } from 'app-default-behavior/features/emotion-control'
import { createHandGestureFeature, type HandGestureError } from 'app-default-behavior/features/hand-gesture'
import { DogFace, ImageFace, SimpleFace } from 'behaviors/face'
import type { CameraFrame } from 'camera'
import { type CameraPreviewFrame, createCameraPreviewDialog, prepareCameraPreviewFrame } from 'camera-preview'
import type { StackchanContext } from 'capabilities'
import { Emoticon } from 'effects/emoticon'
import { createJitomeFace, isJitomeFaceSupported } from 'jitome-face'
import { localize } from 'localization'
import config from 'mc/config'
import { composeFeatures, defineMod, type ModFeature } from 'mod-kit'
import Modules from 'modules'
import { DealWithItFace } from 'parts/image/deal-with-it-face'
import type { Container as PiuContainer, Content as PiuContent } from 'piu/MC'
import type { Result } from 'stackchan-result'
import { ok } from 'stackchan-result'
import { randomBetween, wait } from 'stackchan-util'
import Timer from 'timer'

async function expectOperation<T>(
  operation: Result<T, { message: string }> | Promise<Result<T, { message: string }>>,
): Promise<T> {
  const result = await operation
  if (result.ok === false) throw new Error(result.error.message)
  return result.value
}

const FORWARD = {
  y: 0,
  p: 0,
  r: 0,
}
const LEFT = {
  ...FORWARD,
  y: Math.PI / 6,
}
const RIGHT = {
  ...FORWARD,
  y: -Math.PI / 6,
}
const DOWN = {
  ...FORWARD,
  p: Math.PI / 32,
}
const UP = {
  ...FORWARD,
  p: -Math.PI / 6,
}
const RECORD_PLAYBACK_DURATION_MS = 2000
const CAMERA_PREVIEW_CAPTURE_IMAGE_TYPE: CameraPreviewImageType =
  (config as { format?: string }).format === 'RGB565BE' ? 'rgb565be' : 'rgb565le'
const SPEECH_SYNTHESIS_TEXT = 'こんにちわ。すたっくちゃんです。'

type FaceMode = 'simple' | 'dog' | 'image' | 'jitome' | 'deal-with-it' | 'guruguru'

type DefaultBehaviorFeatureError =
  | EmotionControlError
  | HandGestureError
  | CameraPreviewFeatureError
  | { readonly feature: string; readonly reason: string }

type DefaultBehaviorDeps = Readonly<{
  robot: StackchanContext
  options: StackchanAppBehaviorOption
  lookAroundButton: boolean
  hideBalloonLater: (delay?: number) => void
}>

function errorMessage(error: unknown): string {
  if (error && typeof error === 'object' && 'message' in error) {
    return String((error as { message: unknown }).message)
  }
  return String(error)
}

const faceModeFeature: ModFeature<DefaultBehaviorDeps, DefaultBehaviorFeatureError> = ({ robot, options }) => {
  const faceModes: FaceMode[] = isJitomeFaceSupported()
    ? ['simple', 'dog', 'image', 'jitome', 'deal-with-it']
    : ['simple', 'dog', 'image', 'deal-with-it']
  if (Modules.has('guruguru-face')) faceModes.push('guruguru')
  const configuredFace = options.config.ui.type
  let faceMode: FaceMode = faceModes.includes(configuredFace as FaceMode) ? (configuredFace as FaceMode) : 'simple'

  const syncFaceMode = (
    app = robot.ui.application as { distribute?: (event: string, payload: unknown) => void } | undefined,
  ) => {
    app?.distribute?.('onFaceMode', faceMode)
  }
  const createCurrentFace = () => {
    if (faceMode === 'guruguru') {
      const { createGuruguruFace } = Modules.importNow('guruguru-face', true) as { createGuruguruFace(): PiuContainer }
      return createGuruguruFace()
    }
    if (faceMode === 'deal-with-it') return new DealWithItFace({})
    if (faceMode === 'dog') return new DogFace({})
    if (faceMode === 'image') return new ImageFace({})
    if (faceMode === 'jitome') return createJitomeFace().content
    return new SimpleFace({})
  }

  robot.ui.drawer.addDrawerButton({
    key: 'toggleFace',
    label: localize('drawer.face'),
    kind: 'choice',
    value: faceMode,
    options: faceModes.map((value) => ({ value, label: localize(`drawer.face.${value}`) })),
    callback: (value) => {
      if (!faceModes.includes(value as FaceMode)) return
      faceMode = value as FaceMode
      robot.ui.setFace(createCurrentFace())
      const app = robot.ui.application as { distribute?: (event: string, payload: unknown) => void } | undefined
      syncFaceMode(app)
    },
  })
  syncFaceMode()

  return ok(undefined)
}

const emotionControlFeature = createEmotionControlFeature<DefaultBehaviorDeps, PiuContent>(({ robot }) => ({
  setEmotion: (emotion) => robot.face.setEmotion(emotion),
  addEffect: (effect) => robot.ui.addEffect(effect),
  removeEffect: (effect) => robot.ui.removeEffect(effect),
  createEmoticon: (key) => new Emoticon({ key, name: 'emotion' }),
  addDrawerButton: (button) => {
    robot.ui.drawer.addDrawerButton({
      key: button.key,
      label: button.label,
      kind: button.kind,
      value: button.value,
      options: button.options,
      callback: (value) => button.callback(value),
    })
  },
  getBodyPose: () => robot.motion.pose.body,
  setPose: (pose, durationSec) => expectOperation(robot.motion.setPose(pose, durationSec)),
  async setTorque(torque) {
    const result = await robot.motion.setTorque(torque)
    if (!torque && result.ok === false && result.error.code === 'context-closed') return
    await expectOperation(result)
  },
  localize,
  imu: robot.input.imu,
  touchPanel: robot.input.touchPanel,
}))

const balloonAndSpeakFeature: ModFeature<DefaultBehaviorDeps, DefaultBehaviorFeatureError> = ({ robot }) => {
  let speechVisible = false
  robot.ui.drawer.addDrawerButton({
    key: 'toggleSpeech',
    label: localize('drawer.balloon'),
    kind: 'toggle',
    initialState: speechVisible,
    callback: () => {
      speechVisible = !speechVisible
      if (speechVisible) {
        robot.ui.showBalloon('Hello from Stack-chan')
      } else {
        robot.ui.hideBalloon()
      }
      robot.ui.drawer.setDrawerButtonState('toggleSpeech', speechVisible)
    },
  })
  robot.ui.drawer.addDrawerButton({
    key: 'speakStackchan',
    label: 'Speak',
    callback: async () => {
      robot.ui.closeDrawer()
      try {
        const result = await robot.audio.say(SPEECH_SYNTHESIS_TEXT)
        if (result.ok === false) trace(`[SpeechSynthesis] ${result.error.message}\n`)
      } catch (error) {
        trace(`[SpeechSynthesis] error ${errorMessage(error)}\n`)
      }
    },
  })

  return ok(undefined)
}

const handGestureFeature = createHandGestureFeature<DefaultBehaviorDeps>(({ robot }) => ({
  setHandAnimation: (animation) => robot.ui.setHandAnimation(animation),
  closeDrawer: () => robot.ui.closeDrawer(),
  addDrawerButton: (button) => {
    robot.ui.drawer.addDrawerButton({
      key: button.key,
      label: button.label,
      kind: button.kind,
      value: button.value,
      options: button.options,
      callback: (value) => button.callback(value),
    })
  },
}))

const cameraPreviewFeature = createCameraPreviewFeature<
  DefaultBehaviorDeps,
  CameraFrame,
  CameraPreviewFrame,
  PiuContainer
>(({ robot, hideBalloonLater }) => ({
  camera: robot.camera,
  captureImageType: CAMERA_PREVIEW_CAPTURE_IMAGE_TYPE,
  prepareFrame: prepareCameraPreviewFrame,
  createDialog: (preview, options) => createCameraPreviewDialog(preview, options),
  setMain: (content, options) => robot.ui.setMain(content, options),
  closeDrawer: () => robot.ui.closeDrawer(),
  showBalloon: (text) => robot.ui.showBalloon(text),
  hideBalloon: () => robot.ui.hideBalloon(),
  hideBalloonLater,
  localize,
  addDrawerButton: (button) => {
    robot.ui.drawer.addDrawerButton({
      key: button.key,
      label: button.label,
      icon: button.icon,
      callback: () => button.callback(),
    })
  },
}))

const motionAudioAndThemeFeature: ModFeature<DefaultBehaviorDeps, DefaultBehaviorFeatureError> = (
  { robot, hideBalloonLater, lookAroundButton },
  scope,
) => {
  const poseForRotation = (rotation: typeof robot.motion.pose.body.rotation) => ({
    position: { ...robot.motion.pose.body.position },
    rotation,
  })

  /**
   * Look around (Drawer toggle)
   */
  let isFollowing = false
  const toggleLookAround = async () => {
    const nextFollowing = !isFollowing
    try {
      await expectOperation(robot.motion.setTorque(nextFollowing))
      isFollowing = nextFollowing
      robot.ui.drawer.setDrawerButtonState('toggleLookAround', isFollowing)
      const text = isFollowing ? 'looking' : 'look away'
      robot.ui.showBalloon(text)
      await wait(1000)
      robot.ui.hideBalloon()
    } catch (error) {
      trace(`[Look] toggle error ${errorMessage(error)}\n`)
      robot.ui.drawer.setDrawerButtonState('toggleLookAround', isFollowing)
    }
  }
  const targetLoop = () => {
    if (!isFollowing) {
      robot.motion.lookAway()
      return
    }
    const x = randomBetween(0.4, 1.0)
    const y = randomBetween(-0.4, 0.4)
    const z = randomBetween(-0.02, 0.2)
    trace(`looking at: [${x}, ${y}, ${z}]\n`)
    robot.motion.lookAt([x, y, z])
  }
  const lookAroundTimer = Timer.repeat(targetLoop, 5000)
  scope.own(() => {
    Timer.clear(lookAroundTimer)
  })
  robot.ui.drawer.addDrawerButton({
    key: 'toggleLookAround',
    label: localize('drawer.lookAround'),
    kind: 'toggle',
    initialState: isFollowing,
    callback: toggleLookAround,
  })

  /**
   * Servo test (Drawer action)
   */
  let isMoving = false
  const runServoTest = async () => {
    if (isMoving) return
    isMoving = true
    let failed = false
    const rotations = [LEFT, RIGHT, DOWN, UP, FORWARD]
    try {
      isFollowing = false
      robot.motion.lookAway()
      robot.ui.drawer.setDrawerButtonState('toggleLookAround', false)
      robot.ui.showBalloon('moving...')
      await expectOperation(robot.motion.setTorque(true))
      for (const rotation of rotations) {
        await expectOperation(robot.motion.setPose(poseForRotation(rotation)))
        await wait(1000)
      }
    } catch (error) {
      failed = true
      trace(`[ServoTest] motion error ${errorMessage(error)}\n`)
      robot.ui.showBalloon('servo error')
    } finally {
      try {
        await expectOperation(robot.motion.setTorque(false))
      } catch (error) {
        failed = true
        trace(`[ServoTest] torque release error ${errorMessage(error)}\n`)
        robot.ui.showBalloon('servo error')
      }
      isMoving = false
      if (failed) {
        hideBalloonLater(1200)
      } else {
        robot.ui.hideBalloon()
      }
    }
  }
  const startServoTest = () =>
    runServoTest().catch((error) => {
      isMoving = false
      trace(`[ServoTest] unexpected error ${errorMessage(error)}\n`)
    })
  robot.ui.drawer.addDrawerButton({
    key: 'servoTest',
    label: localize('drawer.servo'),
    icon: 'play',
    callback: startServoTest,
  })

  if (Object.keys(robot.lighting.led).length) {
    const ledName = Object.keys(robot.lighting.led)[0] as string
    let isLighting = false
    const toggleLED = () => {
      isLighting = !isLighting
      if (isLighting) {
        robot.lighting.lightRainbow(ledName)
      } else {
        robot.lighting.lightOff(ledName)
      }
      robot.ui.drawer.setDrawerButtonState('toggleLED', isLighting)
    }
    robot.ui.drawer.addDrawerButton({
      key: 'toggleLED',
      label: 'LED',
      kind: 'toggle',
      initialState: isLighting,
      callback: toggleLED,
    })
  }

  /**
   * Audio tests (Drawer actions)
   */
  let isAudioTesting = false
  let audioClosed = false
  const runPlayTone = async () => {
    if (audioClosed || isAudioTesting) return
    isAudioTesting = true
    robot.ui.showBalloon('playing tone...')
    try {
      trace('[AudioTest] playTone start\n')
      await expectOperation(robot.audio.tone(880, 400, 0.35))
      trace('[AudioTest] playTone complete\n')
      if (!audioClosed) robot.ui.showBalloon('tone complete')
    } catch (error) {
      trace(`[AudioTest] playTone error ${errorMessage(error)}\n`)
      if (!audioClosed) robot.ui.showBalloon('tone error')
    } finally {
      isAudioTesting = false
      if (!audioClosed) hideBalloonLater()
    }
  }
  const runRecordPlayback = async () => {
    if (audioClosed || isAudioTesting) return
    isAudioTesting = true
    robot.ui.showBalloon('recording...')
    try {
      trace(`[AudioTest] record start duration=${RECORD_PLAYBACK_DURATION_MS}\n`)
      const buffer = await expectOperation(robot.audio.record(RECORD_PLAYBACK_DURATION_MS))
      if (audioClosed) return
      trace(`[AudioTest] record complete bytes=${buffer.byteLength}\n`)
      if (buffer.byteLength === 0) {
        robot.ui.showBalloon('record failed')
        return
      }

      trace('[AudioTest] playback start\n')
      robot.ui.showBalloon('playing...')
      const played = (await robot.audio.playAudio(buffer)).ok
      trace(`[AudioTest] playback complete played=${played}\n`)
      if (!audioClosed) robot.ui.showBalloon(played ? 'playback complete' : `recorded ${buffer.byteLength} bytes`)
    } catch (error) {
      trace(`[AudioTest] record playback error ${errorMessage(error)}\n`)
      if (!audioClosed) robot.ui.showBalloon('audio error')
    } finally {
      isAudioTesting = false
      if (!audioClosed) hideBalloonLater(1200)
    }
  }
  robot.ui.drawer.addDrawerButton({
    key: 'playTone',
    label: localize('drawer.playSound'),
    icon: 'play',
    callback: runPlayTone,
  })
  robot.ui.drawer.addDrawerButton({
    key: 'recordPlayback',
    label: localize('drawer.recordAndPlay'),
    icon: 'microphone',
    callback: runRecordPlayback,
  })

  /**
   * Change color (Drawer action)
   */
  let colorMode: 'dark' | 'light' = 'light'
  const colorOptions = [
    { value: 'light', label: localize('drawer.color.light'), color: '#ffffff' },
    { value: 'dark', label: localize('drawer.color.dark'), color: '#000000' },
  ]
  function selectColor(value?: string) {
    if (value === 'dark' || value === 'light') applyColor(value)
  }
  const registerColorDrawerButton = () => {
    robot.ui.drawer.addDrawerButton({
      key: 'toggleColor',
      label: localize('drawer.colorScheme'),
      kind: 'swatch',
      value: colorMode,
      options: colorOptions,
      callback: selectColor,
    })
  }
  const applyColor = (value: 'dark' | 'light') => {
    colorMode = value
    if (colorMode === 'light') {
      robot.face.setColor('primary', 0xff, 0xff, 0xff)
      robot.face.setColor('secondary', 0x00, 0x00, 0x00)
    } else {
      robot.face.setColor('primary', 0x00, 0x00, 0x00)
      robot.face.setColor('secondary', 0xff, 0xff, 0xff)
    }
    registerColorDrawerButton()
  }
  registerColorDrawerButton()

  if (robot.input.button != null) {
    const buttonA = robot.input.button.a
    const buttonB = robot.input.button.b
    const buttonC = robot.input.button.c
    const onButtonA = (event: { pressed: boolean }) => {
      if (!event.pressed) return
      void toggleLookAround().catch((error) => trace(`[Button] look error ${errorMessage(error)}\n`))
    }
    const onButtonB = (event: { pressed: boolean }) => {
      if (!event.pressed) return
      void startServoTest()
    }
    const onButtonC = (event: { pressed: boolean }) => {
      if (!event.pressed) return
      applyColor(colorMode === 'light' ? 'dark' : 'light')
    }
    if (buttonA != null && lookAroundButton) buttonA.subscribe(onButtonA)
    if (buttonB != null) buttonB.subscribe(onButtonB)
    if (buttonC != null) buttonC.subscribe(onButtonC)
  }

  scope.own(() => {
    audioClosed = true
  })
  return ok(undefined)
}

const DEFAULT_BEHAVIOR_FEATURES: readonly ModFeature<DefaultBehaviorDeps, DefaultBehaviorFeatureError>[] = [
  faceModeFeature,
  emotionControlFeature,
  balloonAndSpeakFeature,
  handGestureFeature,
  cameraPreviewFeature,
  motionAudioAndThemeFeature,
]

export function setupDefaultBehavior(
  robot: StackchanContext,
  options: StackchanAppBehaviorOption,
  lookAroundButton = true,
) {
  const scope = { own: robot.lifecycle.onClose }
  const pendingBalloonTimers = new Set<ReturnType<typeof Timer.set>>()
  let closed = false
  const hideBalloonLater = (delay = 900) => {
    if (closed) return
    const handle = Timer.set(() => {
      pendingBalloonTimers.delete(handle)
      robot.ui.hideBalloon()
    }, delay)
    pendingBalloonTimers.add(handle)
  }
  scope.own(() => {
    closed = true
    for (const handle of pendingBalloonTimers) {
      Timer.clear(handle)
    }
    pendingBalloonTimers.clear()
  })

  return composeFeatures(
    { robot, options, lookAroundButton, hideBalloonLater },
    scope,
    DEFAULT_BEHAVIOR_FEATURES,
    (error) => {
      trace(`[DefaultBehavior] feature ${error.feature} failed: ${error.reason}\n`)
    },
  )
}

const defaultContextBehavior = defineMod({ setup: setupDefaultBehavior })

export const onContextCreated: NonNullable<StackchanAppBehavior['onContextCreated']> = (robot, options) =>
  defaultContextBehavior.onContextCreated?.(robot, options)

export const onClose: NonNullable<StackchanAppBehavior['onClose']> = () => defaultContextBehavior.onClose?.()
