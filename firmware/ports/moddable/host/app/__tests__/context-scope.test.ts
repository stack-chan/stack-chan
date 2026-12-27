import assert from 'node:assert/strict'
import { registerHooks } from 'node:module'
import { test } from 'node:test'
import type { Scene, SceneFactory } from 'stackchan/scene'
import Timer from '../../modules/testing/fakes/timer.js'
import type { ModCameraCapability, StackchanContext } from '../capabilities.js'

const aliases = new Map([
  ['imu-motion', '../../modules/input/imu-motion.js'],
  ['input-event', '../../modules/input/input-event.js'],
  ['time', '../../modules/testing/fakes/time.js'],
  ['timer', '../../modules/testing/fakes/timer.js'],
  ['effects/emoticon-keys', '../../modules/ui/components/effects/emoticon-keys.js'],
  ['stackchan/voice/scope', '../../modules/voice/scope.js'],
  ['stackchan-result', '../../modules/util/result.js'],
])
const hooks = registerHooks({
  resolve(specifier, context, next) {
    const path = aliases.get(specifier)
    return path ? { url: new URL(path, import.meta.url).href, shortCircuit: true } : next(specifier, context)
  },
})
const { createScopedContext } = await import('../context-scope.js')
const { createSceneRuntime } = await import('../../modules/scene/scene.js')
const { default: IMU } = await import('../../modules/input/imu.js')
hooks.deregister()

test('completed scoped scenes detach and restarted scenes are cleaned up', async () => {
  const stops: number[] = []
  let created = 0
  const scene: SceneFactory = {
    create() {
      const id = created++
      let status: Scene['status'] = 'idle'
      const success = { ok: true, value: undefined } as const
      const start = async () => {
        await Promise.resolve()
        status = 'playing'
        return success
      }
      return {
        ok: true,
        value: {
          get status() {
            return status
          },
          positionMs: 0,
          lastError: undefined,
          start,
          seekTo: start,
          pause: async () => success,
          async play() {
            status = 'finished'
            return success
          },
          async stop() {
            status = 'idle'
            stops.push(id)
            return success
          },
        },
      }
    },
  }
  const scope = createScopedContext({ scene } as StackchanContext)
  const idle = scope.scene.create({})
  const completed = scope.scene.create({})
  const restarted = scope.scene.create({})
  const restartedBeforePlaybackSettled = scope.scene.create({})
  assert.ok(idle.ok && completed.ok && restarted.ok && restartedBeforePlaybackSettled.ok)
  assert.ok((await completed.value.play()).ok)
  assert.ok((await restarted.value.play()).ok)
  assert.ok((await restarted.value.start()).ok)

  const playing = restartedBeforePlaybackSettled.value.play()
  const restarting = restartedBeforePlaybackSettled.value.start()
  assert.ok((await playing).ok)
  assert.ok((await restarting).ok)

  assert.ok((await scope.lifecycle.close()).ok)
  assert.deepEqual(stops, [3, 2])
})

test('an open that rejects after scope teardown reports context closure', async () => {
  const opening = Promise.withResolvers<never>()
  const camera: ModCameraCapability = { open: () => opening.promise }
  const scope = createScopedContext({ camera } as StackchanContext)
  assert.ok(scope.camera)
  const opened = scope.camera.open()
  assert.ok((await scope.lifecycle.close()).ok)
  opening.reject(new Error('Permission denied'))
  const result = await opened
  assert.equal(result.ok, false)
  if (result.ok === false) assert.equal(result.error.code, 'context-closed')
})

test('scenes launched with start detach on natural completion and reattach on restart', async () => {
  let now = 0
  let tick: () => void = () => assert.fail('missing scene timer')
  const releases: string[] = []
  const scene = createSceneRuntime(
    {
      acquire: () => ({
        present() {},
        close(reason) {
          releases.push(reason)
        },
      }),
    },
    {
      now: () => now,
      schedule(_delay, callback) {
        tick = callback
        return () => {}
      },
    },
  )
  const scope = createScopedContext({ scene } as unknown as StackchanContext)
  const source = { durationMs: 10, cues: [{ atMs: 0, frame: { expression: 3 } }] } as const
  const completed = scope.scene.create(source)
  const restarted = scope.scene.create(source)
  assert.ok(completed.ok && restarted.ok)
  for (const handle of [completed.value, restarted.value]) {
    assert.ok((await handle.start()).ok)
    assert.equal(handle.status, 'playing')
    now += 10
    tick()
    await new Promise<void>((resolve) => setImmediate(resolve))
    assert.equal(handle.status, 'finished')
  }

  assert.ok((await restarted.value.start()).ok)
  assert.ok((await scope.lifecycle.close()).ok)
  assert.equal(completed.value.status, 'finished')
  assert.equal(restarted.value.status, 'idle')
  assert.deepEqual(releases, ['finished', 'finished', 'interrupted'])
})

