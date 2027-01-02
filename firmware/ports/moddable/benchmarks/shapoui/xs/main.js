import { createRobotUI } from 'shapoui'
import { run, items } from 'ui-trial'
import { report } from 'ui-meter'
try {
  report('xs before')
  const ui = createRobotUI({autoRender:false,partial:false})
  ui.setDrawerButtons(items)
  run('xs',ui,mode=>ui.paint(mode),()=>{
    ui.closeDrawer()
    let presses = 0, closed = 0
    const close = ui.setMain({kind:'container',y:44,height:196,children:[
      {kind:'button',text:'OK',height:44,onPress:()=>presses++}
    ]},()=>closed++)
    ui.paint()
    ui.onTouchBegan(0,32,60)
    ui.onTouchEnded(0,32,60)
    close()
    close()
    if (presses!==1 || closed!==1) throw new Error('component dispatch')
    const balloon = ui.createBalloon('Hello',{})
    ui.addEffect(balloon)
    ui.setFace({gesture:4})
    ui.paint()
    ui.removeEffect(balloon)
    ui.setFace('simple')
    ui.paint()
    report('xs smoke passed')
  })
} catch(e) { report('error ' + e.message) }
