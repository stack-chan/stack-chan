import Time from 'time'
import Timer from 'timer'

const gestures = ['press', 'release', 'forwardSwipe', 'backwardSwipe']
const motions = ['shake', 'fallenForward', 'fallenBackward', 'fallenLeft', 'fallenRight', 'upsideDown']

export function onContextCreated(robot) {
  const { touchPanel, imu } = robot.input
  function record(event) {
    const panel = event.kind === 'touch-panel'
    const tap = event.tap
    const fields = [event.ticks, panel ? 2 : 4, panel ? gestures.indexOf(event.gesture) : motions.indexOf(event.motion),
      tap ? 1 : 0, tap?.durationMs ?? 0, tap?.maxMovement ?? 0, tap?.position ?? 0,
      event.position ?? 0, event.intensity ?? 0, Time.ticks]
    trace(`physical-input: event ${fields.join(' ')}\n`)
  }
  const unsubscribe = touchPanel.subscribe(record)
  imu.onEvent = record
  imu.start()
  trace('physical-input: begin\n')
  globalThis.captureInput = true
  Timer.set(() => {
    globalThis.captureInput = false
    unsubscribe()
    imu.stop()
    imu.onEvent = undefined
    trace('physical-input: end\n')
  }, 60000)
}