test('failed scene starts and plays detach cleanup while the active scene remains owned', async () => {
  const success = { ok: true, value: undefined } as const
  const busy = { ok: false, error: { code: 'busy' } } as const
  const stops: number[] = []
  let created = 0
  const scene: SceneFactory = {
    create() {
      const id = created++
      return {
        ok: true,
        value: {
          status: id === 0 ? 'playing' : 'idle',
          positionMs: 0,
          lastError: undefined,
          start: async () => (id === 0 ? success : busy),
          seekTo: async () => success,
          pause: async () => success,
          async play() {
            if (id === 1) return busy
            throw new Error('Playback failed')
          },
          async stop() {
            stops.push(id)
            return success
          },
        },
      }
    },
  }
  const scope = createScopedContext({ scene } as StackchanContext)
  const active = scope.scene.create({})
  const busyStart = scope.scene.create({})
  const rejectedPlay = scope.scene.create({})
  assert.ok(active.ok && busyStart.ok && rejectedPlay.ok)
  assert.ok((await active.value.start()).ok)
  assert.deepEqual(await busyStart.value.play(), busy)
  assert.deepEqual(await busyStart.value.start(), busy)
  await assert.rejects(rejectedPlay.value.play(), /Playback failed/)
  await assert.rejects(active.value.play(), /Playback failed/)
  assert.ok((await scope.lifecycle.close()).ok)
  assert.deepEqual(stops, [0])
})

test('scoped torque releases on request and teardown while preserving a replacement hold', async () => {
  const writes: boolean[] = []
  const base = {
    motion: {
      async setTorque(enabled: boolean) {
        writes.push(enabled)
        return { ok: true, value: undefined }
      },
    },
  } as StackchanContext
  const departing = createScopedContext(base)
  const replacement = createScopedContext(base)
  assert.ok((await departing.motion.setTorque(true)).ok)
  assert.ok((await departing.motion.setTorque(false)).ok)
  assert.deepEqual(writes, [true, false])
  assert.ok((await departing.motion.setTorque(true)).ok)
  const replacementReady = Promise.withResolvers<void>()
  departing.lifecycle.onClose(async () => {
    await replacementReady.promise
    assert.ok((await departing.motion.setTorque(false)).ok)
  })
  const closing = departing.lifecycle.close()
  assert.ok((await replacement.motion.setTorque(true)).ok)
  replacementReady.resolve()
  assert.ok((await closing).ok)
  assert.deepEqual(writes, [true, false, true, true])
  assert.equal((await departing.motion.setTorque(false)).ok, false)
  assert.ok((await replacement.lifecycle.close()).ok)
  assert.deepEqual(writes, [true, false, true, true, false])
})

test('scoped touch stop detaches local listeners and leaves replacement polling active', async () => {
  const listeners = new Set<() => void>()
  let polling = true
  const base = {
    input: {
      touchPanel: {
        stop() {
          polling = false
        },
        subscribe(listener: () => void) {
          listeners.add(listener)
          return () => listeners.delete(listener)
        },
      },
    },
  } as unknown as StackchanContext
  const departing = createScopedContext(base)
  const replacement = createScopedContext(base)
  assert.ok(departing.input.touchPanel && replacement.input.touchPanel)
  let gestures = 0
  departing.input.touchPanel.subscribe(() => assert.fail('departing listener was not detached'))
  replacement.input.touchPanel.subscribe(() => gestures++)
  departing.input.touchPanel.stop()
  assert.equal(listeners.size, 1)
  assert.ok((await departing.lifecycle.close()).ok)
  departing.input.touchPanel.stop()
  if (polling) for (const listener of listeners) listener()
  assert.equal(gestures, 1)
  assert.ok((await replacement.lifecycle.close()).ok)
})

