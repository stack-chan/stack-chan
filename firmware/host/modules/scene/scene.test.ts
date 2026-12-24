import assert from 'node:assert/strict'
import { registerHooks } from 'node:module'
import { test } from 'node:test'
import type { Frame, SceneClock, SceneOutput, ScenePresentation } from './scene.js'

const hooks = registerHooks({
  resolve(specifier, context, next) {
    const path =
      specifier === 'stackchan-result'
        ? '../util/result.js'
        : specifier === 'effects/emoticon-keys'
          ? '../ui/components/effects/emoticon-keys.js'
          : undefined
    return path ? { url: new URL(path, import.meta.url).href, shortCircuit: true } : next(specifier, context)
  },
})
const { createSceneRuntime, SceneOutputBusy, SceneOutputClosed } = await import('./scene.js')
hooks.deregister()

class Clock implements SceneClock {
  ms = 0
  time?: number
  next?: () => void
  now = () => this.ms
  schedule(delay: number, callback: () => void) {
    this.time = this.ms + delay
    this.next = callback
    return () => {
      this.time = undefined
      this.next = undefined
    }
  }
  async advance(ms: number) {
    this.ms = ms
    if (this.time != null && this.time <= ms) {
      const callback = this.next
      this.time = undefined
      this.next = undefined
      callback?.()
    }
    await new Promise<void>((resolve) => setImmediate(resolve))
  }
}

function setup(closeOutput?: () => void | Promise<void>) {
  const clock = new Clock()
  const visits: { frame: ScenePresentation; atMs: number }[] = []
  let releases = 0
  let failure: Error | undefined
  const runtime = createSceneRuntime(
    {
      acquire() {
        return {
          present(frame, atMs) {
            if (failure) throw failure
            visits.push({ frame, atMs })
          },
          close() {
            releases++
            return closeOutput?.()
          },
        }
      },
    },
    clock,
  )
  return {
    clock,
    visits,
    runtime,
    releases: () => releases,
    fail: (error: Error) => {
      failure = error
    },
  }
}

test('advances one timeline and holds independent channels until replaced', async () => {
  const { clock, visits, runtime, releases } = setup()
  const created = runtime.create({
    durationMs: 350,
    cues: [
      { atMs: 0, frame: { neck: { yaw: 0.1, pitch: -0.2 }, expression: 3 } },
      {
        atMs: 100,
        frame: {
          hands: { left: { shape: 'open', pose: { position: { x: 40, y: 125 }, rotation: { r: 0 } } } },
          effect: 'heart',
        },
      },
      { atMs: 250, frame: { object: { x: 40, y: 90, width: 20, height: 10, color: 0xff6600 }, effect: null } },
    ],
  })
  assert.ok(created.ok)
  const scene = created.value
  assert.deepEqual(await scene.start(), { ok: true, value: undefined })
  await clock.advance(100)
  assert.equal(visits.at(-1)?.frame.expression, 3)
  assert.equal(visits.at(-1)?.frame.hands?.left?.shape, 'open')
  await clock.advance(250)
  assert.equal(visits.at(-1)?.frame.effect, null)
  assert.equal(visits.at(-1)?.frame.object?.width, 20)
  assert.deepEqual(visits.at(-1)?.frame.neck, { yaw: 0.1, pitch: -0.2 })
  await clock.advance(350)
  assert.equal(scene.status, 'finished')
  assert.equal(releases(), 1, 'natural completion releases output even without a waiting play()')
  assert.equal(clock.time, undefined)
})

