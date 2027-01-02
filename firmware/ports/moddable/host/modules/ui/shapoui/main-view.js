import { createFaceState } from 'face-state'
import config from 'mc/config'
import { ScreenCoordinator } from 'screen-coordinator'
import { MainView } from 'shapoui/controller'
import Binding from 'shapoui/native'
import Timer from 'timer'

export function createRobotUI(options = {}) {
  const ui = new MainView(new Binding(), screen, createFaceState(), options)
  ui.screens = new ScreenCoordinator()
  if (ui.autoRender) {
    let pending
    ui.invalidate = () => {
      if (pending === undefined)
        pending = Timer.set(() => {
          pending = undefined
          if (ui.binding && ui.dirty) ui.paint()
        }, 1)
    }
    ui.invalidate()
  }
  let batteryTimer
  if (ui.autoRender && options.readBatteryLevel) {
    const refresh = () => {
      try {
        ui.appBar.battery = options.readBatteryLevel() ?? -1
      } catch {
        ui.appBar.battery = -1
      }
      ui.dirty = true
    }
    refresh()
    batteryTimer = Timer.repeat(refresh, 60000)
  }
  ui.releaseDisplay = () => {
    if (batteryTimer !== undefined) Timer.clear(batteryTimer)
    batteryTimer = undefined
    ui.close()
  }
  const Touch = config.Touch ?? globalThis.device?.sensor?.Touch
  if (ui.autoRender && 'context' in screen) {
    // The host screen driver already owns touch rotation and sampling.
    screen.context = ui
    ui.releaseTouch = () => {
      if (screen.context === ui) screen.context = null
    }
  } else if (ui.autoRender && Touch) {
    const touch = new Touch({})
    let last
    const timer = Timer.repeat(() => {
      const point = touch.sample()?.[0]
      if (point) {
        if (last) ui.onTouchMoved(0, point.x, point.y)
        else ui.onTouchBegan(0, point.x, point.y)
      } else if (last) ui.onTouchEnded(0, last.x, last.y)
      last = point
    }, 20)
    ui.releaseTouch = () => {
      Timer.clear(timer)
      touch.close()
    }
  }
  return ui
}