test('a failed scoped torque release can be retried explicitly or during teardown', async () => {
  for (const retryOnClose of [false, true]) {
    const writes: boolean[] = []
    const base = {
      motion: {
        async setTorque(enabled: boolean) {
          writes.push(enabled)
          return writes.length === 2 ? { ok: false, error: { code: 'motion-failed' } } : { ok: true, value: undefined }
        },
      },
    } as StackchanContext
    const child = createScopedContext(base, new Set())
    assert.ok((await child.motion.setTorque(true)).ok)
    assert.equal((await child.motion.setTorque(false)).ok, false)
    if (!retryOnClose) assert.ok((await child.motion.setTorque(false)).ok)
    assert.ok((await child.lifecycle.close()).ok)
    assert.deepEqual(writes, [true, false, false])
  }
})

test('scoped touch onEvent handlers are independent subscriptions', async () => {
  const listeners = new Set<() => void>()
  const sharedHandler = () => {}
  const panel = {
    onEvent: sharedHandler,
    subscribe(listener: () => void) {
      listeners.add(listener)
      return () => listeners.delete(listener)
    },
  }
  const base = { input: { touchPanel: panel } } as unknown as StackchanContext
  const first = createScopedContext(base)
  const second = createScopedContext(base)
  const firstPanel = first.input.touchPanel
  const secondPanel = second.input.touchPanel
  assert.ok(firstPanel && secondPanel)
  const gestures: string[] = []
  const firstHandler = () => gestures.push('first')
  firstPanel.onEvent = firstHandler
  secondPanel.onEvent = () => gestures.push('old second')
  secondPanel.onEvent = () => gestures.push('second')
  assert.equal(firstPanel.onEvent, firstHandler)
  assert.equal(panel.onEvent, sharedHandler)
  for (const listener of listeners) listener()
  secondPanel.stop()
  assert.equal(secondPanel.onEvent, undefined)
  secondPanel.onEvent = () => assert.fail('closed scope still subscribed')
  assert.ok((await second.lifecycle.close()).ok)
  for (const listener of listeners) listener()
  assert.deepEqual(gestures, ['first', 'second', 'first'])
  assert.ok((await first.lifecycle.close()).ok)
  assert.equal(listeners.size, 0)
})

test('scoped touch onEvent preserves other handlers on panels without subscribe', async () => {
  const calls: string[] = []
  const original = () => calls.push('panel')
  const panel = { onEvent: original }
  const base = { input: { touchPanel: panel } } as unknown as StackchanContext
  const first = createScopedContext(base)
  const second = createScopedContext(base)
  assert.ok(first.input.touchPanel && second.input.touchPanel)
  first.input.touchPanel.onEvent = () => calls.push('first')
  second.input.touchPanel.onEvent = () => calls.push('second')
  panel.onEvent()
  assert.ok((await second.lifecycle.close()).ok)
  panel.onEvent()
  assert.deepEqual(calls, ['panel', 'first', 'second', 'panel', 'first'])
  assert.ok((await first.lifecycle.close()).ok)
  assert.equal(panel.onEvent, original)
})

test('a failed teardown torque release does not keep a sibling from disabling torque', async () => {
  const writes: boolean[] = []
  const base = {
    motion: {
      async setTorque(enabled: boolean) {
        writes.push(enabled)
        return writes.length === 2 ? { ok: false, error: { code: 'motion-failed' } } : { ok: true, value: undefined }
      },
    },
  } as StackchanContext
  const first = createScopedContext(base)
  const second = createScopedContext(base)
  assert.ok((await first.motion.setTorque(true)).ok)
  const closed = await first.lifecycle.close()
  assert.equal(closed.ok, false)
  if (closed.ok === false) assert.equal(closed.error.code, 'lifecycle-failed')
  assert.ok((await second.motion.setTorque(true)).ok)
  assert.ok((await second.motion.setTorque(false)).ok)
  assert.deepEqual(writes, [true, false, true, false])
})

test('an invalid queued seek preserves cleanup for the endpoint output lease', async () => {
  const releases: string[] = []
  const scene = createSceneRuntime(
    {
      acquire: () => ({
        present() {},
        close(reason) {
          releases.push(reason)
        },
      }),
    },
    { now: () => 0, schedule: () => () => {} },
  )
  const scope = createScopedContext({ scene } as unknown as StackchanContext)
  const created = scope.scene.create({ durationMs: 10, cues: [{ atMs: 0, frame: { expression: 3 } }] })
  assert.ok(created.ok)
  const endpoint = created.value.seekTo(10)
  const invalid = created.value.seekTo(-1)
  assert.ok((await endpoint).ok)
  assert.deepEqual(await invalid, { ok: false, error: { code: 'invalid-position' } })
  assert.equal(created.value.status, 'finished')
  assert.deepEqual(releases, [])
  assert.ok((await scope.lifecycle.close()).ok)
  assert.deepEqual(releases, ['interrupted'])
})