test('pause freezes elapsed effect, resume uses the held position and seek skips intervening cues', async () => {
  const { clock, visits, runtime } = setup()
  const created = runtime.create({
    durationMs: 2000,
    cues: [
      { atMs: 0, frame: { expression: 1 } },
      { atMs: 200, frame: { expression: 2 } },
      { atMs: 1000, frame: { effect: 'heart', expression: 3 } },
    ],
  })
  assert.ok(created.ok)
  const scene = created.value
  assert.ok((await scene.start()).ok)
  assert.ok((await scene.seekTo(1300)).ok)
  assert.deepEqual(
    visits.map(({ frame }) => frame.expression),
    [1, 3],
  )
  assert.equal(visits.at(-1)?.frame.effectStartedMs, 1000)
  await clock.advance(23)
  assert.ok((await scene.pause()).ok)
  assert.equal(scene.positionMs, 1323)
  const visitCount = visits.length
  await clock.advance(4000)
  assert.equal(visits.length, visitCount)
  assert.ok((await scene.start()).ok)
  assert.equal(visits.at(-1)?.atMs, 1323)
  await clock.advance(4040)
  assert.equal(visits.at(-1)?.atMs, 1363)
})

test('separate scenes cannot steal a held static scene; stopping and shutdown release exactly once', async () => {
  const { clock, visits, runtime, releases } = setup()
  const one = runtime.create({ expression: 3 })
  const two = runtime.create({ expression: 1 })
  assert.ok(one.ok && two.ok)
  assert.ok((await one.value.start()).ok)
  assert.equal(one.value.status, 'finished')
  assert.deepEqual(await two.value.start(), { ok: false, error: { code: 'busy' } })
  assert.ok((await one.value.stop()).ok)
  assert.ok((await one.value.stop()).ok)
  assert.equal(releases(), 1)
  assert.ok((await two.value.start()).ok)
  assert.equal(visits.at(-1)?.frame.expression, 1)
  assert.ok((await runtime.close()).ok)
  assert.equal(clock.time, undefined)
  assert.equal(releases(), 2)
  assert.deepEqual(await one.value.start(), { ok: false, error: { code: 'closed' } })
})

test('validates an unsafe pose, timeline ordering and bad seek before touching output', async () => {
  const { runtime, visits } = setup()
  assert.deepEqual(runtime.create({ neck: { yaw: 0, pitch: Infinity } }), {
    ok: false,
    error: { code: 'invalid-timeline' },
  })
  assert.deepEqual(
    runtime.create({
      durationMs: 30,
      cues: [
        { atMs: 12, frame: { expression: 1 } },
        { atMs: 12, frame: { expression: 3 } },
      ],
    }),
    { ok: false, error: { code: 'invalid-timeline' } },
  )
  const created = runtime.create({ expression: 1 })
  assert.ok(created.ok)
  assert.deepEqual(await created.value.seekTo(-1), { ok: false, error: { code: 'invalid-position' } })
  assert.equal(visits.length, 0)
})

test('rejects malformed track values in timeline cues', () => {
  const { runtime } = setup()
  for (const malformed of [
    { hands: 'oops' },
    { hands: [] },
    { hands: { left: false } },
    { object: false },
    { neck: null },
  ]) {
    assert.deepEqual(
      runtime.create({
        durationMs: 200,
        cues: [
          { atMs: 0, frame: { effect: 'heart' } },
          { atMs: 100, frame: malformed as unknown as Frame },
        ],
      }),
      { ok: false, error: { code: 'invalid-timeline' } },
    )
  }
})

test('reports asynchronous clock-driven errors and releases owned output', async () => {
  const { clock, fail, runtime, releases } = setup()
  const created = runtime.create({
    durationMs: 150,
    cues: [
      { atMs: 0, frame: { effect: 'heart' } },
      { atMs: 120, frame: { expression: 1 } },
    ],
  })
  assert.ok(created.ok && (await created.value.start()).ok)
  const error = new Error('output')
  fail(error)
  await clock.advance(120)
  assert.deepEqual(created.value.lastError, { code: 'output-failed', cause: error })
  assert.equal(created.value.status, 'failed')
  assert.equal(releases(), 1)
})

