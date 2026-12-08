import assert from 'node:assert/strict'
import { registerHooks } from 'node:module'
import { test } from 'node:test'
import type { Scene, SceneFactory } from 'stackchan/scene'
import type { ModCameraCapability, StackchanContext } from '../capabilities.js'

const aliases = new Map([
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
