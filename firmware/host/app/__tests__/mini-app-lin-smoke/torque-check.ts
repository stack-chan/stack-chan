import type { BorrowedAudioBuffer } from 'audio-buffer'
import type { MotionCompletion } from 'motion-controller'
import { StackchanRuntimeContext } from 'runtime-context'

type ContextParams = ConstructorParameters<typeof StackchanRuntimeContext>[0]

function assert(condition: unknown, message: string): asserts condition {
  if (!condition) throw new Error(`[MiniApp Lin Smoke] ${message}`)
}

async function checkExplicitOwner(delayedEnable: boolean, rejectRelease: boolean) {
  const calls: boolean[] = []
  const enabling = Promise.withResolvers<MotionCompletion>()
  const releasing = Promise.withResolvers<MotionCompletion>()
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
        assert(callback, 'torque test requires driver acknowledgments')
        if (on) enabling.resolve(callback)
        else releasing.resolve(callback)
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
  const acknowledgeEnable = await enabling.promise
  if (!delayedEnable) {
    acknowledgeEnable()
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
    acknowledgeEnable()
    await enable
  }
  let didClose = false
  void closing.then(() => {
    didClose = true
  })
  const acknowledgeRelease = await releasing.promise
  assert(calls.join() === 'true,false' && !didClose, 'unowned explicit torque must be acknowledged off before close')
  acknowledgeRelease(rejectRelease ? new Error('torque-off rejected') : undefined)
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
    await checkSceneWaitsForExplicitTorque(false)
    await checkSceneWaitsForExplicitTorque(true)
    await checkOperationFailures()
    await checkCanceledRestore()
    await checkSceneShutdown(false, false)
    await checkSceneShutdown(false, true)
    await checkSceneShutdown(true, false)
    await checkSceneShutdown(true, true)
    await checkSceneShutdown(false, false, true)
    await checkSceneShutdown(false, true, true)
    await checkPendingTemporaryMotion(false)
    await checkPendingTemporaryMotion(true)
    await checkImmediateTemporaryMotionClose()
    await checkBusyBufferPlayback()
    await checkUnformattableErrors(Object.create(null))
    await checkUnformattableErrors(
      Object.defineProperty(new Error(), 'message', {
        get() {
          throw new Error('message getter failed')
        },
      }),
    )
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
    ...[undefined, 42, { ok: true }, { ok: false }].map(
      (value) => (async () => value) as unknown as Parameters<typeof context.motion.withTemporaryTorque>[0],
    ),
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

function createTestContext(overrides: Partial<ContextParams>) {
  return new StackchanRuntimeContext({
    ui: { isFaceForeground: false, showFace() {} } as ContextParams['ui'],
    speechPlayback: { stream() {} },
    createVoiceRuntime() {
      throw new Error('native voice runtime is unused')
    },
    driver: {
      setTorque(_on, done) {
        done?.()
      },
      applyRotation() {
        throw new Error('no move expected')
      },
      getRotation() {
        throw new Error('gaze is unused')
      },
    },
    ...overrides,
  })
}

async function checkPendingTemporaryMotion(rejectRelease: boolean) {
  const calls: boolean[] = []
  let release: MotionCompletion | undefined
  const context = createTestContext({
    driver: {
      setTorque(on, done) {
        calls.push(on)
        if (on) done?.()
        else release = done
      },
      applyRotation() {
        throw new Error('no move expected')
      },
      getRotation() {
        throw new Error('gaze is unused')
      },
    },
  })
  const callback = Promise.withResolvers<{ ok: true; value: undefined }>()
  const motion = context.motion.withTemporaryTorque(() => callback.promise)
  assert(calls.join() === 'true', 'temporary motion must have acquired torque before shutdown')
  const closing = context.lifecycle.close()
  let didClose = false
  void closing.then(() => {
    didClose = true
  })
  for (let turn = 0; turn < 16; turn++) await Promise.resolve()
  assert(calls.join() === 'true,false' && release && !didClose, 'close must wait for temporary torque-off')
  release(rejectRelease ? new Error('temporary torque-off rejected') : undefined)
  const closed = await closing
  if (rejectRelease) {
    assert(closed.ok === false && closed.error.code === 'lifecycle-failed', 'failed temporary release must fail close')
  } else {
    assert(closed.ok, 'acknowledged temporary release must complete close')
  }
  const result = await motion
  assert(result.ok === false && result.error.code === 'motion-failed', 'shutdown must settle the canceled motion')
  callback.resolve({ ok: true, value: undefined })
  await callback.promise
  assert(calls.join() === 'true,false', 'late callback completion must not change torque')
}

async function checkImmediateTemporaryMotionClose() {
  const failure = new Error('temporary torque-off rejected')
  const context = createTestContext({
    driver: {
      setTorque(on, done) {
        done?.(on ? undefined : failure)
      },
      applyRotation() {
        throw new Error('no move expected')
      },
      getRotation() {
        throw new Error('gaze is unused')
      },
    },
  })
  const callback = Promise.resolve({ ok: true as const, value: undefined })
  const motion = context.motion.withTemporaryTorque(() => callback)
  const closing = context.lifecycle.close()
  const result = await motion
  assert(result.ok === false && result.error.message.includes(failure.message), 'motion must report failed torque-off')
  const closed = await closing
  assert(
    closed.ok === false && closed.error.code === 'lifecycle-failed' && closed.error.message === failure.message,
    'immediate close must report failed torque-off',
  )
}

async function checkBusyBufferPlayback() {
  let lease: (() => void) | Promise<() => void> | undefined
  let plays = 0
  const context = createTestContext({
    speaker: {
      volume: 0.5,
      async tone() {},
      async play() {
        plays++
        return true
      },
    },
    createVoiceRuntime(acquireExclusive) {
      lease = acquireExclusive('conversation')
      return {} as ReturnType<ContextParams['createVoiceRuntime']>
    },
  })
  void context.audio.speaker
  const release = await lease
  assert(release, 'conversation must acquire audio')
  const buffer = new ArrayBuffer(2) as BorrowedAudioBuffer
  const busy = await context.audio.playAudio(buffer)
  assert(busy.ok === false && busy.error.code === 'audio-busy', 'busy buffer playback must report audio-busy')
  release()
  assert((await context.audio.playAudio(buffer)).ok && plays === 1, 'playback must reach the speaker after release')
  assert((await context.lifecycle.close()).ok, 'audio test context must close')
}

async function checkUnformattableErrors(cause: unknown) {
  const fail = () => {
    throw cause
  }
  const context = createTestContext({
    closeHandlers: [fail],
    remoteConversationSession: {
      state: 'standby',
      transportState: 'ready',
      activationState: 'inactive',
      activate: fail,
      deactivate: fail,
      requestStart: fail,
      requestStop: fail,
      subscribe: () => () => {},
      subscribeTransport: () => () => {},
    },
  })
  const remote = context.conversation.remoteSession
  const started = remote?.requestStart()
  assert(
    started?.ok === false &&
      started.error.code === 'conversation-failed' &&
      started.error.message === 'conversation operation failed',
    'remote throws must return an Err with the fallback message',
  )
  const closing = context.lifecycle.close()
  const closed = await closing
  assert(
    closed.ok === false &&
      closed.error.code === 'lifecycle-failed' &&
      closed.error.message === 'context shutdown failed',
    'cleanup throws must resolve to an Err with the fallback message',
  )
  assert(context.lifecycle.close() === closing, 'close must cache the settled Result promise')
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
  await Promise.resolve()
  assert(calls.join() === 'true,false', 'explicit enable must wait for temporary release')
  const closing = context.lifecycle.close()
  release?.()
  const [, request] = await Promise.all([move, queued])
  assert(request.ok === false && request.error.code === 'motion-failed', 'canceled enable must report failure')
  assert((await closing).ok, 'pending restore must not block close')
  assert(calls.join() === 'true,false', 'the same acknowledged off must satisfy shutdown without restoring torque')
}

async function checkSceneShutdown(delayedEnable: boolean, rejectRelease: boolean, synchronousRelease = false) {
  const calls: boolean[] = []
  const releaseError = rejectRelease ? new Error('scene torque-off rejected') : undefined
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
          if (synchronousRelease) callback?.(releaseError)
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
  const start = scene.value.start()
  await enabling
  if (!delayedEnable) {
    enabled?.()
    const started = await Promise.race([start, releasing.then(() => undefined)])
    assert(started?.ok, 'scene must apply its first pose without releasing torque')
    assert(calls.join() === 'true', 'held scene must keep torque on until shutdown')
  }

  const closing = context.lifecycle.close()
  if (delayedEnable) enabled?.()
  await releasing
  assert(calls.join() === 'true,false', 'shutdown requests exactly one OFF with no restore')
  assert(moves === (delayedEnable ? 0 : 1), 'closing does not apply any new neck pose')
  if (!synchronousRelease) released?.(releaseError)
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
    const playback = await start
    assert(
      playback.ok === false && playback.error.code === (rejectRelease ? 'output-failed' : 'closed'),
      'pending playback reports closed or the actual off failure',
    )
  }
  assert(calls.join() === 'true,false', 'finished shutdown did not retry OFF or turn torque back on')
}