test('shutdown that arrives while output opens waits for it to release, without presenting', async () => {
  let done!: () => void
  let closed = false
  let rendered = false
  const output: SceneOutput = {
    acquire: async () => {
      await new Promise<void>((resolve) => {
        done = resolve
      })
      return {
        present() {
          rendered = true
        },
        close() {
          closed = true
        },
      }
    },
  }
  const runtime = createSceneRuntime(output, new Clock())
  const created = runtime.create({ expression: 3 })
  assert.ok(created.ok)
  const playback = created.value.play()
  await Promise.resolve()
  const closing = runtime.close()
  done()
  assert.deepEqual(await playback, { ok: false, error: { code: 'closed' } })
  await closing
  assert.equal(closed, true)
  assert.equal(rendered, false)
})

test('a rejected cleanup releases exact Scene ownership without retrying that lease', async () => {
  const error = new Error('could not clean up')
  let releases = 0
  const runtime = createSceneRuntime(
    {
      acquire() {
        const firstLease = releases === 0
        return {
          present() {},
          async close() {
            releases++
            if (firstLease) throw error
          },
        }
      },
    },
    new Clock(),
  )
  const first = runtime.create({ expression: 1 })
  const second = runtime.create({ expression: 3 })
  assert.ok(first.ok && second.ok)
  assert.ok((await first.value.start()).ok)
  assert.deepEqual(await first.value.stop(), { ok: false, error: { code: 'output-failed', cause: error } })
  assert.ok((await second.value.start()).ok, 'a new Scene can acquire output')
  assert.equal(releases, 1, 'failed cleanup is not retried')
  assert.ok((await first.value.stop()).ok, 'repeated stop is safe')
  assert.deepEqual(await first.value.start(), { ok: false, error: { code: 'busy' } })
  assert.ok((await second.value.stop()).ok)
  assert.equal(releases, 2)
})

test('position follows the playback clock between cues, freezes while paused and clamps at the end', async () => {
  const { clock, visits, runtime } = setup()
  const created = runtime.create({ durationMs: 10_000, cues: [{ atMs: 0, frame: { expression: 1 } }] })
  assert.ok(created.ok)
  const scene = created.value
  assert.ok((await scene.start()).ok)
  await clock.advance(5000)
  assert.equal(visits.length, 1, 'reading progress requires no extra rendering')
  assert.equal(scene.positionMs, 5000)
  assert.ok((await scene.pause()).ok)
  await clock.advance(6500)
  assert.equal(scene.positionMs, 5000)
  assert.ok((await scene.start()).ok)
  clock.ms = 15_000
  assert.equal(scene.positionMs, 10_000, 'clamped even before the timer callback')
})

test('start and seek start their playback clocks after the target frame is ready', async () => {
  const clock = new Clock()
  const runtime = createSceneRuntime(
    {
      acquire() {
        return {
          async present(frame) {
            if (frame.neck) {
              await Promise.resolve()
              clock.ms += 600
            }
          },
          close() {},
        }
      },
    },
    clock,
  )
  const created = runtime.create({
    durationMs: 1000,
    cues: [
      { atMs: 0, frame: { neck: { yaw: 0.1, pitch: 0.2 }, effect: 'heart' } },
      { atMs: 100, frame: { effect: null } },
    ],
  })
  assert.ok(created.ok)
  const scene = created.value
  assert.ok((await scene.start()).ok)
  assert.equal(scene.positionMs, 0)
  assert.equal(clock.time, 640, 'the short initial effect still gets its next frame')
  assert.ok((await scene.seekTo(250)).ok)
  assert.equal(scene.positionMs, 250)
  assert.equal(clock.time, 1950, 'the scene has 750 ms left after the seek completes')
})

