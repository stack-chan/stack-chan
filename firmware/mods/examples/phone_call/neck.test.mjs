import assert from 'node:assert/strict'
import test from 'node:test'
import { createNeck } from './neck.js'

function fixture(acquire) {
  const writes = [],
    acks = [],
    timers = new Map()
  let ticks = 0,
    releases = 0
  const lease = {
    readRotation: () => ({ ok: true, value: rotation }),
    setPose(target, duration) {
      writes.push({ target, duration })
      return { ok: true }
    },
    close() {
      releases++
    },
  }
  const rotation = { y: (127 * Math.PI) / 180, p: (-84 * Math.PI) / 180, r: 0 }
  const motion = {
    pose: { body: { position: {}, rotation } },
    acquireTorque: () => acquire?.(lease) ?? { ok: true, value: lease },
  }
  const neck = createNeck({
    callId: 'new',
    motion,
    now: () => ticks,
    elapsed: (a, b) => b - a,
    arm(fn, delay) {
      timers.set(fn, ticks + delay)
      return fn
    },
    cancel: (fn) => timers.delete(fn),
    log() {},
    ack: (seq, applied) => acks.push([seq, applied]),
  })
  return {
    writes,
    acks,
    neck,
    rotation,
    releases: () => releases,
    move: (seq, pan, tilt, callId = 'new') => neck.receive({ type: 'neck', callId, seq, pan, tilt }),
    tick(ms) {
      ticks += ms
      for (const [fn, end] of timers)
        if (end <= ticks) {
          timers.delete(fn)
          fn()
        }
    },
  }
}

test('device bounds axes, servo travel and send rate, and releases torque on silence', async () => {
  const f = fixture()
  await f.move(1, 1, 1)
  await f.move(1, 1, 0, 'old')
  await f.move(1, 2, 0)
  assert.equal(f.writes.length, 0)
  await f.move(1, 1, 0)
  await f.move(2, 0, 1)
  assert.equal(f.writes.length, 1)
  assert.ok(f.writes[0].target.rotation.y <= (128 * Math.PI) / 180)
  assert.ok((f.writes[0].target.rotation.y - f.rotation.y) / f.writes[0].duration <= (20 * Math.PI) / 180)
  assert.deepEqual(f.acks, [
    [1, true],
    [2, false],
  ])
  f.tick(100)
  await f.move(2, 0, 1)
  assert.equal(f.writes.length, 1)
  await f.move(3, 0, 1)
  assert.ok(f.writes[1].target.rotation.p >= (-85 * Math.PI) / 180)
  f.tick(299)
  assert.equal(f.releases(), 0)
  f.tick(1)
  assert.equal(f.releases(), 1)
  await f.move(4, 1, 0)
  assert.equal(f.writes.length, 2)
  await f.neck.receive({ type: 'stop', callId: 'new', seq: 5 })
  await f.move(6, -1, 0)
  assert.equal(f.writes.length, 3)
  await f.neck.close()
  f.tick(100)
  await f.move(7, 1, 0)
  assert.equal(f.writes.length, 3)
})

test('stop and disconnect invalidate an acquisition that completes late', async () => {
  for (const reason of ['stop', 'disconnect']) {
    const acquired = Promise.withResolvers()
    let held
    const f = fixture((lease) => {
      held = lease
      return acquired.promise
    })
    const pending = f.move(1, 1, 0)
    const closing = reason === 'stop' ? f.neck.receive({ type: 'stop', callId: 'new', seq: 2 }) : f.neck.close()
    acquired.resolve({ ok: true, value: held })
    await pending
    await closing
    assert.equal(f.writes.length, 0)
    assert.equal(f.releases(), 1)
  }
})
