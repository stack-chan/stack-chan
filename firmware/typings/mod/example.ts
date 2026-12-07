import { Emotion } from 'face-state'
import { defineMod } from 'mod-kit'
import type { Timeline } from 'stackchan/scene'
import { isErr } from 'stackchan-result'

const timeline: Timeline = {
  durationMs: 1000,
  cues: [
    { atMs: 0, frame: { expression: Emotion.HAPPY, effect: 'heart' } },
    { atMs: 500, frame: { expression: Emotion.NEUTRAL, effect: null } },
  ],
}

export const { onContextCreated, onClose } = defineMod({
  async setup(context, _options, scope) {
    const Scene = context.scene
    if (typeof Scene?.create !== 'function') {
      const message = 'Update the Stack-chan host and Scene MOD together.'
      context.ui.showBalloon(message)
      scope.own(() => context.ui.hideBalloon())
      trace(`[scene] ${message}\n`)
      return
    }
    const created = Scene.create(timeline)
    if (isErr(created)) throw new Error(created.error.code)
    const scene = created.value
    scope.own(async () => {
      await scene.stop()
      context.ui.hideBalloon()
    })

    for (const operation of [() => scene.start(), () => scene.pause(), () => scene.seekTo(500), () => scene.stop()]) {
      const result = await operation()
      if (isErr(result)) throw new Error(result.error.code)
    }
    context.ui.showBalloon('Hello from an external TypeScript MOD')
    trace('[external-mod] setup ran\n')
  },
})
