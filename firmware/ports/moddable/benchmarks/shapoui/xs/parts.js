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
    setTime((batch*24+index)*40)
    const start=now()
    face.mouth.open=mode===0 && (index&1) ? 0.8 : 0.1
    face.eyes.left.open=face.eyes.right.open=mode===1 && (index&1) ? 0.1 : 1
    ui.update(40,face)
    ui.paint()
    const elapsed=now()-start
    sum+=elapsed
    peak=Math.max(peak,elapsed)
    if (elapsed>40000) slow++
    if (++index===24) {
      report('parts-xs mode='+mode+' batch='+batch+' us='+sum+' peak='+peak+' slow='+slow)
      sum=peak=index=slow=0
      if (++batch===7) {
        batch=0
        if (++mode===4) {
          verify(ui, check => {
            setTime(8000)
            check(() => ui.setHandAnimation('clap'), undefined)
            check(() => setTime(8040), 0)
            check(() => setTime(8160), undefined)
            check(() => setTime(8240), undefined)
            check(() => ui.setHandAnimation('none'), 160*88)
            check(() => ui.setHandAnimation('thinking'), 88*88)
            check(() => setTime(9200), undefined)
            check(() => ui.setHandAnimation('none'), 88*88)
          })
          report('parts-xs pixels passed')
          report('parts-xs done')
          return
        }
        ui.setHandAnimation(['none','none','clap','thinking'][mode])
      }
    }
    Timer.set(step,Math.max(1,Math.round((40000-(now()-start))/1000)))
  } catch(error) {
    report('error '+error.message)
  }
}
report('parts-xs ready')
Timer.set(step,1500)
