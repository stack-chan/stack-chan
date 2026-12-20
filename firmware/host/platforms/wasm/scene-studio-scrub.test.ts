import assert from 'node:assert/strict'
import { registerHooks } from 'node:module'
import { test } from 'node:test'
import { setImmediate } from 'node:timers/promises'
import type { ScenePresentation } from 'stackchan/scene'
import { createSceneStudioScrubber } from './scene-studio-scrub.js'

const aliases = new Map([
  ['effects/emoticon-keys', '../../modules/ui/components/effects/emoticon-keys.js'],
  ['stackchan-result', '../../modules/util/result.js'],
])
const hooks = registerHooks({
  resolve(specifier, context, next) {
    const path = aliases.get(specifier)
    return path ? { url: new URL(path, import.meta.url).href, shortCircuit: true } : next(specifier, context)
  },
})
const { createSceneRuntime } = await import('../../modules/scene/scene.js')
hooks.deregister()

function harness(onClose?: () => Promise<void>) {
  const frames: { frame: ScenePresentation; positionMs: number }[] = []
  const errors: string[] = []
  const closed: string[] = []
  const scene = createSceneRuntime(
    {
      acquire() {
        return {
          present(frame, positionMs) {
            frames.push({ frame, positionMs })
          },
          async close(reason) {
            closed.push(reason)
            await onClose?.()
          },
        }
      },
    },
    { now: () => 0, schedule: () => assert.fail('a paused frame must not start playback') },
  )
  return { scene, frames, errors, closed, scrubber: createSceneStudioScrubber(scene, (reason) => errors.push(reason)) }
}

test('scrubbing presents a paused visual frame at the exact effect phase and clears it', async () => {
  const { frames, closed, errors, scrubber } = harness()
  const hands = {
    left: undefined,
    right: { shape: 'point', pose: { position: { x: 250, y: 180 }, rotation: { r: 0 } } },
  }
  const object = { x: 5, y: 180, width: 20, height: 10, color: 0xf15f44 }
  const neck = { yaw: 1, pitch: -0.25 }
  scrubber.receive(
    JSON.stringify({
      frame: { expression: 3, effect: 'thinking', effectStartedMs: 2500, hands, object, neck },
      positionMs: 2700,
    }),
  )
  await setImmediate()
  assert.deepEqual(frames, [
    {
      frame: { expression: 3, effect: 'thinking', effectStartedMs: 2500, hands, object, neck },
      positionMs: 2700,
    },
  ])
  assert.deepEqual(closed, [])

  scrubber.receive(JSON.stringify({ frame: { effectStartedMs: 0 }, positionMs: 0 }))
  await setImmediate()
  assert.equal(frames.length, 1)
  assert.deepEqual(closed, ['interrupted'])
  assert.deepEqual(errors, [])
  await scrubber.close()
})

test('neck-only scrubs own the pose until seeking before the first key', async () => {
  const { frames, closed, errors, scrubber } = harness()
  const seek = (positionMs: number, neck?: ScenePresentation['neck']) =>
    scrubber.receive(JSON.stringify({ frame: { neck, effectStartedMs: 0 }, positionMs }))

  const neck = { yaw: 0.5, pitch: 0.2 }
  seek(500, neck)
  await setImmediate()
  assert.deepEqual(
    frames.map(({ frame, positionMs }) => ({ neck: frame.neck, positionMs })),
    [{ neck, positionMs: 500 }],
  )
  assert.deepEqual(closed, [])

  seek(499)
  await setImmediate()
  assert.deepEqual(closed, ['interrupted'])
  assert.equal(frames.length, 1)

  seek(500, { yaw: 0, pitch: Math.PI })
  await setImmediate()
  assert.deepEqual(errors, ['invalid-timeline'])
  assert.equal(frames.length, 1)
  await scrubber.close()
})

test('rapid scrubs apply the latest update after releasing the last frame', async () => {
  const waitingForRelease = Promise.withResolvers<void>()
  const finishRelease = Promise.withResolvers<void>()
  const { frames, closed, errors, scrubber } = harness(() => {
    waitingForRelease.resolve()
    return finishRelease.promise
  })
  const seek = (positionMs: number) =>
    scrubber.receive(JSON.stringify({ frame: { expression: 3, effectStartedMs: 0 }, positionMs }))
  seek(20)
  await setImmediate()
  seek(40)
  await waitingForRelease.promise
  seek(80)
  finishRelease.resolve()
  await setImmediate()
  assert.deepEqual(
    frames.map(({ positionMs }) => positionMs),
    [20, 80],
  )
  assert.deepEqual(errors, [])
  await scrubber.close()
  seek(100)
  await setImmediate()
  assert.deepEqual(
    frames.map(({ positionMs }) => positionMs),
    [20, 80],
  )
  assert.deepEqual(closed, ['interrupted', 'interrupted'])
})

test('the scrubber leaves an owned MOD output intact and can seek after release', async () => {
  const { scene, frames, closed, errors, scrubber } = harness()
  const mod = scene.create({ expression: 4 })
  assert.equal(mod.ok, true)
  await mod.value.seekTo(0)

  const seek = () => scrubber.receive(JSON.stringify({ frame: { expression: 3, effectStartedMs: 0 }, positionMs: 50 }))
  seek()
  await setImmediate()
  assert.deepEqual(errors, ['busy'])
  assert.deepEqual(closed, [])
  assert.equal(frames.length, 1)

  await mod.value.stop()
  seek()
  await setImmediate()
  assert.deepEqual(
    frames.map(({ frame }) => frame.expression),
    [4, 3],
  )
  scrubber.receive(JSON.stringify({ frame: null, positionMs: 50 }))
  await setImmediate()
  assert.deepEqual(closed, ['interrupted', 'interrupted'])
  await scrubber.close()
})

test('scrubbing passes a layered prop through the Host Scene validator', async () => {
  const { frames, errors, scrubber } = harness()
  const object = {
    x: 80,
    y: 170,
    width: 160,
    height: 66,
    layers: [
      { texture: 'hand-props-color-fill.png', sourceX: 92, sourceY: 335, color: 0xeb8a62 },
      { texture: 'hand-props-inner-mask.png', sourceX: 92, sourceY: 335, color: 'secondary' },
    ],
  }
  const scrub = () => scrubber.receive(JSON.stringify({ frame: { object, effectStartedMs: 0 }, positionMs: 2500 }))
  scrub()
  await setImmediate()
  assert.equal(frames[0].positionMs, 2500)
  assert.deepEqual(frames[0].frame.object, object)
  assert.deepEqual(errors, [])

  object.layers[0].sourceX = -1
  scrub()
  await setImmediate()
  assert.equal(frames.length, 1)
  assert.deepEqual(errors, ['invalid-timeline'])
  await scrubber.close()
})
