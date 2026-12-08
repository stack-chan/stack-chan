import assert from 'node:assert/strict'
import { registerHooks } from 'node:module'
import { test } from 'node:test'
import type { Scene, SceneFactory } from 'stackchan/scene'
import type { ModCameraCapability, StackchanContext } from '../capabilities.js'

const aliases = new Map([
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
