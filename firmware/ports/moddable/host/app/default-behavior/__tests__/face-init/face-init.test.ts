import { onClose, onContextCreated } from 'app-default-behavior/on-context-created'
import { createFaceState, Emotion } from 'face-state'
import { isJitomeFaceSupported } from 'jitome-face'
import type { Container as PiuContainer } from 'piu/MC'
import { assert, equal } from 'testing/assert'
import Timer from 'timer'

trace('=== default-mod face init test ===\n')

type RegisteredButton = {
  key?: string
  label?: string
  kind?: string
  initialState?: boolean
  value?: string
  options?: { value?: string; label?: string }[]
  callback?: (value?: string) => Promise<void> | void
}

const buttons: RegisteredButton[] = []
const drawerStates: [string, boolean][] = []
const events: [string, unknown][] = []
const emotions: unknown[] = []
const effects: unknown[] = []
const faces: unknown[] = []
const selectedHandAnimations: string[] = []
const colors: [string, number, number, number][] = []
const speechRequests: string[] = []
const balloonMessages: string[] = []
const torqueRequests: boolean[] = []
let servoFailure: Error | undefined
let drawerCloseCount = 0
let balloonHides = 0
let finishTone: (() => void) | undefined
type TouchPanelTestEvent = {
  gesture: 'forwardSwipe' | 'backwardSwipe'
  position: number
  intensity: number
  ticks: number
}
const touchPanel: {
  listener?: (event: TouchPanelTestEvent) => void
  subscribe: (listener: (event: TouchPanelTestEvent) => void) => () => void
} = {
  subscribe(listener) {
    touchPanel.listener = listener
    return () => {
      if (touchPanel.listener === listener) touchPanel.listener = undefined
    }
  },
}

const robot = {
  audio: {
    say: (text: string) => {
      speechRequests.push(text)
      return Promise.resolve({ ok: true, value: text })
    },
    tone: () =>
      new Promise((resolve) => {
        finishTone = () => resolve({ ok: true, value: undefined })
      }),
  },
  ui: {
    drawer: {
      addDrawerButton: (button: RegisteredButton) => buttons.push(button),
      setDrawerButtonState: (key: string, active: boolean) => drawerStates.push([key, active]),
    },
    application: { distribute: (event: string, payload: unknown) => events.push([event, payload]) },
    addEffect: (effect: unknown) => effects.push(effect),
    removeEffect: () => {},
    setFace: (face: unknown) => faces.push(face),
    setHandAnimation: (animation: string) => selectedHandAnimations.push(animation),
    closeDrawer: () => {
      drawerCloseCount += 1
    },
    showBalloon: (message: string) => balloonMessages.push(message),
    hideBalloon: () => {
      balloonHides += 1
    },
  },
  lighting: { led: {} },
  input: { button: { a: null, b: null, c: null }, touchPanel },
  camera: { available: false },
  motion: {
    pose: {
      body: {
        position: { x: 0, y: 0, z: 0 },
        rotation: { y: 0, p: 0, r: 0 },
      },
    },
    lookAway: () => {},
    lookAt: () => {},
    setPose: () => Promise.resolve(servoResult()),
    setTorque: (enabled: boolean) => {
      torqueRequests.push(enabled)
      return Promise.resolve(servoResult())
    },
  },
  face: {
    setEmotion: (emotion: unknown) => emotions.push(emotion),
    setColor: (key: string, r: number, g: number, b: number) => colors.push([key, r, g, b]),
  },
}

function servoResult() {
  return servoFailure ? { ok: false, error: { message: servoFailure.message } } : { ok: true, value: undefined }
}

if (!onContextCreated) {
  throw new Error('onContextCreated is not defined')
}
try {
  onContextCreated(robot as never, {
    config: {
      wifi: {},
      driver: {},
      ui: { type: isJitomeFaceSupported() ? 'jitome' : 'simple' },
      tts: {},
      ai: {},
      led: {},
      time: {},
      mcp: {},
    },
  })
} catch (error) {
  const message = error && typeof error === 'object' && 'message' in error ? error.message : error
  trace(`onContextCreated error: ${message}\n`)
  throw error
}

equal(buttons[0]?.key, 'toggleFace', 'toggleFace button should be registered')
equal(buttons[0]?.kind, 'choice', 'face selection should use an option menu')
equal(
  buttons[0]?.value,
  isJitomeFaceSupported() ? 'jitome' : 'simple',
  'face selection should expose the configured mode',
)
const expectedFaceModes = isJitomeFaceSupported()
  ? ['simple', 'dog', 'image', 'jitome', 'deal-with-it']
  : ['simple', 'dog', 'image', 'deal-with-it']