test('concurrent runtime closes see the failed release of an in-flight frame exactly once', async () => {
  const releaseFailure = new Error('driver refused torque off')
  let releases = 0
  let resume!: () => void
  const runtime = createSceneRuntime(
    {
      acquire() {
        return {
          async present(_frame, _position, assertOpen) {
            await new Promise<void>((resolve) => {
              resume = resolve
            })
            assertOpen()
          },
          close() {
            releases++
            throw releaseFailure
          },
        }
      },
    },
    new Clock(),
  )
  const created = runtime.create({ expression: 1 })
  assert.ok(created.ok)
  const playback = created.value.play()
  await new Promise<void>((resolve) => setImmediate(resolve))
  const closing = runtime.close()
  const repeated = runtime.close()
  resume()
  const expected = { ok: false, error: { code: 'output-failed', cause: releaseFailure } }
  assert.deepEqual(await playback, expected)
  assert.deepEqual(await closing, expected)
  assert.deepEqual(await repeated, expected)
  assert.deepEqual(await runtime.close(), expected)
  assert.equal(releases, 1)
})

test('start returns early; callers of play share completion and can immediately start another Scene', async () => {
  let finishRelease!: () => void
  const closed = new Promise<void>((resolve) => {
    finishRelease = resolve
  })
  const { clock, runtime, releases } = setup(() => closed)
  const first = runtime.create({ durationMs: 100, cues: [{ atMs: 0, frame: { expression: 3 } }] })
  const next = runtime.create({ expression: 1 })
  assert.ok(first.ok && next.ok)
  assert.ok((await first.value.start()).ok)
  let completed = 0
  const run = () =>
    first.value.play().then((result) => {
      completed++
      return result
    })
  const one = run()
  const two = run()
  await clock.advance(99)
  assert.equal(completed, 0)
  assert.equal(releases(), 0)
  await clock.advance(100)
  assert.equal(releases(), 1)
  assert.equal(completed, 0)
  assert.deepEqual(await next.value.start(), { ok: false, error: { code: 'busy' } })
  finishRelease()
  assert.ok((await one).ok && (await two).ok)
  assert.equal(first.value.status, 'finished')
  assert.ok((await next.value.start()).ok)
})

test('pause holds play pending; stop resolves it only after release', async () => {
  const { clock, runtime, releases } = setup()
  const created = runtime.create({ durationMs: 100, cues: [{ atMs: 0, frame: { expression: 3 } }] })
  assert.ok(created.ok)
  const scene = created.value
  const playback = scene.play()
  const stopped = playback.then((result) => ({ result, releases: releases() }))
  await clock.advance(0)
  assert.ok((await scene.pause()).ok)
  await clock.advance(200)
  assert.equal(releases(), 0)
  assert.equal(scene.status, 'paused')
  assert.ok((await scene.start()).ok)
  assert.ok((await scene.stop()).ok)
  assert.deepEqual(await stopped, {
    result: { ok: false, error: { code: 'canceled' } },
    releases: 1,
  })
  const replay = scene.play()
  await clock.advance(200)
  await clock.advance(300)
  assert.ok((await replay).ok, 'a stale cancellation cannot settle the next playback')
})

test('play observes async frame errors and natural cleanup errors', async () => {
  for (const failure of ['frame', 'cleanup']) {
    const error = new Error(failure)
    const { clock, fail, runtime, releases } = setup(() => {
      if (failure === 'cleanup') throw error
    })
    const created = runtime.create({
      durationMs: 100,
      cues: [
        { atMs: 0, frame: { expression: 1 } },
        { atMs: 100, frame: { expression: 3 } },
      ],
    })
    assert.ok(created.ok)
    const playback = created.value.play()
    await clock.advance(0)
    if (failure === 'frame') fail(error)
    await clock.advance(100)
    assert.deepEqual(await playback, { ok: false, error: { code: 'output-failed', cause: error } })
    assert.equal(releases(), 1)
    assert.equal(created.value.status, 'failed')
  }
})

test('play releases a single Frame; shutdown closes a paused playback', async () => {
  const { runtime, releases } = setup()
  const frame = runtime.create({ expression: 3 })
  const timeline = runtime.create({ durationMs: 100, cues: [{ atMs: 0, frame: { expression: 1 } }] })
  assert.ok(frame.ok && timeline.ok)
  assert.ok((await frame.value.play()).ok)
  assert.equal(releases(), 1)
  const playback = timeline.value.play()
  assert.ok((await timeline.value.pause()).ok)
  assert.ok((await runtime.close()).ok)
  assert.deepEqual(await playback, { ok: false, error: { code: 'closed' } })
  assert.equal(releases(), 2)
})

