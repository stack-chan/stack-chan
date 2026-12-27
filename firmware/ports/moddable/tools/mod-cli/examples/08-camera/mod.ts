import { defineMod } from 'mod-kit'

const DRAWER_KEY = 'api-study-08-capture'
const CAPTURE = { width: 160, height: 120, imageType: 'rgb565le' } as const

export default defineMod({
  setup(context) {
    context.log.info('[api-study] 08-camera ready')
    let pending: Promise<void> | undefined

    const captureOnce = async () => {
      try {
        const opened = await context.camera?.open(CAPTURE)
        if (!opened) {
          if (!context.lifecycle.closed) context.ui.showBalloon('Camera capture is not supported on this target.')
          context.log.info('[08-camera] unsupported')
          return
        }
        if (!opened.ok) throw new Error(opened.error.message)
        await using session = opened.value
        if (context.lifecycle.closed) return

        const captured = await session.capture(CAPTURE)
        if (!captured.ok) throw new Error(captured.error.message)
        const frame = captured.value
        try {
          if (context.lifecycle.closed) return
          if (!frame) {
            context.ui.showBalloon('Camera returned no image.')
            context.log.info('[08-camera] capture returned no frame')
            return
          }
          const size = `${frame.width}x${frame.height} ${frame.imageType}, ${frame.buffer.byteLength} bytes`
          context.ui.showBalloon(`Captured ${size}. Image discarded.`)
          context.log.info(`[08-camera] captured ${size}`)
        } finally {
          frame?.close?.()
        }
      } catch (error) {
        if (!context.lifecycle.closed) context.ui.showBalloon(`Camera capture failed: ${String(error)}`)
        context.log.error(`[08-camera] capture failed: ${String(error)}`)
      }
    }

    context.lifecycle.onClose(() => pending)
    context.ui.drawer.addDrawerButton({
      key: DRAWER_KEY,
      label: 'Capture one photo',
      callback: () => {
        if (context.lifecycle.closed || pending) return
        pending = Promise.resolve().then(async () => {
          if (!context.lifecycle.closed) await captureOnce()
        }).catch((error: unknown) => {
          context.log.error(`[08-camera] capture cleanup failed: ${String(error)}`)
        }).finally(() => { pending = undefined })
        return pending
      },
    })
  },
})