async function checkSceneWaitsForExplicitTorque(rejectEnable: boolean) {
  const enables: MotionCompletion[] = []
  let moves = 0
  const context = createTestContext({
    driver: {
      setTorque(on, done) {
        if (on && done) enables.push(done)
        else done?.()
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
  const explicit = context.motion.setTorque(true)
  await Promise.resolve()
  const scene = context.scene.create({ neck: { yaw: 0.1, pitch: 0.2 } })
  assert(scene.ok, 'create a scene while explicit enable is pending')
  const start = scene.value.start()
  for (let turn = 0; turn < 16; turn++) await Promise.resolve()
  assert(moves === 0, 'scene must wait for explicit torque acknowledgment')
  const failure = new Error('explicit enable rejected')
  const acknowledge = enables.shift()
  assert(acknowledge, 'explicit enable reached the driver')
  acknowledge(rejectEnable ? failure : undefined)
  assert((await explicit).ok === !rejectEnable, 'explicit enable reports the driver result')
  const result = await start
  if (rejectEnable) {
    assert(
      result.ok === false && result.error.code === 'output-failed' && result.error.cause === failure,
      'scene reports the enable failure',
    )
    assert(Number(moves) === 0, 'rejected torque enable cannot send a rotation')
    const retry = scene.value.start()
    for (let turn = 0; turn < 16; turn++) await Promise.resolve()
    const confirmRetry = enables.shift()
    assert(confirmRetry && Number(moves) === 0, 'retry must acquire fresh torque before moving')
    confirmRetry()
    assert((await retry).ok && Number(moves) === 1, 'retry moves after its own enable is acknowledged')
  } else {
    assert(result.ok && Number(moves) === 1, 'acknowledged torque lets the scene move')
  }
  assert((await context.lifecycle.close()).ok, 'context releases explicit torque')
}
