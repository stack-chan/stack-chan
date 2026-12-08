import assert from 'node:assert/strict'
import test from 'node:test'
import { createNeck } from './neck.js'

function fixture(acquire, receipt) {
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
    receipt,
    ack: (seq, applied) => acks.push([seq, applied]),
  })
  return {
    writes,
    acks,
    neck,
    rotation,
    releases: () => releases,
    move: (seq, pan, tilt, callId = 'new') => neck.receive({ type: 'neck', callId, seq, pan, tilt }),
    elapseWithoutTimers(ms) { ticks += ms },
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
    await Promise.resolve()
    const closing = reason === 'stop' ? f.neck.receive({ type: 'stop', callId: 'new', seq: 2 }) : f.neck.close()
    acquired.resolve({ ok: true, value: held })
    await pending
    await closing
    assert.equal(f.writes.length, 0)
    assert.equal(f.releases(), 1)
  }
})

test('validated directions and stop are received while hardware feedback is pending', async () => {
  const receipts = []
  const feedback = Promise.withResolvers()
  const f = fixture(lease => {
    lease.readRotation = () => feedback.promise
    return { ok: true, value: lease }
  }, seq => receipts.push(seq))
  const moving = f.move(1, 1, 0)
  assert.deepEqual(receipts, [1])
  assert.deepEqual(f.acks, [])
  await Promise.resolve()
  await Promise.resolve()
  const stop = f.neck.receive({ type: 'stop', seq: 2, callId: 'new' })
  assert.deepEqual(receipts, [1, 2])
  feedback.resolve({ ok: true, value: f.rotation })
  await Promise.all([moving, stop])
  assert.equal(f.writes.length, 0)
  assert.ok(f.acks.some(([seq, applied]) => seq === 1 && !applied))
  assert.ok(f.acks.some(([seq, applied]) => seq === 2 && applied))
})

test('watchdog invalidates new steps without interleaving torque writes with the current servo command', async () => {
  const readStarted = Promise.withResolvers()
  const write = Promise.withResolvers()
  const events = []
  const f = fixture(lease => {
    lease.setPose = () => {
      events.push('position')
      readStarted.resolve()
      return write.promise
    }
    lease.close = () => { events.push('release') }
    return { ok: true, value: lease }
  })
  const moving = f.move(1, 1, 0)
  await readStarted.promise
  f.tick(300)
  await f.move(2, 1, 0)
  assert.deepEqual(events, ['position'])
  assert.deepEqual(f.acks, [[2, false]])
  write.resolve({ ok: true })
  await moving
  await f.neck.close()
  assert.deepEqual(events, ['position', 'release'])
})

test('hold renews only the currently live step and cannot cause another write or revive timed-out torque', async () => {
  const f = fixture()
  const hold = (seq, callId = 'new') => f.neck.receive({ type: 'hold', callId, seq })
  await hold(1)
  assert.equal(f.writes.length, 0)
  await f.move(1, 1, 0)
  f.tick(200)
  await hold(1)
  f.tick(200)
  assert.equal(f.releases(), 0)
  assert.equal(f.writes.length, 1)
  await hold(1, 'old')
  await hold(0)
  await hold(2)
  f.elapseWithoutTimers(101)
  await hold(1)
  assert.equal(f.releases(), 1)
  await f.move(2, 1, 0)
  assert.equal(f.writes.length, 1)
  await f.neck.receive({ type: 'stop', callId: 'new', seq: 3 })
  await hold(3)
  assert.equal(f.writes.length, 1)
  await f.move(4, 1, 0)
  await f.neck.close()
  await hold(4)
  assert.equal(f.writes.length, 2)
  assert.equal(f.releases(), 2)
})
