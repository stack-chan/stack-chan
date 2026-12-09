import assert from 'node:assert/strict'
import { registerHooks } from 'node:module'
import { test } from 'node:test'
import type { RobotCamera } from '../../modules/camera/camera.js'
import Camera from '../../modules/camera/wasm/camera.js'
import type { StackchanContext } from '../capabilities.js'

const hooks = registerHooks({
  resolve(specifier, context, next) {
    if (specifier === 'stackchan/voice/scope') {
      return { url: new URL('../../modules/voice/scope.js', import.meta.url).href, shortCircuit: true }
    }
    if (specifier === 'stackchan-result') {
      return { url: new URL('../../modules/util/result.js', import.meta.url).href, shortCircuit: true }
    }
    return next(specifier, context)
  },
})
const { StackchanRuntimeCamera } = await import('../runtime-camera.js')
const { createScopedContext } = await import('../context-scope.js')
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
  assert.ok(runtime.camera)
  return { runtime, camera: runtime.camera, events, frame }
}

for (const shouldThrow of [false, true]) {
  test(`await using releases the camera on ${shouldThrow ? 'throw' : 'normal exit'}`, async () => {
    const { camera, events, frame } = fixture()
    const opened = await camera.open()
    assert.ok(opened.ok)
    const run = async () => {
      await using session = opened.value
      const captured = await session.capture()
      assert.ok(captured.ok && captured.value)
      assert.equal(captured.value.buffer, frame.buffer)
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

test('a camera session that reserves the device deinitializes it before resuming touch', async () => {
  const { camera, events } = fixture()
  const opened = await camera.openScoped({ width: 96, height: 96 }, new AbortController().signal, true)
  assert.ok(opened.ok)
  assert.ok((await opened.value.close()).ok)
  assert.deepEqual(events, ['touch.stop', 'camera.start', 'camera.close', 'touch.start'])
  const reopened = await camera.open()
  assert.ok(reopened.ok)
  assert.ok((await reopened.value.close()).ok)
})

test('camera startup failure deinitializes an exclusively reserved device', async () => {
  const { camera, events } = fixture({
    start() {
      throw new Error('camera startup failed')
    },
  })
  const opened = await camera.openScoped({}, new AbortController().signal, true)
  assert.ok(opened.ok === false && opened.error.message === 'camera startup failed')
  assert.deepEqual(events, ['touch.stop', 'camera.close', 'touch.start'])
})

test('runtime shutdown stops the device before pending camera startup settles', async () => {
  const start = Promise.withResolvers<void>()
  const stop = Promise.withResolvers<void>()
  const { runtime, camera, events } = fixture({
    start: () => start.promise,
    stop() {
      events.push('camera.stop')
      return stop.promise
    },
  })
  const opening = camera.open()
  await Promise.resolve()
  const closing = runtime.close()
  const reopening = await camera.open()
  assert.ok(reopening.ok === false && reopening.error.code === 'context-closed')
  assert.deepEqual(events, ['touch.stop', 'camera.stop'])
  stop.resolve()
  const result = await opening
  assert.ok(result.ok === false && result.error.code === 'context-closed')
  await closing
  start.resolve()
  await Promise.resolve()
  assert.deepEqual(events, ['touch.stop', 'camera.stop', 'touch.start', 'camera.close'])
})

test('closing a child cancels pending camera permission and allows a replacement to open', async () => {
  const permission = Promise.withResolvers<void>()
  const stopped = Promise.withResolvers<void>()
  let starts = 0
  const { camera, events } = fixture({
    start() {
      starts++
      events.push('camera.start')
      if (starts === 1) return permission.promise
    },
    stop() {
      events.push('camera.stop')
      if (starts === 1) return stopped.promise
    },
  })
  const base = { camera } as unknown as StackchanContext
  const departing = createScopedContext(base)
  const replacement = createScopedContext(base)
  assert.ok(departing.camera && replacement.camera)

  const opening = departing.camera.open()
  await Promise.resolve()
  assert.deepEqual(events, ['touch.stop', 'camera.start'])
  const closing = departing.lifecycle.close()
  const replacing = replacement.camera.open()
  await Promise.resolve()
  assert.deepEqual(events, ['touch.stop', 'camera.start', 'camera.stop'])
  stopped.resolve()
  assert.ok((await closing).ok)
  const canceled = await opening
  assert.ok(canceled.ok === false && canceled.error.code === 'context-closed')
  const opened = await replacing
  assert.ok(opened.ok)
  permission.reject(new Error('late permission rejection'))
  assert.ok((await opened.value.capture()).ok)
  assert.ok((await replacement.lifecycle.close()).ok)
  assert.deepEqual(events, [
    'touch.stop',
    'camera.start',
    'camera.stop',
    'touch.start',
    'touch.stop',
    'camera.start',
    'camera.capture',
    'camera.stop',
    'touch.start',
  ])
})

test('stopped WASM camera startup discards its pending poll when another startup begins', async (t) => {
  const polls: (() => void)[] = []
  let status = 0
  const key = '__stackchanWasmCameraBridge'
  Object.defineProperty(globalThis, key, {
    configurable: true,
    value: {
      start() {
        status = 0
      },
      stop() {},
      startStatus: () => status,
      setTimer: (callback: () => void) => polls.push(callback),
    },
  })
  t.after(() => Reflect.deleteProperty(globalThis, key))
  const camera = new Camera()
  const canceled = camera.start()
  await camera.stop()
  const replacement = camera.start()
  assert.equal(polls.length, 2)
  const [oldPoll, replacementPoll] = polls.splice(0)
  oldPoll()
  await assert.rejects(canceled, /startup canceled/)
  assert.equal(polls.length, 0)
  status = 1
  replacementPoll()
  await replacement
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

test('camera close drains pending captures and discards their frames before reopening', async () => {
  const began = Promise.withResolvers<void>()
  const secondBegan = Promise.withResolvers<void>()
  const firstFrame = Promise.withResolvers<NonNullable<Awaited<ReturnType<RobotCamera['capture']>>>>()
  const secondFrame = Promise.withResolvers<undefined>()
  const events: string[] = []
  const nextFrame = { width: 1, height: 1, imageType: 'rgb565le' as const, buffer: new ArrayBuffer(2) }
  let captures = 0
  const { camera } = fixture({
    capture() {
      captures++
      if (captures === 1) {
        began.resolve()
        return firstFrame.promise
      }
      if (captures === 2) {
        secondBegan.resolve()
        return secondFrame.promise
      }
      return Promise.resolve(nextFrame)
    },
    stop() {
      events.push('stop')
    },
  })
  const opened = await camera.open()
  assert.ok(opened.ok)
  const first = opened.value.capture()
  const second = opened.value.capture()
  await Promise.all([began.promise, secondBegan.promise])
  const closing = opened.value.close()
  const busy = await camera.open()
  const captureAfterClose = await opened.value.capture()
  assert.equal(captureAfterClose.ok, false)
  assert.ok(busy.ok === false && busy.error.code === 'camera-busy')
  assert.deepEqual(events, [])

  firstFrame.resolve({
    ...nextFrame,
    close() {
      events.push('release')
    },
  })
  const late = await first
  assert.ok(late.ok === false && late.error.code === 'camera-failed')
  assert.deepEqual(events, ['release'])
  secondFrame.resolve(undefined)
  assert.equal((await second).ok, false)
  assert.ok((await closing).ok)
  assert.deepEqual(events, ['release', 'stop'])

  const reopened = await camera.open()
  assert.ok(reopened.ok)
  assert.equal((await opened.value.capture()).ok, false)
  const captured = await reopened.value.capture()
  assert.ok(captured.ok && captured.value)
  assert.equal(captured.value.buffer, nextFrame.buffer)
  assert.ok((await reopened.value.close()).ok)
})

test('await using reports a camera stop failure while close returns an Err', async () => {
  const { camera } = fixture({
    stop() {
      throw new Error('camera stop failed')
    },
  })
  const opened = await camera.open()
  assert.ok(opened.ok)
  await assert.rejects(
    async () => {
      await using _session = opened.value
    },
    { message: 'camera stop failed', code: 'camera-failed' },
  )
  assert.deepEqual(await opened.value.close(), {
    ok: false,
    error: { code: 'camera-failed', message: 'camera stop failed' },
  })
})

for (const hasNativeBuffer of [true, false]) {
  test(`using disposes a captured frame with${hasNativeBuffer ? '' : 'out'} a native buffer release`, async () => {
    let releases = 0
    const frame = {
      width: 1,
      height: 1,
      imageType: 'rgb565le' as const,
      buffer: new ArrayBuffer(2),
      ...(hasNativeBuffer
        ? {
            close() {
              assert.equal(this, frame)
              releases++
            },
          }
        : {}),
    }
    const { camera } = fixture({ capture: async () => frame })
    const opened = await camera.open()
    assert.ok(opened.ok)
    await using session = opened.value
    const captured = await session.capture()
    assert.ok(captured.ok && captured.value)
    {
      using frame = captured.value
      assert.equal(frame.buffer.byteLength, 2)
      assert.equal(releases, 0)
    }
    const expectedReleases = hasNativeBuffer ? 1 : 0
    assert.equal(releases, expectedReleases)
    captured.value.close?.()
    assert.equal(releases, expectedReleases)
  })
}
