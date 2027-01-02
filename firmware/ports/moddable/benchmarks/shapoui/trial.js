import Timer from 'timer'
import { createFaceState } from 'face-state'
import { now, report } from 'ui-meter'

export const items = Array.from({ length: 8 }, (_, i) => ({ key: 'b' + i, label: 'Settings', icon: 'settings' }))

export function run(engine, ui, paint, verify) {
  const face = createFaceState()
  let mode = 0, batch = 0, index = 0, sum = 0, peak = 0, slow = 0, started = 0
  const dirtyTrial = engine.startsWith('region')
  function step() {
    try {
      const t = now()
      if (!index) started = t
      if (dirtyTrial) {
        face.mouth.open = !mode && (index & 1) ? 0.8 : 0.1
        face.eyes.left.open = face.eyes.right.open = mode === 1 && (index & 1) ? 0.1 : 1
        ui.update(40, face)
        paint(0)
      } else {
        face.mouth.open = (index & 1) ? 0.8 : 0.1
        if (!mode) ui.update(40, face)
        paint(mode)
      }
      const end = now()
      sum += end - t
      peak = Math.max(peak, end - t)
      if (end - t > 40000) slow++
      if (++index === 24) {
        report(engine + ' mode=' + mode + ' batch=' + batch + ' us=' + sum + ' peak=' + peak + ' slow=' + slow + ' elapsed=' + (end-started))
        index = sum = peak = slow = 0
        if (++batch === 7) {
          batch = 0
          if (++mode === 3) {
            verify?.()
            report(engine + (engine === 'region-full' ? ' complete' : ' done'))
            ui.closeDrawer()
            ui.showFace()
            return
          }
          if (!dirtyTrial && mode === 2) ui.openDrawer()
          Timer.set(step, 700)
          return
        }
      }
      Timer.set(step, Math.max(1, Math.round((40000 - (now() - t)) / 1000)))
    } catch (e) {
      report('error ' + e.message)
    }
  }
  report(engine + ' ready')
  Timer.set(step, 1500)
}
