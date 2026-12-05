import type { MotionCompletion } from 'motion-controller'
import { StackchanRuntimeContext } from 'runtime-context'

function assert(condition: unknown, message: string): asserts condition {
  if (!condition) throw new Error(`[MiniApp Lin Smoke] ${message}`)
}

async function checkExplicitOwner(delayedEnable: boolean, rejectRelease: boolean) {
  const calls: boolean[] = []
  const replies: MotionCompletion[] = []
  const rotation = { y: 0, p: 0, r: 0 }
  const pose = { position: { x: 0, y: 0, z: 0 }, rotation }
  let moves = 0
  const context = new StackchanRuntimeContext({
    ui: { isFaceForeground: false, showFace() {} } as ConstructorParameters<typeof StackchanRuntimeContext>[0]['ui'],
    speechPlayback: { stream() {} },
    createVoiceRuntime() {
      throw new Error('audio is unused')
    },
    driver: {
      setTorque(on, callback) {
        calls.push(on)
        if (callback) replies.push(callback)
      },
      applyRotation(_rotation, _duration, callback) {
        moves++
        callback?.()
      },
      getRotation(callback) {
        callback({ success: true, value: rotation })
      },
    },
  })
  const enable = context.motion.setTorque(true)
  if (!delayedEnable) {
    replies.shift()?.()
    assert((await enable).ok, 'servo test must acquire torque')
    assert((await context.motion.setPose(pose)).ok, 'servo test must start its first pose')
  }

  const closing = context.lifecycle.close()
  const stale = await context.motion.setPose(pose)
  assert(!stale.ok, 'closed context must reject the drawer test’s next pose')
  context.motion.lookAt([1, 2, 3])
  assert(moves === (delayedEnable ? 0 : 1), 'closing must not start new poses or gaze')
  if (delayedEnable) {
    assert(calls.join() === 'true', 'shutdown must wait for in-flight torque enable')
    replies.shift()?.()
    await enable
  }
  let didClose = false
  void closing.then(() => {
    didClose = true
  })
  for (let turn = 0; turn < 16 && !didClose && calls.length < 2; turn++) await Promise.resolve()
  assert(calls.join() === 'true,false' && !didClose, 'unowned explicit torque must be acknowledged off before close')
  replies.shift()?.(rejectRelease ? new Error('torque-off rejected') : undefined)
  const result = await closing
  if (rejectRelease) {
    assert(
      result.ok === false && result.error.message.includes('torque-off rejected'),
      'failed torque release must fail close',
    )
  } else {
    assert(result.ok, 'successful torque release must complete close')
  }
}

export async function checkTorqueShutdown(exerciseFailures = false) {
  await checkExplicitOwner(false, false)
  await checkExplicitOwner(true, exerciseFailures)
  if (exerciseFailures) {
    await checkOperationFailures()
    await checkCanceledRestore()
    await checkSceneShutdown(false, false)
    await checkSceneShutdown(false, true)
    await checkSceneShutdown(true, false)
    await checkSceneShutdown(true, true)
  }
}

async function checkOperationFailures() {
  const calls: boolean[] = []
  const context = new StackchanRuntimeContext({
    ui: { isFaceForeground: false, showFace() {} } as ConstructorParameters<typeof StackchanRuntimeContext>[0]['ui'],
    speechPlayback: {
      stream(_text, _volume, done) {
        done?.(Object.create(null))
      },
      streamKoe(_koe, _volume, done) {
        done?.(Object.create(null))
      },
    },
    createVoiceRuntime() {
      throw new Error('native voice runtime is unused')
    },
    driver: {
      setTorque(on, done) {
        calls.push(on)
        done?.()
      },
      applyRotation() {
        throw new Error('no move expected')
      },
      getRotation() {
        throw new Error('gaze is unused')
      },
    },
  })
  for (const move of [
    () => {
      throw new Error('sync move rejected')
    },
    () => {
      throw null
    },
    () => Promise.reject(null),
    () => Promise.reject(Object.create(null)),
    async () => {
      throw undefined
    },
  ]) {
    calls.length = 0
    const result = await context.motion.withTemporaryTorque(move)
    assert(result.ok === false && result.error.code === 'motion-failed', 'move failure must remain an Err')
    assert(calls.join() === 'true,false', 'every failed move must acknowledge torque off')
  }
  const speech = await context.audio.say('message')
  const singing = await context.audio.sing('note')
  assert(speech.ok === false && speech.error.code === 'audio-failed', 'speech failure must remain an Err')
  assert(singing.ok === false && singing.error.code === 'audio-failed', 'singing failure must remain an Err')
  assert((await context.lifecycle.close()).ok, 'failed operations must not leave context ownership stuck')
}

