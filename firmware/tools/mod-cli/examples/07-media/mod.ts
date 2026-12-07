import type { FiniteMediaSession } from 'capabilities'
import { defineMod } from 'mod-kit'

// Explicitly configure a test URL and select Start media to exercise playback.
const MEDIA_URL: string | undefined = undefined
const PREFIX = 'api-study-07-media'

export function createMediaMod(mediaUrl: string | undefined) {
  return defineMod({
  setup(context, _options, scope) {
    trace('[api-study] 07-media ready\n')
    const media = context.audio?.media
    if (!media) {
      trace('[07-media] unsupported: audio.media is absent\n')
      return
    }

    let closed = false
    let opening: ReturnType<typeof context.audio.createCancelScope> | undefined
    let session: FiniteMediaSession | undefined
    let pending: Promise<void> | undefined
    let stopping: Promise<void> | undefined

    // Serialize operations on this MOD's own handle, never the host singleton.
    const run = (operation: () => Promise<void>) => {
      if (closed || pending || stopping) return
      pending = Promise.resolve().then(async () => {
        if (!closed && !stopping) await operation()
      }).catch((error: unknown) => {
        if (!closed) trace(`[07-media] operation failed: ${String(error)}\n`)
      }).finally(() => { pending = undefined })
      return pending
    }

    const stop = () => {
      if (stopping) return stopping
      // Set the stop flag before queued operations can dispatch. An open
      // already in progress receives cancellation through its own scope.
      const current = pending
      stopping = Promise.resolve().then(async () => {
        await current
        const owned = session
        if (owned) {
          const result = await owned.close()
          if (result.ok === false) throw new Error(result.error.message)
          if (session === owned) session = undefined
        }
      }).finally(() => { stopping = undefined })
      opening?.abort()
      return stopping
    }

    const actions = [
      { key: `${PREFIX}-start`, label: 'Start media', callback: () => run(async () => {
        if (session) return
        if (!mediaUrl) {
          context.ui.showBalloon('Set MEDIA_URL in mod.ts, then select Start media.')
          trace('[07-media] start skipped: MEDIA_URL is not configured\n')
          return
        }
        const playback = context.audio.createCancelScope()
        opening = playback
        try {
          const result = await media.open({ mode: 'finite', url: mediaUrl }, {
            signal: playback.signal,
            onStateChanged: (state) => { if (!closed) trace(`[07-media] state=${state}\n`) },
          })
          if (result.ok === false) {
            if (!playback.signal.aborted) throw new Error(`${result.error.code}: ${result.error.message}`)
            return
          }
          const opened = result.value
          if (closed || playback.signal.aborted) {
            const released = await opened.close()
            if (released.ok === false) throw new Error(released.error.message)
            return
          }
          session = opened
          const clear = () => {
            if (session === opened) session = undefined
            playback.dispose()
          }
          void opened.done.then(clear, clear)
        } finally {
          opening = undefined
          if (!session) playback.dispose()
        }
      }) },
      { key: `${PREFIX}-pause`, label: 'Pause media', callback: () => run(async () => {
        if (session?.state === 'playing') await session.pause()
      }) },
      { key: `${PREFIX}-resume`, label: 'Resume media', callback: () => run(async () => {
        if (session?.state === 'paused') await session.resume()
      }) },
      { key: `${PREFIX}-cancel`, label: 'Cancel media', callback: () => {
        if (!closed) return stop().catch((error: unknown) => trace(`[07-media] stop failed: ${String(error)}\n`))
      } },
    ]
    for (const action of actions) context.ui.drawer.addDrawerButton(action)

    scope.own(async () => {
      closed = true
      for (const action of actions) context.ui.drawer.removeDrawerButton(action.key)
      await stop()
    })
  },
})
}

export const { onContextCreated, onClose } = createMediaMod(MEDIA_URL)
