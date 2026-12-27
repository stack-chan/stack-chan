import mod from 'mod'
import { equal } from 'testing/assert'

let openOptions
let button
let closeCount = 0
let removeButtonCount = 0
let resolveOpen
const subscribers = new Map()
const balloons = []
const poses = []
const torqueChanges = []
const session = {
  subscribe(type, handler) {
    subscribers.set(type, handler)
    return () => subscribers.delete(type)
  },
  close() {
    closeCount += 1
  },
}

mod.onContextCreated({
  connectivity: {
    localPeer: {
      open(options) {
        openOptions = options
        return new Promise((resolve) => {
          resolveOpen = resolve
        })
      },
    },
  },
  motion: {
    refreshPose() {},
    async setTorque(enabled) {
      torqueChanges.push(enabled)
      return { ok: true }
    },
    async setPose(pose, time) {
      poses.push({ pose, time })
      return { ok: true }
    },
  },
  ui: {
    drawer: {
      addDrawerButton(value) {
        button = value
        return { [Symbol.dispose]: () => removeButtonCount++ }
      },
    },
    showBalloon(text) {
      balloons.push(text)
    },
  },
})

const firstOpen = button.callback('leader')
await Promise.resolve()
const followerOpen = button.callback('follower')
resolveOpen({ ok: true, value: { ...session } })
await firstOpen
equal(closeCount, 1, 'mode switch should close a stale opening session')
equal(openOptions.displayName, 'pose-sync-follower')
resolveOpen({ ok: true, value: { ...session } })
await followerOpen
equal(torqueChanges.join(), 'true', 'follower should enable torque')

subscribers.get('pose')({ payload: { y: 0.4, p: -0.2, r: 1 } })
equal(poses.length, 1, 'follower should apply received pose')
equal(poses[0].pose.rotation.y, 0.4)
equal(poses[0].pose.rotation.p, -0.2)
equal(poses[0].pose.rotation.r, 0)
equal(poses[0].time, 0.1)
subscribers.get('pose')({ payload: { y: '0.4', p: -0.2 } })
equal(poses.length, 1, 'follower should ignore malformed angles')

subscribers.get('text')({ payload: { text: 'hello\nworld 7\u202e' } })
equal(balloons.at(-1), 'hello world 7', 'follower should display sanitized greetings')
const balloonCount = balloons.length
subscribers.get('text')({ payload: { text: 8 } })
equal(balloons.length, balloonCount, 'follower should ignore malformed greetings')

await mod.onClose()
equal(subscribers.size, 0, 'disposal should unsubscribe all message handlers')
equal(closeCount, 2, 'disposal should close the follower session')
equal(torqueChanges.join(), 'true,false', 'disposal should release follower torque')
equal(removeButtonCount, 1, 'disposal should remove the Drawer control')

trace('@@STACKCHAN_TEST:PASS@@\n')
