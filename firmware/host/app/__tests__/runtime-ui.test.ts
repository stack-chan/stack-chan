import assert from 'node:assert/strict'
import { dirname, resolve } from 'node:path'
import { test } from 'node:test'
import { fileURLToPath } from 'node:url'
import type { RobotUI } from 'capabilities'
import { writeAliasPackage, writeAliasPackageSubpath } from '../../modules/testing/node-alias-package.js'
import { Emotion, type FaceState } from '../../modules/ui/state/face-state.js'
import { SpeechBalloon } from './fakes/speech-balloon.js'

type RuntimeUIModule = typeof import('../runtime-ui.js')

function installAliases(): void {
  const hostRoot = resolve(dirname(fileURLToPath(import.meta.url)), '../..')
  writeAliasPackage(hostRoot, 'avatar-expression', resolve(hostRoot, 'modules/ui/state/avatar-expression.js'))
  writeAliasPackage(hostRoot, 'domain-values', resolve(hostRoot, 'modules/util/domain-values.js'))
  writeAliasPackage(hostRoot, 'face-state', resolve(hostRoot, 'modules/ui/state/face-state.js'))
  writeAliasPackageSubpath(
    hostRoot,
    'effects',
    'speech-balloon',
    resolve(hostRoot, 'app/__tests__/fakes/speech-balloon.js'),
  )
}

function createFakeUI() {
  const updates: Array<{ interval: number; emotion: Emotion; mouth: number; gazeX: number }> = []
  const ui: RobotUI = {
    miniApps: { register: () => () => {} },
    update(interval: number, faceState: FaceState) {
      updates.push({
        interval,
        emotion: faceState.emotion,
        mouth: faceState.mouth.open,
        gazeX: faceState.eyes.left.gazeX,
      })
    },
    addEffect() {},
    removeEffect() {},
    setFace() {},
    setHandAnimation() {},
    setMain() {
      return () => {}
    },
    showFace() {},
    setDrawerButtons() {},
    addDrawerButton() {},
    removeDrawerButton() {},
    setDrawerButtonState() {},
    bindDrawerAction: () => true,
    unbindDrawerAction() {},
    openDrawer() {},
    closeDrawer() {},
    toggleDrawer() {},
  }
  return { ui, updates }
}

const defaultPose = {
  body: { position: { x: 0, y: 0, z: 0 }, rotation: { y: 0, p: 0, r: 0 } },
  eyes: {
    left: { position: { x: 0.03, y: 0.009, z: 0 }, rotation: { y: 0, p: 0, r: 0 } },
    right: { position: { x: 0.03, y: -0.009, z: 0 }, rotation: { y: 0, p: 0, r: 0 } },
  },
}

test('StackchanRuntimeUI passes public balloon layout options to the displayed effect', async () => {
  installAliases()
  const { StackchanRuntimeUI } = await import('../runtime-ui.js')
  const { ui } = createFakeUI()
  const balloons: SpeechBalloon[] = []
  ui.addEffect = (effect) => {
    assert(effect instanceof SpeechBalloon)
    balloons.push(effect)
  }
  const runtimeUI = new StackchanRuntimeUI(ui, {
    getContext: () => {
      throw new Error('context not needed')
    },
    getPose: () => defaultPose,
    getGazePoint: () => null,
    isPaused: () => false,
  })

  runtimeUI.showBalloon('hello', { width: 120, tail: 'bottom-right' })

  assert.equal(balloons.length, 1)
  assert.equal(balloons[0].text, 'hello')
  assert.equal(balloons[0].options.width, 120)
  assert.equal(balloons[0].options.tail, 'bottom-right')
})

test('StackchanRuntimeUI routes the connection indicator through controllers with or without a dedicated method', async () => {
  installAliases()
  const { StackchanRuntimeUI } = await import('../runtime-ui.js')
  const { ui } = createFakeUI()
  const events: Array<[string, boolean]> = []
  ui.application = {
    distribute(event: string, visible: boolean) {
      events.push([event, visible])
    },
  }
  const runtimeUI = new StackchanRuntimeUI(ui, {
    getContext: () => {
      throw new Error('context not needed')
    },
    getPose: () => defaultPose,
    getGazePoint: () => null,
    isPaused: () => false,
  })

  runtimeUI.setConnectionIndicator(true)
  ui.setConnectionIndicator = (visible) => events.push(['controller', visible])
  runtimeUI.setConnectionIndicator(false)

  assert.deepEqual(events, [
    ['onConnectionIndicator', true],
    ['controller', false],
  ])
})