test('a fallback touch listener can reassign itself during dispatch', async () => {
  const panel = { onEvent: () => {} }
  const base = { input: { touchPanel: panel } } as unknown as StackchanContext
  const first = createScopedContext(base)
  const second = createScopedContext(base)
  const firstPanel = first.input.touchPanel
  const secondPanel = second.input.touchPanel
  assert.ok(firstPanel && secondPanel)
  let dispatched = 0
  let other = 0
  const handler = () => {
    assert.ok(++dispatched <= 2)
    firstPanel.onEvent = handler
  }
  firstPanel.onEvent = handler
  secondPanel.onEvent = () => other++
  panel.onEvent()
  assert.equal(dispatched, 1)
  assert.equal(other, 1)
  panel.onEvent()
  assert.equal(dispatched, 2)
  assert.equal(other, 2)
  assert.ok((await first.lifecycle.close()).ok)
  assert.ok((await second.lifecycle.close()).ok)
})

test('the previous touch handler cannot subscribe a listener to the current dispatch', async () => {
  const calls: string[] = []
  const panel = {
    onEvent() {
      calls.push('previous')
      if (latePanel) latePanel.onEvent ??= () => calls.push('late')
    },
  }
  const base = { input: { touchPanel: panel } } as unknown as StackchanContext
  const first = createScopedContext(base)
  const late = createScopedContext(base)
  const firstPanel = first.input.touchPanel
  const latePanel = late.input.touchPanel
  assert.ok(firstPanel && latePanel)
  firstPanel.onEvent = () => calls.push('first')

  panel.onEvent()
  assert.deepEqual(calls, ['previous', 'first'])
  panel.onEvent()
  assert.deepEqual(calls, ['previous', 'first', 'previous', 'first', 'late'])

  await first.lifecycle.close()
  await late.lifecycle.close()
})

test('IMU delivers motion to later subscribers when a subscriber throws', () => {
  const imu = new IMU(
    class {
      sample() {
        return {}
      }
      readMotion() {
        return 'shake' as const
      }
    },
    { interval: 10 },
  )
  const motions: string[] = []
  const logs: string[] = []
  const originalTrace = globalThis.trace
  globalThis.trace = ((message: string) => logs.push(message)) as typeof trace
  try {
    imu.subscribe(() => {
      throw new Error('subscriber failed')
    })
    imu.subscribe((event) => motions.push(event.motion))

    Timer.advance(10)
    assert.deepEqual(motions, ['shake'])
    assert.match(logs.join(''), /subscriber failed/)
  } finally {
    imu.close()
    globalThis.trace = originalTrace
  }
})

test('scoped IMU stop pauses delivery and polling until start or handler reassignment', async () => {
  const motions: string[] = []
  let samples = 0
  const driver = new IMU(
    class {
      sample() {
        samples++
        return {}
      }
      readMotion() {
        return 'shake' as const
      }
    },
    { interval: 10 },
  )
  const scope = createScopedContext({ input: { imu: driver } } as unknown as StackchanContext)
  const imu = scope.input.imu
  assert.ok(imu)
  const listener = (event: Parameters<NonNullable<typeof imu.onEvent>>[0]) => motions.push(event.motion)
  let subscribed = 0
  const unsubscribe = imu.subscribe(() => subscribed++)
  imu.onEvent = listener
  Timer.advance(10)
  imu.stop()
  Timer.advance(30)
  assert.equal(samples, 1)
  assert.deepEqual(motions, ['shake'])
  assert.equal(subscribed, 1)

  imu.start()
  Timer.advance(10)
  imu.stop()
  imu.onEvent = listener
  Timer.advance(10)
  assert.equal(samples, 3)
  assert.deepEqual(motions, ['shake', 'shake', 'shake'])
  assert.equal(subscribed, 3)
  unsubscribe()

  assert.ok((await scope.lifecycle.close()).ok)
  imu.start()
  imu.onEvent = listener
  Timer.advance(30)
  assert.equal(samples, 3)
  assert.equal(motions.length, 3)
})