test('seeking to the end completes playback even if paused', async () => {
  const { runtime, releases } = setup()
  const created = runtime.create({ durationMs: 100, cues: [{ atMs: 0, frame: { expression: 3 } }] })
  assert.ok(created.ok)
  const playback = created.value.play()
  assert.ok((await created.value.pause()).ok)
  assert.ok((await created.value.seekTo(100)).ok)
  assert.ok((await playback).ok)
  assert.equal(releases(), 1)
})

test('snapshots validated neck coordinates from prototype getters once', async () => {
  const { runtime, visits } = setup()
  let yawReads = 0
  let pitchReads = 0
  class GetterPose {
    get yaw() {
      return ++yawReads * 0.1
    }
    get pitch() {
      return ++pitchReads * -0.2
    }
  }
  const created = runtime.create({ neck: new GetterPose() })
  assert.ok(created.ok)
  assert.ok((await created.value.start()).ok)
  assert.deepEqual(visits[0].frame.neck, { yaw: 0.1, pitch: -0.2 })
  assert.equal(yawReads, 1)
  assert.equal(pitchReads, 1)
})

for (const command of ['tick', 'pause'] as const) {
  test(`a ${command} neck cue checks the playback deadline after waiting for output`, async () => {
    const clock = new Clock()
    const ready = Promise.withResolvers<void>()
    let sent = false
    let closedWith: string | undefined
    const runtime = createSceneRuntime(
      {
        acquire: () => ({
          async present(frame, _atMs, _assertOpen, isPlaybackExpired) {
            if (!frame.neck) return
            await ready.promise
            sent = !isPlaybackExpired()
          },
          close(reason) {
            closedWith = reason
          },
        }),
      },
      clock,
    )
    const created = runtime.create({
      durationMs: 100,
      cues: [{ atMs: 25, frame: { neck: { yaw: 0.1, pitch: 0 } } }],
    })
    assert.ok(created.ok)
    const scene = created.value
    assert.ok((await scene.start()).ok)
    const playback = scene.play()
    clock.ms = 25
    const paused = command === 'pause' ? scene.pause() : undefined
    await clock.advance(25)
    clock.ms = 100
    ready.resolve()
    if (paused) assert.ok((await paused).ok)
    assert.ok((await playback).ok)
    assert.equal(sent, false)
    assert.equal(closedWith, 'finished')
    assert.equal(scene.positionMs, 100)
  })
}

test('a late playback tick does not send a new neck pose after the deadline', async () => {
  const { clock, visits, runtime, releases } = setup()
  const initial = { yaw: 0.1, pitch: 0 }
  const created = runtime.create({
    durationMs: 100,
    cues: [
      { atMs: 0, frame: { neck: initial } },
      { atMs: 80, frame: { neck: { yaw: 0.2, pitch: 0 } } },
    ],
  })
  assert.ok(created.ok)
  const scene = created.value
  assert.ok((await scene.start()).ok)
  await clock.advance(130)
  assert.deepEqual(
    visits.map(({ frame }) => frame.neck),
    [initial],
  )
  assert.equal(scene.positionMs, 100)
  assert.equal(scene.status, 'finished')
  assert.equal(releases(), 1)
})

test('pause at the deadline finishes playback before presenting a new neck cue', async () => {
  const { clock, visits, runtime, releases } = setup()
  const created = runtime.create({
    durationMs: 100,
    cues: [{ atMs: 80, frame: { neck: { yaw: 0.2, pitch: 0 } } }],
  })
  assert.ok(created.ok)
  const scene = created.value
  assert.ok((await scene.start()).ok)
  const playback = scene.play()
  clock.ms = 100
  assert.ok((await scene.pause()).ok)
  assert.equal(scene.status, 'finished')
  assert.ok((await playback).ok)
  assert.deepEqual(
    visits.map(({ frame }) => frame.neck),
    [undefined],
  )
  assert.equal(scene.positionMs, 100)
  assert.equal(releases(), 1)
})