test('StackchanRuntimeUI skips redundant ui.update calls when AvatarExpression is clean', async () => {
  installAliases()
  const { StackchanRuntimeUI } = (await import('../runtime-ui.js')) as RuntimeUIModule
  const { ui, updates } = createFakeUI()
  let paused = false
  let gazePoint: [number, number, number] | null = null

  const runtimeUI = new StackchanRuntimeUI(ui, {
    getContext: () => ({}) as never,
    getPose: () => defaultPose,
    getGazePoint: () => gazePoint,
    isPaused: () => paused,
  })

  runtimeUI.updateFace(33)
  assert.equal(updates.length, 1)

  runtimeUI.updateFace(33)
  assert.equal(updates.length, 1, 'clean frame must not trigger ui.update')

  runtimeUI.setEmotion(Emotion.HAPPY)
  runtimeUI.setMouthOpen(0.5)
  runtimeUI.updateFace(33)
  assert.equal(updates.length, 2)
  assert.equal(updates[1].emotion, Emotion.HAPPY)
  assert.equal(updates[1].mouth, 0.5)

  runtimeUI.updateFace(33, true)
  assert.equal(updates.length, 3, 'forced update resyncs even when clean')

  paused = true
  runtimeUI.setEmotion(Emotion.SAD)
  runtimeUI.updateFace(33)
  assert.equal(updates.length, 3, 'paused UI suppresses updates while keeping dirty flags')

  paused = false
  gazePoint = [0.5, 0.2, 0]
  runtimeUI.updateFace(33)
  assert.equal(updates.length, 4)
  assert.equal(updates[3].emotion, Emotion.SAD)
  assert.notEqual(updates[3].gazeX, 0)
})

test('StackchanRuntimeUI resumes face motion only when the last pause is released and motion is enabled', async () => {
  installAliases()
  const { StackchanRuntimeUI } = await import('../runtime-ui.js')
  const { ui } = createFakeUI()
  const display: boolean[] = []
  const scheduler: boolean[] = []
  ui.setFaceMotionEnabled = (enabled) => display.push(enabled)
  const runtimeUI = new StackchanRuntimeUI(ui, {
    getContext: () => ({}) as never,
    getPose: () => defaultPose,
    getGazePoint: () => null,
    isPaused: () => false,
    onFaceMotionChanged: () => scheduler.push(runtimeUI.faceMotionAllowed),
  })

  const resumeOther = runtimeUI.pauseFaceMotion()
  const resumeRadio = runtimeUI.pauseFaceMotion()
  runtimeUI.setFaceMotionEnabled(true)
  resumeRadio()
  resumeRadio()
  assert.deepEqual(display, [false])
  assert.equal(runtimeUI.faceMotionEnabled, true)
  resumeOther()
  assert.deepEqual(display, [false, true])

  const resume = runtimeUI.pauseFaceMotion()
  runtimeUI.setFaceMotionEnabled(false)
  assert.equal(runtimeUI.faceMotionEnabled, false)
  resume()
  assert.deepEqual(display, [false, true, false])
  runtimeUI.setFaceMotionEnabled(true)
  assert.deepEqual(display, [false, true, false, true])
  assert.deepEqual(scheduler, display)
})

test('StackchanRuntimeUI rejects out-of-range eye and mouth openness via domain-values guards', async () => {
  installAliases()
  const { StackchanRuntimeUI } = (await import('../runtime-ui.js')) as RuntimeUIModule
  const { ui } = createFakeUI()
  const runtimeUI = new StackchanRuntimeUI(ui, {
    getContext: () => ({}) as never,
    getPose: () => defaultPose,
    getGazePoint: () => null,
    isPaused: () => false,
  })

  assert.throws(() => runtimeUI.setEyeOpen('left', -0.1), /between 0 and 1/)
  assert.throws(() => runtimeUI.setEyeOpen('right', Number.NaN), /between 0 and 1/)
  assert.throws(() => runtimeUI.setMouthOpen(1.2), /between 0 and 1/)
  assert.throws(() => runtimeUI.setMouthOpen(Number.POSITIVE_INFINITY), /between 0 and 1/)
})

test('scene expression overlays the latest base, and stale scene ownership cannot clear its replacement', async () => {
  installAliases()
  const { StackchanRuntimeUI } = await import('../runtime-ui.js')
  const { ui, updates } = createFakeUI()
  const runtimeUI = new StackchanRuntimeUI(ui, {
    getContext: () => {
      throw new Error('context not needed')
    },
    getPose: () => defaultPose,
    getGazePoint: () => null,
    isPaused: () => false,
  })
  runtimeUI.setEmotion(Emotion.ANGRY)
  const first = runtimeUI.openSceneExpression()
  first.set(Emotion.HAPPY)
  assert.equal(updates.at(-1)?.emotion, Emotion.HAPPY)
  runtimeUI.setEmotion(Emotion.SLEEPY)
  runtimeUI.setMouthOpen(0.25)
  runtimeUI.updateFace(30)
  assert.equal(updates.at(-1)?.emotion, Emotion.HAPPY)
  assert.equal(updates.at(-1)?.mouth, 0.25)
  const second = runtimeUI.openSceneExpression()
  second.set(Emotion.COLD)
  first.set(Emotion.SAD)
  first.close()
  assert.equal(updates.at(-1)?.emotion, Emotion.COLD)
  second.close()
  assert.equal(updates.at(-1)?.emotion, Emotion.SLEEPY)
  assert.equal(updates.at(-1)?.mouth, 0.25)
})
