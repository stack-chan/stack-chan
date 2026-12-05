import { DEFAULT_FACE_PRIMARY_COLOR, DEFAULT_FACE_SECONDARY_COLOR } from 'face-state'
import { FaceView } from 'face-view'
import { onClose, onContextCreated } from 'hand-prop-demo'
import { HAND_PROP_SPRITES } from 'hand-prop-sprites'
import { createJitomeFace } from 'jitome-face'
import { Application, Port, Texture } from 'piu/MC'
import { HandPropAnimation } from 'stackchan/ui/hand-props'

const face = createJitomeFace().content
const view = new FaceView({ face })
const redraw = new Port(null, { left: 0, right: 0, top: 0, bottom: 0 })
const effects = new Set()
const robot = {
  ui: {
    addEffect(effect) {
      view.behavior.addEffect(effect)
      effects.add(effect)
    },
    removeEffect(effect) {
      view.behavior.removeEffect(effect)
      effects.delete(effect)
    },
  },
}
const actions = []
const defaultPalette = {
  primaryColor: DEFAULT_FACE_PRIMARY_COLOR,
  secondaryColor: DEFAULT_FACE_SECONDARY_COLOR,
}
const testPalette = { primaryColor: 0xe645ac, secondaryColor: 0x3563e2 }
let touches = 0

function transition(action) {
  actions.push(action, () => redraw.invalidate())
}

function tap() {
  screen.context.onTouchBegan(0, 20, 205, 0)
  screen.context.onTouchEnded(0, 20, 205, 1)
}

function playbackPort() {
  const port = [...effects].find((effect) => effect.name !== 'hand-prop-touch')
  if (!port) throw new Error('Expected a playback effect on the face')
  return port
}

const animations = Object.entries(HAND_PROP_SPRITES)
for (const [index, [name, sprite]] of animations.entries()) {
  transition(() => {
    if (index === 0) onContextCreated(robot, {})
    else tap()
    if (touches !== index) throw new Error('A screen tap should cycle the MOD and still bubble to the face')
    if (effects.size !== 2) throw new Error('Switching should reuse the playback and touch effects')

    const port = playbackPort()
    if (!port.running) throw new Error(`${name} should start its timer`)
    view.behavior.setFaceMotionEnabled(false)
    if (port.running) throw new Error(`${name} should pause its timer`)
    view.behavior.setFaceMotionEnabled(true)
    if (!port.running) throw new Error(`${name} should resume its timer`)
    port.stop()
    face.stop()
    screen.postMessage(`CASE ${name} ${sprite.steps.map((step) => step.holdMs).join(' ')}`)
  })
  for (const { holdMs } of sprite.steps) {
    transition(() => {
      const port = playbackPort()
      if (port.interval !== holdMs) throw new Error(`${name} should hold its frame for ${holdMs} ms`)
      port.delegate('onTimeChanged')
    })
  }
}

transition(() => {
  tap()
  if (touches !== animations.length) throw new Error('A full cycle should return to the first animation')
  playbackPort().stop()
})
transition(() => playbackPort().delegate('onFaceSkin', testPalette))
transition(() => playbackPort().delegate('onFaceSkin', defaultPalette))

actions.push((app) => {
  app.stop()
  void onClose().then(() => {
    if (effects.size) throw new Error('Closing the MOD should remove the playback and touch effects')
    app.start()
  })
})
transition(() => {
  screen.postMessage('MOD CLOSED')
  redraw.invalidate(0, 0, 1, 1)
})

const sprite = HAND_PROP_SPRITES.sing
let player
transition(() => {
  player = HandPropAnimation.create({
    ui: robot.ui,
    primary: new Texture('hand-props-outer-mask.png'),
    secondary: new Texture('hand-props-inner-mask.png'),
    animations: { pose: { ...sprite, propColors: undefined, steps: [sprite.steps[0]] } },
  })
  player.play('pose')
  playbackPort().delegate('onFaceSkin', testPalette)
})
const placements = [
  { x: 20, y: 130 },
  { x: 290, y: 140 },
]
for (const position of placements) {
  transition(() => {
    player.play('pose', position)
    if (playbackPort().running) throw new Error('A static pose should not run a timer')
    screen.postMessage(`POSITION ${position.x} ${position.y} ${sprite.width} ${sprite.height}`)
  })
}
transition(() => {
  player.close()
  player.close()
  if (effects.size) throw new Error('Closing the player should remove its effect')
})

let action = 0
export default new Application(null, {
  contents: [redraw, view],
  displayListLength: 2047,
  Behavior: class extends Behavior {
    onFaceTouch() {
      touches++
    }

    onDisplaying(app) {
      face.stop()
      app.interval = 16
      app.start()
    }

    onTimeChanged(app) {
      if (action < actions.length) {
        actions[action++](app)
      } else {
        app.stop()
        screen.postMessage('HAND PROP RENDER COMPLETE')
      }
    }
  },
})