for (const mode of ['playing', 'paused', 'static'] as const) {
  test(`a ${mode} neck scene detects lost ownership and releases output`, async () => {
    const clock = new Clock()
    const lost = new Error('neck ownership lost')
    let ownsNeck = true
    let closedWith: string | undefined
    const runtime = createSceneRuntime(
      {
        acquire: () => ({
          assertCurrent() {
            if (!ownsNeck) throw lost
          },
          present() {},
          close(reason) {
            closedWith = reason
          },
        }),
      },
      clock,
    )
    const frame = { neck: { yaw: 0.1, pitch: 0 } }
    const created = runtime.create(mode === 'static' ? frame : { durationMs: 2000, cues: [{ atMs: 0, frame }] })
    assert.ok(created.ok)
    const scene = created.value
    assert.ok((await scene.start()).ok)
    if (mode === 'paused') assert.ok((await scene.pause()).ok)
    await clock.advance(100)
    assert.equal(scene.lastError, undefined)
    ownsNeck = false
    await clock.advance(200)
    assert.deepEqual(scene.lastError, { code: 'output-failed', cause: lost })
    assert.equal(closedWith, 'interrupted')
    assert.equal(clock.time, undefined)
    ownsNeck = true
    const next = runtime.create(frame)
    assert.ok(next.ok)
    assert.ok((await next.value.start()).ok)
    assert.ok((await next.value.stop()).ok)
    assert.equal(clock.time, undefined)
  })
}

const nod = {
  durationMs: 320,
  cues: [
    { atMs: 0, frame: { neck: { yaw: 0, pitch: 0.25 } } },
    { atMs: 160, frame: { neck: { yaw: 0, pitch: 0 } } },
  ],
}

function sequenceFixture(supported = true, deferRelease = false, cancelError?: Error) {
  const clock = new Clock()
  const commands: unknown[] = []
  let finish!: (error?: unknown) => void
  const runtime = createSceneRuntime(
    {
      playNeckSequence(steps, duration, done) {
        if (!supported) return
        commands.push([...steps, duration])
        finish = done
        return () => {
          commands.push('cancel')
          if (!deferRelease) done(cancelError)
        }
      },
      acquire: () => ({
        present(_frame, atMs) {
          commands.push(atMs)
        },
        close() {},
      }),
    },
    clock,
  )
  const created = runtime.create(nod)
  assert.ok(created.ok)
  return { runtime, scene: created.value, commands, clock, finish: (error?: unknown) => finish(error) }
}

test('neck playback reserves immediately, keeps ownership and releases it for replay', async () => {
  const { scene, commands, runtime, clock, finish } = sequenceFixture()
  const other = runtime.create(nod)
  assert.ok(other.ok)
  const playing = scene.play()
  assert.ok((await scene.start()).ok)
  assert.deepEqual(commands, [[0, 0, 0.25, 160, 0, 0, 320]])
  assert.equal(scene.status, 'playing')
  assert.deepEqual(await other.value.play(), { ok: false, error: { code: 'busy' } })
  finish()
  assert.ok((await playing).ok)
  assert.equal(scene.positionMs, 320)
  const replay = scene.play()
  const cause = new Error('servo')
  clock.ms = 120
  finish(cause)
  clock.ms = 300
  assert.equal(scene.positionMs, 120)
  assert.deepEqual(await replay, { ok: false, error: { code: 'output-failed', cause } })
  assert.equal(scene.status, 'failed')
  const next = other.value.play()
  const stopping = other.value.stop()
  assert.equal(commands.at(-1), 'cancel')
  assert.ok((await stopping).ok)
  assert.deepEqual(await next, { ok: false, error: { code: 'canceled' } })
})

