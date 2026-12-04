import { checkTorqueShutdown } from 'mini-app-torque-check'

export default {
  onLaunch() {
    return true
  },
  async onContextCreated() {
    try {
      await checkTorqueShutdown(true)
      trace('@@STACKCHAN_TEST:PASS@@\n')
    } catch (error) {
      trace(`@@STACKCHAN_TEST:FAIL@@\n${error}\n`)
      throw error
    }
  },
}
