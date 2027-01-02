import { createAppControllerApplication } from 'app-controller'
import { SimpleFace } from 'behaviors/face'
import { ChatStatusBar } from 'chat-status-bar'
import { run, items } from 'ui-trial'
import { report } from 'ui-meter'

globalThis.abort = (why,error) => report('error ' + why + ' ' + error)
try {
  report('piu before')
  const appBar = new ChatStatusBar()
  const ui = createAppControllerApplication({ face: new SimpleFace(), appBar, drawerButtons: items }, { displayListLength: 8192, commandListLength: 4096 })
  appBar.stop()
  run('region-piu', ui, () => screen.context.onIdle())
} catch (error) {
  report('piu error ' + error.message)
}