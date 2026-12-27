import { Emotion } from 'face-state'
import { defineMod } from 'mod-kit'
import type { Timeline } from 'stackchan/scene'

const timeline: Timeline = {
  durationMs: 1200,
  cues: [
    { atMs: 0, frame: { expression: Emotion.HAPPY, effect: 'heart' } },
    { atMs: 600, frame: { expression: Emotion.NEUTRAL, effect: null } },
  ],
}

export default defineMod({
  setup(context) {
    context.log.info('[api-study] 01-scene ready')
    const panel = context.input.touchPanel
    if (!panel) {
      context.ui.showBalloon('Top touch is not available on this device.')
      return
    }

    const created = context.scene.create(timeline)
    if (!created.ok) throw new Error(created.error.code)
    const scene = created.value
    let stopped = false
    let running: Promise<void> | undefined
    let cancellation: Promise<void> | undefined

    async function repeat() {
      while (!stopped && !context.lifecycle.closed) {
        const result = await scene.play()
        if (stopped || context.lifecycle.closed) return
        if (!result.ok) {
          context.log.info(`[01-scene] play: ${result.error.code}`)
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
        if (!result.ok) context.log.info(`[01-scene] stop: ${result.error.code}`)
        await active
      }).finally(() => { cancellation = undefined })
      return cancellation
    }

    panel.subscribe(event => {
      if (!event.tap || cancellation || context.lifecycle.closed) return
      if (running) {
        void cancel()
        return
      }
      stopped = false
      running = repeat().finally(() => { running = undefined })
    })
  },
})
