import mod from 'mod'
import { equal } from 'testing/assert'
import Timer from 'timer'

let button
let openCount = 0
let closeCount = 0
const sent = []
let sample = 0.2
const rotation = { y: 0.2, p: -0.4, r: 1 }
const session = {
  subscribe() {
    throw new Error('Leader should not subscribe')
  },
  async broadcast(type, payload) {
    sent.push({ type, payload })
    return { messageId: 'message-id' }
  },
  close() {
    closeCount += 1
  },
}

mod.onContextCreated({
  connectivity: {
    localPeer: {
      async open() {
        openCount += 1
        return { ok: true, value: session }
      },
    },
  },
  motion: {
    pose: { body: { rotation } },
    refreshPose() {
      rotation.y = sample
    },
    setTorque() {},
  },
  ui: {
    drawer: {
      addDrawerButton(value) {
        button = value
      },
    },
    showBalloon() {},
  },
})

equal(openCount, 0, 'radio should remain stopped until a mode is selected')
equal(button.value, 'stopped', 'mode should default to Stop')
equal(button.options.map(({ label }) => label).join(','), 'Stop,Leader,Follower')
await button.callback('leader')
await new Promise((resolve) => Timer.set(resolve, 130))
equal(sent[0].type, 'pose', 'leader should broadcast its neck pose')
equal(sent[0].payload.y, rotation.y)
equal(sent[0].payload.p, rotation.p)
equal(sent[0].payload.r, 0, 'neck synchronization should omit roll')
equal(sent[1].type, 'text', 'leader should broadcast a greeting')
equal(typeof sent[1].payload.text, 'string')
sample = -0.3
await new Promise((resolve) => Timer.set(resolve, 130))
equal(sent[2].payload.y, -0.3, 'leader should read the current pose on each tick')

await button.callback('stopped')
equal(closeCount, 1, 'Stop should close the radio session')
const sentCount = sent.length
await new Promise((resolve) => Timer.set(resolve, 130))
equal(sent.length, sentCount, 'Stop should cancel scheduled broadcasts')
await mod.onClose()
equal(closeCount, 1, 'disposal should not close the stopped session again')

trace('@@STACKCHAN_TEST:PASS@@\n')
