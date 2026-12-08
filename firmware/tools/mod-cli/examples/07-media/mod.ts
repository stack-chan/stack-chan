import type { FiniteMediaSession } from 'capabilities'
import { defineMod, type ModSetup } from 'mod-kit'

// Explicitly configure a test URL and select Start media to exercise playback.
const MEDIA_URL: string | undefined = undefined
const PREFIX = 'api-study-07-media'

export function createMediaSetup(mediaUrl: string | undefined): ModSetup {
  return (context) => {
    context.log.info('[api-study] 07-media ready')
    const media = context.audio?.media
    if (!media) {
      context.log.info('[07-media] unsupported: audio.media is absent')
      return
    }

    let opening: ReturnType<typeof context.audio.createCancelScope> | undefined
    let session: FiniteMediaSession | undefined
    let pending: Promise<void> | undefined
    let stopping: Promise<void> | undefined

    // Serialize operations on this MOD's own handle, never the host singleton.
    const run = (operation: () => Promise<void>) => {
      if (context.lifecycle.closed || pending || stopping) return
      pending = Promise.resolve().then(async () => {
        if (!context.lifecycle.closed && !stopping) await operation()
      }).catch((error: unknown) => {
        if (!context.lifecycle.closed) context.log.error(`[07-media] operation failed: ${String(error)}`)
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
          if (!result.ok) throw new Error(result.error.message)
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
          context.log.info('[07-media] start skipped: MEDIA_URL is not configured')
          return
        }
        const playback = context.audio.createCancelScope()
        opening = playback
        try {
          const result = await media.open({ mode: 'finite', url: mediaUrl }, {
            signal: playback.signal,
            onStateChanged: (state) => { if (!context.lifecycle.closed) context.log.info(`[07-media] state=${state}`) },
          })
          if (!result.ok) {
            if (!playback.signal.aborted) throw new Error(`${result.error.code}: ${result.error.message}`)
            return
          }
          const opened = result.value
          if (context.lifecycle.closed || playback.signal.aborted) {
            const released = await opened.close()
            if (!released.ok) throw new Error(released.error.message)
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
        if (!context.lifecycle.closed) return stop().catch((error: unknown) => context.log.error(`[07-media] stop failed: ${String(error)}`))
      } },
    ]
    for (const action of actions) context.ui.drawer.addDrawerButton(action)
  }
}

export default defineMod({ setup: createMediaSetup(MEDIA_URL) })
