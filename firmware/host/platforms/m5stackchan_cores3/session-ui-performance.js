import Performance from 'io-performance'
import { trackScreenSchedule } from 'screen-scheduler'
import Timer from 'timer'

let acquireScreen

// Touch/drawer stay alive; keep cadence low so PCM decode/playback keeps up.
const sessionScreenIntervalMs = 100

export default Object.freeze({
  prepare() {
    // main() may call prepare before splash creates `screen`; retry on acquire.
    if (globalThis.screen && !acquireScreen)
      acquireScreen = trackScreenSchedule(globalThis.screen, Timer, sessionScreenIntervalMs)
  },
  acquire() {
    if (!acquireScreen && globalThis.screen)
      acquireScreen = trackScreenSchedule(globalThis.screen, Timer, sessionScreenIntervalMs)
    if (!acquireScreen) return
    const releaseScreen = acquireScreen()
    let previousPriority
    try {
      // Stay below native capture (~15) and the Chat worker (~12–13).
      previousPriority = Performance.setMainPriority(7)
    } catch (error) {
      releaseScreen()
      throw error
    }
    let released = false
    return () => {
      if (released) return
      released = true
      try {
        releaseScreen()
      } finally {
        Performance.setMainPriority(previousPriority)
      }
    }
  },
})