expectedFaceModes.push('guruguru')
equal(buttons[0]?.options?.length, expectedFaceModes.length, 'face selection should expose supported modes')
equal(
  buttons[0]?.options?.map((option) => option.value).join(','),
  expectedFaceModes.join(','),
  'face selection should preserve the mode order',
)
equal(drawerStates.length, 0, 'choice controls should not masquerade as binary toggles')
equal(events[0]?.[0], 'onFaceMode', 'initial face mode should be distributed')
equal(
  events[0]?.[1],
  isJitomeFaceSupported() ? 'jitome' : 'simple',
  'initial face mode should match the supported preference',
)
const handsButton = buttons.find((button) => button.key === 'handAnimation')
equal(handsButton?.kind, 'choice', 'hands should be exposed as a hierarchical option menu')
equal(handsButton?.value, 'none', 'hands should start with no animation')
equal(handsButton?.options?.length, 4, 'hands should expose every animation mode')
equal(handsButton?.options?.[0]?.label, '無し', 'the first hand option should hide the hands')
equal(handsButton?.options?.[1]?.label, 'グーチョキパー', 'the hand menu should expose rock-paper-scissors')
equal(handsButton?.options?.[2]?.label, '拍手', 'the hand menu should expose clapping')
equal(handsButton?.options?.[3]?.label, '考え中', 'the hand menu should expose thinking')
equal(selectedHandAnimations[0], 'none', 'hands should initially be hidden through the typed UI API')
const handAnimations = ['none', 'rock-paper-scissors', 'clap', 'thinking'] as const
const drawerCloseCountBeforeHandSelections = drawerCloseCount
for (const animation of handAnimations) {
  const selectionCount = selectedHandAnimations.length
  handsButton?.callback?.(animation)
  equal(selectedHandAnimations[selectionCount], animation, `${animation} should use the typed hand animation API`)
}
equal(
  drawerCloseCount - drawerCloseCountBeforeHandSelections,
  handAnimations.length,
  'hand animation choices should close the drawer so the result is visible',
)
const selectionCountBeforeInvalidAnimation = selectedHandAnimations.length
handsButton?.callback?.('wave')
equal(selectedHandAnimations.length, selectionCountBeforeInvalidAnimation, 'unknown hand animations should be ignored')
equal(drawerStates.length, 0, 'hand choices should not masquerade as binary toggles')
buttons.find((button) => button.key === 'toggleFace')?.callback?.('dog')
equal(faces.length, 1, 'face choice should replace the rendered face')
equal(events[events.length - 1]?.[1], 'dog', 'face choice should distribute the selected face mode')
buttons[0]?.callback?.('deal-with-it')
equal(faces.length, 2, 'sunglasses choice should replace the rendered face')
equal(events[events.length - 1]?.[1], 'deal-with-it', 'sunglasses choice should distribute its mode')
buttons[0]?.callback?.('guruguru')
equal(faces.length, 3, 'bundled GuruguruFace should replace the rendered face')
equal(events[events.length - 1]?.[1], 'guruguru', 'GuruguruFace should distribute its mode')

// Exercise the shared face channel.
const guruguru = faces[2] as PiuContainer
const artwork = guruguru.first as PiuContainer
const state = createFaceState()
for (let direction = 0; direction < 9; direction++) {
  for (const eye of [state.eyes.left, state.eyes.right]) {
    eye.gazeX = (direction % 3) - 1
    eye.gazeY = Math.floor(direction / 3) - 1
  }
  for (const open of [0, 1]) {
    state.eyes.left.open = state.eyes.right.open = open
    state.mouth.open = open
    guruguru.distribute('onFaceState', state)
    for (let i = 0; i < 9; i++) {
      const pose = artwork.content(i) as PiuContainer
      equal(pose.visible, i === direction, 'only the selected head direction should be visible')
      if (i !== direction) continue
      equal(pose.content(1).visible, !open, 'closed eyes should cover the base eyes during a blink')
      equal(pose.content(2).visible, !!open, 'open mouth should follow speech')
    }
  }
}

