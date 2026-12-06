import { Emotion } from 'face-state'
import { defineMod } from 'mod-kit'
import type { Timeline } from 'stackchan/scene'
import { isErr } from 'stackchan-result'

const timeline: Timeline = {
  durationMs: 1200,
  cues: [
    { atMs: 0, frame: { expression: Emotion.HAPPY, effect: 'heart' } },
    { atMs: 600, frame: { expression: Emotion.NEUTRAL, effect: null } },
  ],
}

export const { onContextCreated, onClose } = defineMod({
  setup(context, _options, scope) {
    trace('[api-study] 01-scene ready\n')
    const panel = context.input.touchPanel
    if (!panel) {
      context.ui.showBalloon('Top touch is not available on this device.')
      scope.own(() => context.ui.hideBalloon())
      return
    }

    const created = context.scene.create(timeline)
    if (isErr(created)) throw new Error(created.error.kind)
    const scene = created.value
    let stopped = false
    let running: Promise<void> | undefined
    let cancellation: Promise<void> | undefined

    async function repeat() {
      while (!stopped) {
        const result = await scene.play()
        if (stopped) return
        if (isErr(result)) {
          trace(`[01-scene] play: ${result.error.kind}\n`)
          return
        }
      }
    }

    function cancel() {
      if (cancellation) return cancellation
      const active = running
      stopped = true
      cancellation = Promise.resolve().then(async () => {
        const result = await scene.stop()
        if (isErr(result)) trace(`[01-scene] stop: ${result.error.kind}\n`)
        await active
      }).finally(() => { cancellation = undefined })
      return cancellation
    }

    const unsubscribe = panel.subscribe(event => {
      if (!event.tap || cancellation) return
      if (running) {
        void cancel()
        return
      }
      stopped = false
      running = repeat().finally(() => { running = undefined })
    })
    scope.own(async () => {
      unsubscribe()
      await cancel()
    })
  },
})
