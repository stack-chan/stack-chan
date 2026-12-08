export const state = { calls: 0, events: 0 }
let unsubscribe
export default {
  onContextCreated(robot) {
    state.calls++
    robot.ui.drawer.addDrawerButton({ key: 'settings' })
    unsubscribe = robot.input.button?.a?.subscribe(() => state.events++)
  },
  onClose() {
    unsubscribe?.()
    unsubscribe = undefined
  },
}
