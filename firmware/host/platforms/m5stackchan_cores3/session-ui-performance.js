import Performance from 'io-performance'
import { trackScreenSchedule } from 'screen-scheduler'
import Timer from 'timer'

let acquireScreen

// Keep touch/drawer alive during Live without a 60 Hz onIdle fight against PCM.
const sessionScreenIntervalMs = 50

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
      // Stay below native capture (~15) AND below the Chat worker (~11–12).
      // Priority 13 starved Gemini uplink: mic levels still painted while send
      // slots never freed, so the bar moved with no model reply.
      previousPriority = Performance.setMainPriority(9)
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
