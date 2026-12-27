import type { StackchanContext } from 'capabilities'
import { runMiniAppSmoke } from 'mini-app-smoke-behavior'
import Modules from 'modules'
import Timer from 'timer'

type SmokeContext = Parameters<typeof runMiniAppSmoke>[0] & {
  lifecycle: StackchanContext['lifecycle']
  audio: StackchanContext['audio']
  motion: StackchanContext['motion']
  scene: StackchanContext['scene']
}

let closeGate: Promise<void> | undefined
let closeCount = 0
let closingContext: SmokeContext | undefined
let reentrantClose: ReturnType<StackchanContext['lifecycle']['close']> | undefined

function assert(condition: unknown, message: string): asserts condition {
  if (!condition) throw new Error(`[MiniApp Lin Smoke] ${message}`)
}

async function checkMotionOwnership(motion: SmokeContext['motion']) {
  assert(motion.withTemporaryTorque, 'temporary torque must be available')
  const pose = {
    position: { x: 0, y: 0, z: 0 },
    rotation: { y: 0, p: 0, r: 0 },
  }
  let entered = () => {}
  const started = new Promise<void>((resolve) => {
    entered = resolve
  })
  let continueMove = () => {}
  const gate = new Promise<void>((resolve) => {
    continueMove = resolve
  })
  const move = motion.withTemporaryTorque(async (setPose) => {
    entered()
    await gate
    const stale = await setPose(pose)
    assert(stale.ok === false && stale.error.code === 'motion-failed', 'a stale pose must fail')
    return { ok: true, value: undefined }
  })
  await started
  const busy = await motion.withTemporaryTorque(async () => {
    throw new Error('a competing motion must not run')
  })
  assert(busy.ok === false && busy.error.message.includes('already owned'), 'a competing action must fail')
  const superseding = await motion.setPose(pose)
  assert(superseding.ok, 'a direct pose must be able to supersede a temporary action')
  continueMove()
  const outcome = await move
  assert(
    outcome.ok === false && outcome.error.message.includes('superseded'),
    'the full action must fail even if the caller ignores the stale pose result',
  )
}

const behavior = {
  onLaunch() {
    trace('[MiniApp Lin Smoke] combined archive MOD loaded\n')
    return true
  },
  async onContextCreated(context: SmokeContext) {
    for (const key of ['say', 'setPose', 'button', 'drawer', 'showBalloon']) {
      assert(!(key in context), `flat API must not exist at runtime: ${key}`)
    }
    await checkMotionOwnership(context.motion)
    const torque = Modules.importNow<{ checkTorqueShutdown(): Promise<void> }>('mini-app-torque-check', true)
    await torque.checkTorqueShutdown()
    await runMiniAppSmoke(context)
    let releaseClose: () => void = () => {}
    closeGate = new Promise((resolve) => {
      releaseClose = resolve
    })
    const acquired = await context.motion.setTorque(true)
    assert(acquired.ok, 'the MOD must be able to acquire torque before close')
    closingContext = context
    const first = context.lifecycle.close()
    const second = context.lifecycle.close()
    assert(first === second, 'concurrent context close must share its completion')
    let firstFinished = false
    let secondFinished = false
    void first.then(() => {
      firstFinished = true
    })
    void second.then(() => {
      secondFinished = true
    })
    await new Promise<void>((resolve) => Timer.set(() => resolve(), 10))
    assert(closeCount === 1, 'real context must invoke its MOD cleanup once')
    assert(reentrantClose === first, 'cleanup reentry must wait for the same resource release')
    assert(!firstFinished && !secondFinished, 'every close caller must wait for MOD resource release')
    releaseClose()
    const outcomes = await Promise.all([first, second])
    assert(
      outcomes.every((result) => result.ok),
      'the public close result must report successful release',
    )
    assert(firstFinished && secondFinished, 'resource release must complete every close caller')
    assert(context.lifecycle.close() === first, 'closed context must retain the same completion')
    assert(closeCount === 1, 'repeated close must not release the MOD resource twice')
    const released = await context.motion.setTorque(false)
    assert(
      released.ok === false && released.error.code === 'context-closed',
      'completed close must reject torque calls',
    )
    const scene = context.scene.create({})
    assert(scene.ok === false && scene.error.code === 'closed', 'first access to Scene after close must not start it')
    const spoken = await context.audio.say('not played after close')
    assert(spoken.ok === false && spoken.error.code === 'context-closed', 'closed audio must return an error')
    trace('[MiniApp Lin Smoke] context cleanup ok\n')
  },
  async onClose() {
    const context = closingContext
    if (context) {
      reentrantClose = context.lifecycle.close()
      const enable = await context.motion.setTorque(true)
      assert(enable.ok === false && enable.error.code === 'context-closed', 'cleanup must not acquire torque')
      const release = await context.motion.setTorque(false)
      assert(release.ok, 'MOD cleanup must be able to release existing torque')
    }
    closeCount++
    await closeGate
  },
}

export default behavior