test('a failed first write on replay does not keep the previous end position', async () => {
  let fail = false
  const cause = new Error('first write')
  const runtime = createSceneRuntime(
    {
      playNeckSequence(_steps, _duration, done) {
        if (fail) throw cause
        done()
        return () => {}
      },
      acquire() {
        throw new Error('unexpected frame')
      },
    },
    new Clock(),
  )
  const created = runtime.create(nod)
  assert.ok(created.ok)
  const scene = created.value
  assert.ok((await scene.play()).ok)
  assert.equal(scene.positionMs, 320)
  fail = true
  assert.deepEqual(await scene.play(), { ok: false, error: { code: 'output-failed', cause } })
  assert.equal(scene.positionMs, 0)
})

test('pause and seek propagate a pending write error reported synchronously by cancel', async () => {
  for (const action of ['pause', 'seek']) {
    const cause = new Error('failed neck write')
    const { scene, clock, commands } = sequenceFixture(true, false, cause)
    const playing = scene.play()
    clock.ms = 90
    const transition = action === 'pause' ? scene.pause() : scene.seekTo(200)
    clock.ms = 250
    const failure = { ok: false, error: { code: 'output-failed', cause } }
    assert.deepEqual(await transition, failure)
    assert.deepEqual(await playing, failure)
    assert.equal(scene.status, 'failed')
    assert.equal(scene.positionMs, 90)
    assert.deepEqual(commands.slice(1), ['cancel'])
  }
})

test('pause and seek leave the sequence and continue with individual frames', async () => {
  for (const action of ['pause', 'seek']) {
    const { scene, clock, commands } = sequenceFixture()
    const playing = scene.play()
    clock.ms = 50
    if (action === 'pause') {
      assert.ok((await scene.pause()).ok)
      assert.equal(scene.status, 'paused')
      assert.equal(scene.positionMs, 50)
      assert.ok((await scene.start()).ok)
    } else {
      assert.ok((await scene.seekTo(200)).ok)
      assert.equal(scene.positionMs, 200)
    }
    assert.deepEqual(commands.slice(1, 3), ['cancel', action === 'pause' ? 50 : 200])
    await clock.advance(400)
    assert.ok((await playing).ok)
  }
})

for (const action of ['pause', 'seek', 'stop', 'close'] as const) {
  test(`${action} cancels neck writes immediately but waits for the torque release ACK`, async () => {
    for (const cause of [undefined, new Error('torque OFF timeout')]) {
      const { runtime, scene, commands, clock, finish } = sequenceFixture(true, true)
      const playing = scene.play()
      clock.ms = 50
      const transition = action === 'close' ? runtime.close() : action === 'seek' ? scene.seekTo(160) : scene[action]()
      assert.equal(commands.at(-1), 'cancel')
      let settled = false
      void transition.then(() => {
        settled = true
      })
      await clock.advance(500)
      assert.equal(settled, false)
      assert.equal(commands.length, 2)
      finish(cause)
      if (cause) {
        const failure = { ok: false, error: { code: 'output-failed', cause } }
        assert.deepEqual(await transition, failure)
        assert.deepEqual(await playing, failure)
        assert.equal(commands.length, 2)
      } else {
        assert.ok((await transition).ok)
        if (action === 'pause' || action === 'seek') {
          assert.equal(commands.at(-1), action === 'pause' ? 50 : 160)
          assert.ok((await scene.stop()).ok)
        }
        assert.deepEqual(await playing, { ok: false, error: { code: action === 'close' ? 'closed' : 'canceled' } })
      }
    }
  })
}

test('shutdown cancellation is distinct from a failed torque release', async () => {
  const { runtime, scene, finish } = sequenceFixture(true, true)
  const playing = scene.play()
  const closing = runtime.close()
  finish(new SceneOutputClosed())
  assert.ok((await closing).ok)
  assert.deepEqual(await playing, { ok: false, error: { code: 'closed' } })
})

