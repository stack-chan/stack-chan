import { createAppControllerApplication } from 'app-controller'
import { SimpleFace } from 'behaviors/face'
import { ChatStatusBar } from 'chat-status-bar'
import { Port } from 'piu/MC'
import { run, items } from 'ui-trial'
import { report } from 'ui-meter'

globalThis.abort = (why,error) => report('error ' + why + ' ' + error)
try {
  report('piu before')
  const appBar = new ChatStatusBar()
  const ui = createAppControllerApplication({ face: new SimpleFace(), appBar, drawerButtons: items }, { displayListLength: 8192, commandListLength: 4096 })
  appBar.stop()
  const invalidator = new Port(null, { left: 0, right: 0, top: 0, bottom: 0 })
  ui.application.add(invalidator)
  run('piu', ui, mode => {
    invalidator.invalidate(mode === 2 ? 160 : 0, 0, mode === 2 ? 160 : 320, mode === 1 ? 44 : 240)
    screen.context.onIdle()
  })
} catch (error) {
  report('piu error ' + error.message)
}