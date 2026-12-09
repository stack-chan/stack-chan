import assert from 'node:assert/strict'
import test from 'node:test'
import { createNeck } from './neck.js'

function fixture(acquire, receipt, observe, yawFault, readVerticalAngularSpeed) {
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
    observe,
    yawFault,
    readVerticalAngularSpeed,
    ack: (seq, applied) => acks.push([seq, applied]),
  })
  return {
    writes,
    acks,
    neck,
    rotation,
    releases: () => releases,
    move: (seq, pan, tilt, callId = 'new') => neck.receive({ type: 'neck', callId, seq, pan, tilt }),
    elapseWithoutTimers(ms) {
      ticks += ms
    },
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
  f.tick(f.writes[0].duration * 1000)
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
  const f = fixture(
    (lease) => {
      lease.readRotation = () => feedback.promise
      return { ok: true, value: lease }
    },
    (seq) => receipts.push(seq),
  )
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
  const f = fixture((lease) => {
    lease.setPose = () => {
      events.push('position')
      readStarted.resolve()
      return write.promise
    }
    lease.close = () => {
      events.push('release')
    }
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

const settle = () => new Promise((resolve) => setImmediate(resolve))
const tap = (f, seq, pan = -1, tilt = 0, callId = 'new') => f.neck.receive({ type: 'step', callId, seq, pan, tilt })

test('a tap waits for fresh feedback beyond the hold watchdog, applies a single bounded target, and holds torque for its travel time', async () => {
  const feedback = Promise.withResolvers()
  const receipts = []
  const f = fixture(
    (lease) => {
      lease.readRotation = () => feedback.promise
      return { ok: true, value: lease }
    },
    (seq) => receipts.push(seq),
  )
  await tap(f, 1, 1, 1)
  await tap(f, 1, 0, 1, 'old')
  assert.deepEqual(receipts, [])
  const applied = tap(f, 1)
  assert.deepEqual(receipts, [1])
  await settle()
  f.tick(400)
  await tap(f, 1)
  await tap(f, 2)
  assert.deepEqual(f.acks, [[2, false]])
  feedback.resolve({ ok: true, value: f.rotation })
  await settle()
  assert.equal(f.writes.length, 1)
  assert.ok(Math.abs(f.writes[0].target.rotation.y - (f.rotation.y - (5 * Math.PI) / 180)) < 1e-10)
  assert.equal(f.writes[0].duration, 0.25)
  assert.deepEqual(f.acks, [[2, false]])
  f.tick(249)
  assert.equal(f.releases(), 0)
  f.tick(1)
  await applied
  assert.equal(f.releases(), 1)
  assert.deepEqual(f.acks, [
    [2, false],
    [1, true],
  ])
  assert.equal(f.writes.length, 1)
})

test('a verified pitch tap starts releasing immediately and only acknowledges once the release finishes', async () => {
  const travel = Promise.withResolvers()
  const release = Promise.withResolvers()
  let releasing = false
  const f = fixture((lease) => {
    lease.readPitch = () => ({ ok: true, value: (-45 * Math.PI) / 180 })
    lease.setPitch = () => travel.promise
    lease.close = () => {
      releasing = true
      return release.promise
    }
    return { ok: true, value: lease }
  })

  const moving = tap(f, 1, 0, 1)
  await settle()
  f.tick(300)
  travel.resolve({ ok: true })
  await settle()
  assert.equal(releasing, true)
  assert.deepEqual(f.acks, [])

  release.resolve({ ok: true })
  await moving
  assert.deepEqual(f.acks, [[1, true]])
})
test('expiry, stop and disconnect prevent a late torque acquisition from dispatching a tap', async () => {
  for (const reason of ['timer', 'late-timer', 'stop', 'close']) {
    const acquired = Promise.withResolvers()
    let held
    const f = fixture((lease) => {
      held = lease
      return acquired.promise
    })
    const moving = tap(f, 1)
    await settle()
    let stopping
    if (reason === 'timer') f.tick(2000)
    if (reason === 'late-timer') f.elapseWithoutTimers(2001)
    if (reason === 'stop') stopping = f.neck.receive({ type: 'stop', seq: 2, callId: 'new' })
    if (reason === 'close') stopping = f.neck.close()
    acquired.resolve({ ok: true, value: held })
    await Promise.all([moving, stopping])
    assert.equal(f.writes.length, 0)
    assert.equal(f.releases(), 1)
    assert.deepEqual(
      f.acks.filter(([s]) => s === 1),
      reason === 'close' ? [] : [[1, false]],
    )
  }
})

test('expired feedback cannot move a tap after the deadline, even before the timer callback runs', async () => {
  const feedback = Promise.withResolvers()
  const f = fixture((lease) => {
    lease.readRotation = () => feedback.promise
    return { ok: true, value: lease }
  })
  const moving = tap(f, 1)
  await settle()
  f.elapseWithoutTimers(2000)
  feedback.resolve({ ok: true, value: f.rotation })
  await moving
  assert.equal(f.writes.length, 0)
  assert.equal(f.releases(), 1)
  assert.deepEqual(f.acks, [[1, false]])
})

test('stop during travel cancels the remaining torque hold and no stale timer releases the next owner', async () => {
  const f = fixture()
  const moving = tap(f, 1, 1)
  await settle()
  assert.ok(f.writes[0].target.rotation.y <= (128 * Math.PI) / 180)
  const stopping = f.neck.receive({ type: 'stop', seq: 2, callId: 'new' })
  await Promise.all([moving, stopping])
  assert.equal(f.releases(), 1)
  f.tick(201)
  const next = tap(f, 3)
  await settle()
  f.tick(49)
  assert.equal(f.releases(), 1)
  f.tick(201)
  await next
  assert.equal(f.releases(), 2)
})

test('a tap reports sampled encoder angles even when they differ from the target', async () => {
  const samples = []
  const f = fixture(undefined, undefined, (...args) => samples.push(args))
  const moving = tap(f, 1)
  await settle()
  f.tick(250)
  await moving
  assert.equal(samples.length, 1)
  const [seq, before, target, after] = samples[0]
  assert.equal(seq, 1)
  assert.equal(after.y, before.y)
  assert.notEqual(after.y, target.y)
  assert.equal(f.releases(), 1)
})

const yaw = (f, seq, velocity, callId = 'new') => f.neck.receive({ type: 'yaw', seq, velocity, callId })

function pwmFixture(configure = () => {}, readVerticalAngularSpeed) {
  const commands = [],
    faults = []
  let speed = 0,
    samples = 0
  const f = fixture(
    (lease) => {
      lease.prepareYawPWM = () => {
        commands.push('prepare')
        return { ok: true }
      }
      lease.readYawSpeed = () => {
        samples++
        return { ok: true, value: speed }
      }
      lease.writeYawPWM = (v) => {
        commands.push(v)
        return { ok: true }
      }
      configure(lease, commands)
      return { ok: true, value: lease }
    },
    undefined,
    undefined,
    (seq, reason) => faults.push([seq, reason]),
    readVerticalAngularSpeed,
  )
  f.rotation.y = 0
  return {
    ...f,
    commands,
    faults,
    samples: () => samples,
    speed: (v) => {
      speed = (v * Math.PI) / 180
    },
  }
}

test('same yaw input only renews the deadman; speed changes write once and reversal brakes first', async () => {
  const f = pwmFixture()
  await yaw(f, 1, NaN)
  await yaw(f, 1, 2)
  await yaw(f, 1, -1, 'old')
  await yaw(f, 1, 1)
  await settle()
  for (let seq = 2; seq <= 7; seq++) {
    f.tick(100)
    await yaw(f, seq, 1)
    await settle()
  }
  assert.ok(f.samples() > 1)
  assert.deepEqual(f.commands, ['prepare', 1])
  await yaw(f, 8, 0.5)
  await settle()
  await yaw(f, 9, -1)
  await settle()
  assert.deepEqual(f.commands, ['prepare', 1, 0.5, 0, -1])
  await yaw(f, 10, 0)
  f.tick(500)
  assert.equal(f.releases(), 0)
  await yaw(f, 9, -1)
  assert.deepEqual(f.commands, ['prepare', 1, 0.5, 0, -1, 0])
  await yaw(f, 11, 1)
  await settle()
  assert.deepEqual(f.commands, ['prepare', 1, 0.5, 0, -1, 0, 1])
  await f.neck.close()
  assert.equal(f.releases(), 1)
})

test('release, disconnect and expiry during PWM setup discard the pending nonzero command', async () => {
  for (const action of ['release', 'close', 'expiry']) {
    const preparation = Promise.withResolvers()
    const f = pwmFixture((lease) => {
      lease.prepareYawPWM = () => preparation.promise
    })
    await yaw(f, 1, 1)
    await settle()
    let end
    if (action === 'release') end = yaw(f, 2, 0)
    if (action === 'close') end = f.neck.close()
    if (action === 'expiry') {
      f.elapseWithoutTimers(301)
      await yaw(f, 2, 1)
    }
    preparation.resolve({ ok: true })
    await end
    await settle()
    assert.equal(f.releases(), 1)
    assert.deepEqual(f.commands, [])
    if (action === 'expiry') assert.deepEqual(f.acks.at(-1), [2, false])
  }
})

test('a preflight refusal refreshes servo feedback once while the caller still holds the control', async () => {
  let attempts = 0,
    reads = 0
  const f = pwmFixture((lease, commands) => {
    lease.readYawSpeed = () => {
      reads++
      return { ok: true, value: 0 }
    }
    lease.writeYawPWM = (velocity) => {
      if (++attempts === 1) return { ok: false, error: { message: 'Yaw feedback expired' } }
      commands.push(velocity)
      return { ok: true }
    }
  })
  await yaw(f, 1, 1)
  await settle()
  assert.deepEqual(f.commands, ['prepare'])
  f.tick(100)
  await settle()
  assert.equal(reads, 2)
  assert.deepEqual(f.commands, ['prepare', 1])
  await f.neck.close()
})

test('reversal during outstanding PWM write or feedback applies only the latest velocity after zero', async () => {
  for (const stage of ['read', 'write']) {
    const blocked = Promise.withResolvers()
    let reads = 0,
      writes = 0
    const f = pwmFixture((lease, commands) => {
      lease.readYawSpeed = () => (++reads === 2 && stage === 'read' ? blocked.promise : { ok: true, value: 0 })
      lease.writeYawPWM = (v) => {
        commands.push(v)
        return ++writes === 1 && stage === 'write' ? blocked.promise : { ok: true }
      }
    })
    await yaw(f, 1, 1)
    await settle()
    if (stage === 'read') {
      f.tick(100)
      await settle()
    }
    await yaw(f, 2, -0.25)
    await yaw(f, 3, -0.75)
    assert.deepEqual(f.commands, ['prepare', 1])
    blocked.resolve({ ok: true, value: 0 })
    await settle()
    assert.deepEqual(f.commands, ['prepare', 1, 0, -0.75])
    await f.neck.close()
  }
})

test('fresh heartbeats cannot mask a lost speed feedback, failed PWM write, overspeed or a stalled shaft', async () => {
  for (const reason of ['feedback', 'write', 'no-progress', 'speed']) {
    let reads = 0
    const f = pwmFixture((lease) => {
      if (reason === 'feedback') lease.readYawSpeed = () => (++reads === 1 ? { ok: true, value: 0 } : { ok: false })
      if (reason === 'write') lease.writeYawPWM = () => ({ ok: false })
    })
    await yaw(f, 1, 1)
    await settle()
    if (reason === 'speed') f.speed(38)
    for (let seq = 2; seq <= 14 && !f.faults.length; seq++) {
      f.tick(100)
      await yaw(f, seq, 1)
      await settle()
    }
    assert.equal(f.faults[0]?.[1], reason)
    assert.equal(f.releases(), 1)
    await yaw(f, 15, 1)
    assert.deepEqual(f.acks.at(-1), [15, false])
    await yaw(f, 16, 0)
    await yaw(f, 17, -1)
    await settle()
    assert.ok(f.acks.some(([seq, accepted]) => seq === 17 && accepted))
    await f.neck.close()
  }
})

test('fresh network updates cannot extend a blocked speed read past its monitoring deadline', async () => {
  let reads = 0
  const blocked = Promise.withResolvers()
  const f = pwmFixture((lease) => {
    lease.readYawSpeed = () => (++reads === 1 ? { ok: true, value: 0 } : blocked.promise)
  })
  await yaw(f, 1, 1)
  await settle()
  for (let seq = 2; seq <= 8; seq++) {
    f.tick(100)
    await yaw(f, seq, 1)
    await settle()
  }
  assert.equal(f.faults[0]?.[1], 'feedback')
  blocked.resolve({ ok: true, value: 0 })
  await settle()
  assert.deepEqual(f.commands, ['prepare', 1])
  assert.equal(f.releases(), 1)
})

test('stop returns a negative acknowledgement when torque release cannot be confirmed', async () => {
  const f = fixture((lease) => {
    lease.close = () => ({ ok: false })
    return { ok: true, value: lease }
  })
  await f.move(1, 1, 0)
  await assert.rejects(f.neck.receive({ type: 'stop', seq: 2, callId: 'new' }))
  assert.deepEqual(f.acks.at(-1), [2, false])
})

test('pitch-only operation keeps yaw braked and reuses the same mode on the next gesture', async () => {
  const pitches = []
  const f = pwmFixture((lease) => {
    lease.readRotation = () => ({ ok: false, error: { message: 'Yaw behind calibrated range' } })
    lease.readPitch = () => ({ ok: true, value: (-84 * Math.PI) / 180 })
    lease.setPitch = (pitch) => {
      pitches.push(pitch)
      return { ok: true }
    }
  })
  await yaw(f, 1, 1)
  await settle()
  await yaw(f, 2, 0)
  const step = f.neck.receive({ type: 'step', callId: 'new', seq: 3, pan: 0, tilt: -1 })
  await settle()
  f.tick(250)
  await step
  assert.equal(pitches.length, 1)
  assert.equal(f.writes.length, 0)
  assert.equal(f.releases(), 0)
  await yaw(f, 4, -1)
  await settle()
  await f.neck.close()
  assert.deepEqual(f.commands, ['prepare', 1, 0, -1])
  assert.equal(f.releases(), 1)
})

test('yaw expiry writes zero and requires release before the next command', async () => {
  const f = pwmFixture()
  await yaw(f, 1, 1)
  await settle()
  f.tick(300)
  await settle()
  await yaw(f, 2, -1)
  assert.deepEqual(f.acks.at(-1), [2, false])
  assert.deepEqual(f.commands, ['prepare', 1, 0])
  assert.equal(f.releases(), 0)
  await yaw(f, 3, 0)
  await yaw(f, 4, -1)
  await settle()
  assert.deepEqual(f.commands, ['prepare', 1, 0, -1])
  await f.neck.close()
})

test('a failed zero write releases the existing lease', async () => {
  const f = pwmFixture((lease, commands) => {
    lease.writeYawPWM = (v) => {
      commands.push(v)
      return { ok: v !== 0 }
    }
  })
  await yaw(f, 1, 1)
  await settle()
  await assert.rejects(yaw(f, 2, 0), /Yaw stop unconfirmed/)
  assert.deepEqual(f.acks.at(-1), [2, false])
  assert.equal(f.releases(), 1)
})

test('independent angular speed lets yaw continue across a servo speed spike and still stops overspeed', async () => {
  let gyro = 0
  const f = pwmFixture(
    (lease) => {
      lease.readYaw = lease.readRotation = () => {
        throw new Error('Absolute angle unavailable behind')
      }
    },
    () => gyro,
  )
  await yaw(f, 1, 1)
  await settle()
  assert.deepEqual(f.commands, ['prepare', 1])
  f.speed(200)
  gyro = 18
  for (let seq = 2; seq <= 14; seq++) {
    f.tick(100)
    await yaw(f, seq, 1)
    await settle()
  }
  assert.deepEqual(f.faults, [])
  gyro = 48
  for (let seq = 15; seq <= 19 && !f.faults.length; seq++) {
    f.tick(100)
    await yaw(f, seq, 1)
    await settle()
  }
  assert.equal(f.faults[0]?.[1], 'speed')
  await f.neck.close()
  assert.equal(f.releases(), 1)
})
