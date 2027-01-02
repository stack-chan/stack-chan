import { verify } from 'verify-pixels'
import Timer from 'timer'
import { createFaceState } from 'face-state'
import { createRobotUI } from 'shapoui'
import setTime from 'avatar-clock'
import { now, report } from 'ui-meter'

const ui = createRobotUI({autoRender:false})
const face = createFaceState()
let mode=0, batch=0, index=0, sum=0, peak=0, slow=0
function step() {
  try {
    if (!mode && !index && !batch) {
      setTime(0)
      ui.setFace({gesture:4})
      ui.paint()
    }
    setTime(mode<2 ? 480 : 480+((mode-2)*168+batch*24+index)*40)
    const start=now()
    face.mouth.open=mode===1 && (index&1) ? 0.8 : 0.1
    face.eyes.left.open=face.eyes.right.open=1
    ui.update(40,face)
    ui.paint()
    const elapsed=now()-start
    sum+=elapsed
    peak=Math.max(peak,elapsed)
    if (elapsed>40000) slow++
    if (++index===24) {
      report('vp-xs mode='+mode+' batch='+batch+' us='+sum+' peak='+peak+' slow='+slow)
      sum=peak=index=slow=0
      if (++batch===7) {
        batch=0
        if (++mode===4) {
          ui.setFace({gesture:4})
          setTime(16000)
          ui.paint()
          setTime(16480)
          verify(ui, check => {
            check(() => {}, 0)
            check(() => { face.mouth.open=0.9 })
            check(() => setTime(16800))
            check(() => ui.setFace({gesture:0}))
            check(() => setTime(17000))
            check(() => ui.setFace({gesture:4}))
            check(() => ui.setFace('simple'),320*240)
            check(() => ui.setFace({gesture:4}),320*240)
          })
          report('vp-xs pixels passed')
          report('vp-xs done')
          return
        }
        if (mode===3) ui.setFace({gesture:0})
      }
    }
    Timer.set(step,Math.max(1,Math.round((40000-(now()-start))/1000)))
  } catch(error) {
    report('error '+error.message)
  }
}
report('vp-xs ready')
Timer.set(step,1500)