test('a newer pose wins while pause or seek switches from a neck sequence to frames', async () => {
  for (const action of ['pause', 'seek']) {
    const lost = new Error('ownership lost')
    const commands: string[] = []
    let revision = 0
    const runtime = createSceneRuntime(
      {
        playNeckSequence(_steps, _duration, done) {
          return () => done()
        },
        captureNeckOwnership() {
          const current = revision
          return () => {
            if (revision !== current) throw lost
          }
        },
        acquire: () => ({
          present() {
            commands.push('frame')
          },
          close() {
            commands.push('release')
          },
        }),
      },
      new Clock(),
    )
    const created = runtime.create(nod)
    assert.ok(created.ok)
    const scene = created.value
    const playing = scene.play()
    const transition = action === 'pause' ? scene.pause() : scene.seekTo(160)
    revision++
    commands.push('new pose')
    const failure = { ok: false, error: { code: 'output-failed', cause: lost } }
    assert.deepEqual(await transition, failure)
    assert.deepEqual(await playing, failure)
    assert.deepEqual(commands, ['new pose', 'release'])
    const next = runtime.create({ neck: { yaw: 0, pitch: 0 } })
    assert.ok(next.ok)
    assert.ok((await next.value.start()).ok)
    assert.ok((await runtime.close()).ok)
    assert.deepEqual(commands, ['new pose', 'release', 'frame', 'release'])
  }
})

test('synchronous refusal releases the scene reservation and close cancels outstanding output', async () => {
  let busy = true
  let canceled = false
  const runtime = createSceneRuntime(
    {
      playNeckSequence(_steps, _duration, done) {
        if (busy) done(new SceneOutputBusy())
        return () => {
          canceled = true
          done()
        }
      },
      acquire() {
        throw new Error('unexpected frame')
      },
    },
    new Clock(),
  )
  const first = runtime.create(nod)
  const second = runtime.create(nod)
  assert.ok(first.ok && second.ok)
  assert.deepEqual(await first.value.play(), { ok: false, error: { code: 'busy' } })
  busy = false
  const result = second.value.play()
  const close = runtime.close()
  assert.equal(canceled, true)
  assert.ok((await close).ok)
  assert.deepEqual(await result, { ok: false, error: { code: 'closed' } })
})

test('unsupported or mixed timelines use ordinary scene playback', async () => {
  for (const supported of [false, true]) {
    const { runtime, commands, clock } = sequenceFixture(supported)
    const result = runtime.create(
      supported ? { ...nod, cues: [{ atMs: 0, frame: { ...nod.cues[0].frame, expression: 1 } }, nod.cues[1]] } : nod,
    )
    assert.ok(result.ok)
    const playing = result.value.play()
    await clock.advance(0)
    assert.deepEqual(commands, [0])
    await clock.advance(160)
    assert.deepEqual(commands, [0, 160])
    await clock.advance(320)
    assert.ok((await playing).ok)
  }
})

test('takes a snapshot of layered texture regions and rejects malformed layers', async () => {
  const { runtime, visits } = setup()
  const layer = { texture: 'hands.png', sourceX: 96, sourceY: 48, color: 'primary' as const }
  const object = { x: 0, y: 0, width: 32, height: 24, layers: [layer] }
  const created = runtime.create({ object })
  assert.ok(created.ok)
  layer.sourceX = 0
  object.layers.length = 0
  assert.ok((await created.value.start()).ok)
  assert.equal(visits[0].frame.object?.layers?.[0].sourceX, 96)
  await created.value.stop()
  for (const layers of [[], [null], [{ ...layer, sourceX: -1 }], [{ ...layer, color: 'red' }]]) {
    assert.deepEqual(runtime.create({ object: { ...object, layers } } as unknown as Frame), {
      ok: false,
      error: { code: 'invalid-timeline' },
    })
  }
})
