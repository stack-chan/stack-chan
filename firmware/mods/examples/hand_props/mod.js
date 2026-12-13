import { gestures, handPropTimeline } from 'hand-prop-timeline'
import { defineMod } from 'mod-kit'

export default defineMod({
  setup(context) {
    let selected = 0
    let active
    const advance = () => {
      selected = (selected + 1) % gestures.length
      if (active) void active.stop()
    }
    context.input.button?.a?.subscribe((event) => {
      if (event.pressed) advance()
    })
    context.input.touchPanel?.subscribe((event) => {
      if (event.tap) advance()
    })

    async function animate() {
      while (!context.lifecycle.closed) {
        const index = selected
        const result = context.scene.create(handPropTimeline(gestures[index]))
        if (!result.ok) throw new Error(result.error.code)
        active = result.value
        do {
          const playback = await active.play()
          if (!playback.ok && playback.error.code !== 'canceled' && !context.lifecycle.closed)
            throw new Error(playback.error.code)
        } while (!context.lifecycle.closed && selected === index)
      }
    }
    void animate().catch((error) => context.log.info(`[hand_props] ${error.message}`))
  },
})