state.eyes.left.open = 0
state.eyes.right.open = 1
state.eyes.left.gazeY = state.eyes.right.gazeY = 0
for (const [gaze, direction] of [
  [0, 4],
  [0.4, 5],
  [0.32, 5],
  [0.25, 4],
  [0.36, 4],
]) {
  state.eyes.left.gazeX = state.eyes.right.gazeX = gaze
  state.mouth.open = 0.49
  guruguru.distribute('onFaceState', state)
  const pose = artwork.content(direction) as PiuContainer
  equal(pose.visible, true, 'gaze jitter should not switch poses')
  equal(pose.content(1).visible, true, 'one closed eye selects the shared blink sprite')
  equal(pose.content(2).visible, false, 'small openings use the closed sprite')
  state.mouth.open = 0.5
  guruguru.distribute('onFaceState', state)
  equal(pose.content(2).visible, true, 'the half-open threshold selects the open sprite')
}

buttons.find((button) => button.key === 'cycleEmotion')?.callback?.(String(Emotion.ANGRY))
equal(emotions[emotions.length - 1], Emotion.ANGRY, 'emotion choice should update the face context')
buttons.find((button) => button.key === 'toggleColor')?.callback?.('dark')
equal(colors[colors.length - 2]?.[0], 'primary', 'color choice should update the primary face color')
equal(colors[colors.length - 2]?.[1], 0x00, 'dark color choice should make the primary face color black')
equal(colors[colors.length - 1]?.[0], 'secondary', 'color choice should update the secondary face color')
equal(colors[colors.length - 1]?.[1], 0xff, 'dark color choice should make the secondary face color white')
assert(
  buttons.every((button) => button.key !== 'cameraPreview'),
  'cameraPreview button should not be registered when camera is unavailable',
)
const speakButton = buttons.find((button) => button.key === 'speakStackchan')
assert(speakButton, 'speakStackchan button should be registered')
assert(touchPanel.listener, 'touchPanel subscriber should be registered')
touchPanel.listener?.({ gesture: 'forwardSwipe', position: 0.25, intensity: 3, ticks: 100 })
touchPanel.listener?.({ gesture: 'backwardSwipe', position: 0.75, intensity: 3, ticks: 500 })
equal(emotions[emotions.length - 1], Emotion.HAPPY, 'petting swipe pair should set HAPPY emotion')
assert(effects.length > 0, 'petting should add a visible emotion effect')

async function testSpeakStackchan() {
  const drawerCloseCountBeforeSpeech = drawerCloseCount
  await speakButton?.callback?.()
  equal(speechRequests.length, 1, 'speakStackchan should request one utterance')
  equal(speechRequests[0], 'こんにちわ。すたっくちゃんです。', 'speakStackchan should request its greeting')
  equal(drawerCloseCount - drawerCloseCountBeforeSpeech, 1, 'speakStackchan should close the drawer before speaking')
}

async function testServoRecovery() {
  const servoButton = buttons.find((button) => button.key === 'servoTest')
  assert(servoButton, 'servoTest button should be registered')
  try {
    servoFailure = new Error('servo unavailable')
    await servoButton.callback?.()
    assert(balloonMessages.includes('servo error'), 'servo failures should be visible instead of aborting the runtime')
    const requestsAfterFirstFailure = torqueRequests.length

    await servoButton.callback?.()
    assert(torqueRequests.length > requestsAfterFirstFailure, 'servo failure should release the moving guard for retry')
  } finally {
    servoFailure = undefined
  }
}

async function runAsyncTests() {
  await testSpeakStackchan()
  await testServoRecovery()
  const toneButton = buttons.find((button) => button.key === 'playTone')
  assert(toneButton?.callback, 'the tone button should be registered')
  const tone = toneButton?.callback?.()
  assert(finishTone, 'the tone remains pending at scope close')
  await onClose()
  equal(torqueRequests[torqueRequests.length - 1], false, 'scope close should leave torque off')
  const messagesAfterClose = balloonMessages.length
  finishTone?.()
  await tone
  equal(balloonMessages.length, messagesAfterClose, 'a tone completed after scope close must not show a balloon')
  const hidesAfterClose = balloonHides
  await new Promise<void>((resolve) => Timer.set(() => resolve(), 1000))
  equal(balloonHides, hidesAfterClose, 'a tone completed after scope close must not schedule a balloon hide')
  trace('@@STACKCHAN_TEST:PASS@@\n')
}

runAsyncTests().catch((error) => {
  trace('@@STACKCHAN_TEST:FAIL@@\n')
  trace(`default behavior async test error: ${String(error)}\n`)
  throw error
})
