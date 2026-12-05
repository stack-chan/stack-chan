import { Emotion } from 'face-state'
import { defineMod } from 'mod-kit'

const timeline = {
  durationMs: 1600,
  cues: [
    {
      atMs: 0,
      frame: {
        expression: Emotion.DOUBTFUL,
        hands: { right: { shape: 'point', pose: { position: { x: 236, y: 160 }, rotation: { r: -0.75 } } } },
      },
    },
    {
      atMs: 500,
      frame: {
        neck: { yaw: 0.15, pitch: -0.35 },
        expression: Emotion.HAPPY,
        effect: 'idea',
        hands: { right: { shape: 'open', pose: { position: { x: 246, y: 150 }, rotation: { r: 0 } } } },
        object: { x: 237, y: 117, width: 18, height: 20, color: 0xff7600 },
      },
    },
    { atMs: 1300, frame: { effect: null, hands: null, object: null } },
  ],
}

function report(result) {
  if (!result.ok) trace(`[scene] ${result.error.kind}\n`)
}

export const { onContextCreated, onClose } = defineMod({
  setup(robot, _options, scope) {
    const { scene: Scene } = robot
    if (typeof Scene?.create !== 'function') {
      const message = 'Update the Stack-chan host and Scene MOD together.'
      robot.ui.showBalloon(message)
      scope.own(() => robot.ui.hideBalloon())
      trace(`[scene] ${message}\n`)
      return
    }
    const result = Scene.create(timeline)
    if (!result.ok) {
      report(result)
      return
    }
    const scene = result.value
    for (const [label, command] of [
      ['Start scene', () => scene.start()],
      ['Pause scene', () => scene.pause()],
      ['Seek scene', () => scene.seekTo(500)],
      ['Stop scene', () => scene.stop()],
    ]) {
      robot.ui.drawer.addDrawerButton({
        key: label,
        label,
        callback: async () => {
          robot.ui.closeDrawer()
          report(await command())
        },
      })
      scope.own(() => {
        robot.ui.drawer.removeDrawerButton(label)
      })
    }
    scope.own(async () => report(await scene.stop()))
    trace('[scene-demo] ready\n')
  },
})
