import { defineMod } from 'mod-kit'

const DRAWER_KEY = 'api-study-08-capture'
const CAPTURE = { width: 160, height: 120, imageType: 'rgb565le' } as const

export const { onContextCreated, onClose } = defineMod({
  setup(context, _options, scope) {
    trace('[api-study] 08-camera ready\n')
    let closed = false
    let pending: Promise<void> | undefined

    const captureOnce = async () => {
      try {
        const opened = await context.camera?.open(CAPTURE)
        if (!opened) {
          if (!closed) context.ui.showBalloon('Camera capture is not supported on this target.')
          trace('[08-camera] unsupported\n')
          return
        }
        if (opened.ok === false) throw new Error(opened.error.message)
        await using session = opened.value
        if (closed) return

        const captured = await session.capture(CAPTURE)
        if (captured.ok === false) throw new Error(captured.error.message)
        const frame = captured.value
        try {
          if (closed) return
          if (!frame) {
            context.ui.showBalloon('Camera returned no image.')
            trace('[08-camera] capture returned no frame\n')
            return
          }
          const size = `${frame.width}x${frame.height} ${frame.imageType}, ${frame.buffer.byteLength} bytes`
          context.ui.showBalloon(`Captured ${size}. Image discarded.`)
          trace(`[08-camera] captured ${size}\n`)
        } finally {
          frame?.close?.()
        }
      } catch (error) {
        if (!closed) context.ui.showBalloon(`Camera capture failed: ${String(error)}`)
        trace(`[08-camera] capture failed: ${String(error)}\n`)
      }
    }

    context.ui.drawer.addDrawerButton({
      key: DRAWER_KEY,
      label: 'Capture one photo',
      callback: () => {
        if (closed || pending) return
        pending = Promise.resolve().then(async () => {
          if (!closed) await captureOnce()
        }).catch((error: unknown) => {
          trace(`[08-camera] capture cleanup failed: ${String(error)}\n`)
        }).finally(() => { pending = undefined })
        return pending
      },
    })
    scope.own(async () => {
      closed = true
      context.ui.drawer.removeDrawerButton(DRAWER_KEY)
      await pending
    })
  },
})
