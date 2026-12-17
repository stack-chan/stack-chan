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
      // The main task must stay below native capture at priority 15.
      previousPriority = Performance.setMainPriority(13)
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
