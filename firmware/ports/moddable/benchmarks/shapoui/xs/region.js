import { verify } from 'verify-pixels'
import { createRobotUI } from 'shapoui'
import { run, items } from 'ui-trial'
import { report } from 'ui-meter'
try {
  report('xs before')
  const ui = createRobotUI({autoRender:false})
  ui.setDrawerButtons(items)
  ui.partial = false
  run('region-full', ui, () => ui.paint(), () => {
    ui.partial = true
    run('region-xs', ui, () => ui.paint(), () => verify(ui, check => checks(check,ui)))
  })
} catch (error) {
  report('error ' + error.message)
}

function checks(check,ui) {
    check(()=>{},0)
    check(()=>{ui.avatar.state.mouth.open=1},86*58)
    check(()=>{ui.avatar.state.eyes.left.open=0},20*20)
    check(()=>ui.setConnectionIndicator(true),320*44)
    check(()=>ui.openDrawer(),160*240)
    check(()=>{ui.drawer.scroll=37},160*240)
    check(()=>ui.closeDrawer(),160*240)
    const box = {kind:'container',x:120,y:130,width:60,height:30,color:0xf800}
    check(()=>ui.addEffect(box),60*30)
    check(()=>ui.removeEffect(box),60*30)
    report('region-xs pixels passed')
}
