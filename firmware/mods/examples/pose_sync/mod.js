import { defineMod } from 'mod-kit'
import { neckRotation } from 'pose-sync-pose'
import { extractReceivedText } from 'pose-sync-text'
import Timer from 'timer'

const SERVICE = 'tech.stackchan.examples.pose-sync'
const POSE_TYPE = 'pose'
const GREETING_TYPE = 'text'
const POSE_INTERVAL_MS = 100
const GREETING_TICKS = 30
const OPTIONS = [
  { value: 'stopped', label: 'Stop' },
  { value: 'leader', label: 'Leader' },
  { value: 'follower', label: 'Follower' },
]

function lead(context, session, isActive) {
  let busy = false
  let warmedUp = false
  let ticksUntilGreeting = 0
  const send = async () => {
    if (busy || !isActive()) return
    busy = true
    try {
      await context.motion.refreshPose()
      if (!isActive()) return
      if (!warmedUp) {
        warmedUp = true
        return
      }
      const rotation = neckRotation(context.motion.pose.body.rotation)
      if (rotation) await session.broadcast(POSE_TYPE, rotation)
      if (isActive() && ticksUntilGreeting-- === 0) {
        ticksUntilGreeting = GREETING_TICKS - 1
        await session.broadcast(GREETING_TYPE, { text: 'Hello from the pose leader!' })
      }
    } catch (error) {
      if (isActive()) context.log.warn(`[pose-sync] broadcast failed: ${String(error)}`)
    } finally {
      busy = false
    }
  }
  const timer = Timer.repeat(send, POSE_INTERVAL_MS)
  void send()
  return () => Timer.clear(timer)
}

function follow(context, session, isActive, showStatus) {
  let pendingPose
  let moving = false
  const move = async () => {
    if (moving || !pendingPose || !isActive()) return
    const rotation = pendingPose
    pendingPose = undefined
    moving = true
    try {
      const result = await context.motion.setPose({ rotation }, POSE_INTERVAL_MS / 1000)
      if (!result.ok && isActive()) context.log.warn(`[pose-sync] ${result.error.message}`)
    } catch (error) {
      if (isActive()) context.log.warn(`[pose-sync] motion failed: ${String(error)}`)
    } finally {
      moving = false
      if (pendingPose && isActive()) void move()
    }
  }
  session.subscribe(POSE_TYPE, ({ payload }) => {
    if (!isActive()) return
    const rotation = neckRotation(payload)
    if (!rotation) return
    pendingPose = rotation
    void move()
  })
  session.subscribe(GREETING_TYPE, ({ payload }) => {
    if (!isActive()) return
    const text = extractReceivedText(payload)
    if (text) showStatus(text)
  })
}

export default defineMod({
  setup(context) {
    const localPeer = context.connectivity?.localPeer
    if (!localPeer || !context.motion) {
      const message = 'Pose Syncにはローカル通信とモーションが必要です'
      context.log.warn(message)
      context.ui.showBalloon(message)
      return
    }

    let balloon
    let activeSession
    let stopLeader
    let holdsTorque = false
    let revision = 0
    let transition = Promise.resolve()

    function showStatus(message) {
      balloon?.[Symbol.dispose]()
      balloon = context.ui.showBalloon(message)
    }

    function stop() {
      revision += 1
      stopLeader?.()
      stopLeader = undefined
      activeSession?.close()
      activeSession = undefined
      if (holdsTorque && !context.lifecycle.closed) {
        transition = transition.then(async () => {
          if (!holdsTorque || context.lifecycle.closed) return
          try {
            const result = await context.motion.setTorque(false)
            if (result.ok) holdsTorque = false
            else if (!context.lifecycle.closed) context.log.warn(`[pose-sync] ${result.error.message}`)
          } catch (error) {
            if (!context.lifecycle.closed) context.log.warn(`[pose-sync] torque release failed: ${String(error)}`)
          }
        })
      }
      if (!context.lifecycle.closed) balloon?.[Symbol.dispose]()
      balloon = undefined
    }

    context.lifecycle.onClose(stop)
    context.ui.drawer.addDrawerButton({
      key: 'pose-sync:mode',
      label: 'Pose Sync',
      kind: 'choice',
      value: 'stopped',
      options: OPTIONS,
      callback(mode) {
        if (context.lifecycle.closed || !OPTIONS.some(({ value }) => value === mode)) return
        stop()
        const selectedRevision = revision
        const isActive = () => selectedRevision === revision && !context.lifecycle.closed
        if (mode === 'stopped') {
          showStatus('Pose Sync: Stop')
          return transition
        }

        transition = transition
          .then(async () => {
            if (!isActive()) return
            if (mode === 'leader') {
              if (holdsTorque) throw new Error('torque release failed; cannot start Leader mode')
              if (typeof context.motion.refreshPose !== 'function') {
                throw new Error('Leader mode requires motion.refreshPose')
              }
            }
            const opened = await localPeer.open({ service: SERVICE, displayName: `pose-sync-${mode}` })
            if (!opened.ok) throw new Error(opened.error.message)
            const session = opened.value
            if (!isActive()) {
              session.close()
              return
            }
            activeSession = session
            if (mode === 'leader') {
              stopLeader = lead(context, session, isActive)
              showStatus('Pose Sync: Leader')
            } else {
              holdsTorque = true
              const torque = await context.motion.setTorque(true)
              if (!isActive()) return
              if (!torque.ok) throw new Error(torque.error.message)
              follow(context, session, isActive, showStatus)
              showStatus('Pose Sync: Follower')
            }
          })
          .catch((error) => {
            if (!isActive()) return
            stop()
            context.log.warn(`[pose-sync] startup failed: ${String(error)}`)
            showStatus('Pose Syncを開始できませんでした')
          })
        return transition
      },
    })
  },
})