async function checkCanceledRestore() {
  const calls: boolean[] = []
  let release: MotionCompletion | undefined
  let notify = () => {}
  const offRequested = new Promise<void>((resolve) => {
    notify = resolve
  })
  const context = new StackchanRuntimeContext({
    ui: { isFaceForeground: false, showFace() {} } as ConstructorParameters<typeof StackchanRuntimeContext>[0]['ui'],
    speechPlayback: { stream() {} },
    createVoiceRuntime() {
      throw new Error('audio is unused')
    },
    driver: {
      setTorque(on, complete) {
        calls.push(on)
        if (calls.length === 2) {
          release = complete
          notify()
        } else {
          complete?.()
        }
      },
      applyRotation() {
        throw new Error('no move expected')
      },
      getRotation() {
        throw new Error('gaze is unused')
      },
    },
  })
  const move = context.motion.withTemporaryTorque(async () => ({ ok: true, value: undefined }))
  await offRequested
  const queued = context.motion.setTorque(true)
  assert(calls.join() === 'true,false', 'explicit enable must wait for temporary release')
  const closing = context.lifecycle.close()
  release?.()
  const [, request] = await Promise.all([move, queued])
  assert(request.ok === false && request.error.code === 'motion-failed', 'canceled enable must report failure')
  assert((await closing).ok, 'pending restore must not block close')
  assert(calls.join() === 'true,false', 'the same acknowledged off must satisfy shutdown without restoring torque')
}

async function checkSceneShutdown(delayedEnable: boolean, rejectRelease: boolean) {
  const calls: boolean[] = []
  let moves = 0
  let enabled: MotionCompletion | undefined
  let released: MotionCompletion | undefined
  let notifyEnable = () => {}
  let notifyRelease = () => {}
  const enabling = new Promise<void>((resolve) => {
    notifyEnable = resolve
  })
  const releasing = new Promise<void>((resolve) => {
    notifyRelease = resolve
  })
  const context = new StackchanRuntimeContext({
    ui: { isFaceForeground: false, showFace() {} } as ConstructorParameters<typeof StackchanRuntimeContext>[0]['ui'],
    speechPlayback: { stream() {} },
    createVoiceRuntime() {
      throw new Error('audio is unused')
    },
    driver: {
      setTorque(on, callback) {
        calls.push(on)
        if (on) {
          enabled = callback
          notifyEnable()
        } else {
          released = callback
          notifyRelease()
        }
      },
      applyRotation(_rotation, _duration, done) {
        moves++
        done?.()
      },
      getRotation() {
        throw new Error('gaze is unused')
      },
    },
  })
  const scene = context.scene.create({ neck: { yaw: 0.1, pitch: 0.2 } })
  assert(scene.ok, 'create a neck scene in the real context')
  const play = scene.value.play()
  await enabling
  if (!delayedEnable) {
    enabled?.()
    assert((await play).ok, 'scene must own its neck and have applied its first pose')
  }

  const closing = context.lifecycle.close()
  if (delayedEnable) enabled?.()
  await releasing
  assert(calls.join() === 'true,false', 'shutdown requests exactly one OFF with no restore')
  assert(moves === (delayedEnable ? 0 : 1), 'closing does not apply any new neck pose')
  released?.(rejectRelease ? new Error('scene torque-off rejected') : undefined)
  const result = await closing
  if (rejectRelease) {
    assert(
      result.ok === false && result.error.message.includes('scene torque-off rejected'),
      'real torque-off failure is visible',
    )
  } else {
    assert(result.ok, 'intentional shutdown of a healthy scene is not ownership loss')
  }
  if (delayedEnable) {
    const playback = await play
    assert(
      playback.ok === false && playback.error.kind === (rejectRelease ? 'output-failed' : 'closed'),
      'pending playback reports closed or the actual off failure',
    )
  }
  assert(calls.join() === 'true,false', 'finished shutdown did not retry OFF or turn torque back on')
}
