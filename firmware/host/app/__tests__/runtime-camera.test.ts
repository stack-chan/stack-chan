import assert from 'node:assert/strict'
import { registerHooks } from 'node:module'
import { test } from 'node:test'
import type { RobotCamera } from '../../modules/camera/camera.js'

const hooks = registerHooks({
  resolve(specifier, context, next) {
    if (specifier === 'stackchan-result') {
      return { url: new URL('../../modules/util/result.js', import.meta.url).href, shortCircuit: true }
    }
    return next(specifier, context)
  },
})
const { StackchanRuntimeCamera } = await import('../runtime-camera.js')
hooks.deregister()

function fixture(overrides: Partial<RobotCamera> = {}) {
  const events: string[] = []
  const frame = { width: 2, height: 2, imageType: 'rgb565le' as const, buffer: new ArrayBuffer(8) }
  const device: RobotCamera = {
    start() {
      events.push('camera.start')
    },
    stop() {
      events.push('camera.stop')
    },
    close() {
      events.push('camera.close')
    },
    async capture() {
      events.push('camera.capture')
      return frame
    },
    ...overrides,
  }
  const runtime = new StackchanRuntimeCamera({
    camera: device,
    touchPanel: {
      stop() {
        events.push('touch.stop')
      },
      start() {
        events.push('touch.start')
      },
    },
  })
  return { runtime, camera: runtime.camera!, events, frame }
}

for (const shouldThrow of [false, true]) {
  test(`await using releases the camera on ${shouldThrow ? 'throw' : 'normal exit'}`, async () => {
    const { camera, events, frame } = fixture()
    const opened = await camera.open()
    assert.ok(opened.ok)
    const run = async () => {
      await using session = opened.value
      assert.deepEqual(await session.capture(), { ok: true, value: frame })
      if (shouldThrow) throw new Error('scope failed')
    }
    if (shouldThrow) await assert.rejects(run, /scope failed/)
    else await run()

    assert.equal((await opened.value.capture()).ok, false)
    await opened.value.close()
    assert.deepEqual(events, ['touch.stop', 'camera.start', 'camera.capture', 'camera.stop', 'touch.start'])
    const reopened = await camera.open()
    assert.ok(reopened.ok)
    await reopened.value.close()
  })
}

test('camera keeps ownership during startup and asynchronous stop', async () => {
  const start = Promise.withResolvers<void>()
  const stop = Promise.withResolvers<void>()
  const { camera, events } = fixture({
    start: () => start.promise,
    stop: () => stop.promise,
  })
  const opening = camera.open()
  const busy = await camera.open()
  assert.ok(busy.ok === false && busy.error.code === 'camera-busy')
  start.resolve()
  const opened = await opening
  assert.ok(opened.ok)

  const closing = opened.value.close()
  const stillBusy = await camera.open()
  assert.ok(stillBusy.ok === false && stillBusy.error.code === 'camera-busy')
  assert.deepEqual(events, ['touch.stop'])
  stop.resolve()
  assert.ok((await closing).ok)
  assert.deepEqual(events, ['touch.stop', 'touch.start'])
})

test('closing the runtime closes a session that is still opening', async () => {
  const start = Promise.withResolvers<void>()
  const { runtime, camera, events } = fixture({ start: () => start.promise })
  const opening = camera.open()
  const closing = runtime.close()
  start.resolve()
  const result = await opening
  assert.ok(result.ok === false && result.error.code === 'context-closed')
  await closing
  assert.deepEqual(events, ['touch.stop', 'camera.stop', 'touch.start', 'camera.close'])
})

test('camera resumes touch and releases ownership when startup fails', async () => {
  const { camera, events } = fixture({
    start() {
      throw new Error('camera start failed')
    },
  })
  const result = await camera.open()
  assert.ok(result.ok === false && result.error.code === 'camera-failed')
  assert.deepEqual(events, ['touch.stop', 'touch.start'])
  const retry = await camera.open()
  assert.ok(retry.ok === false && retry.error.code === 'camera-failed')
})
