import assert from 'node:assert/strict'
import test from 'node:test'
import { guardedServoRead } from '../internal/guarded-servo-read.js'
import { ServoReadWindow } from '../internal/servo-read-window.js'
import { motionOutcome } from '../phone-call/motion-outcome.js'

const angle = (y: number, p = -21.8) => ({ y: (y * Math.PI) / 180, p: (p * Math.PI) / 180 })

test('a torque or position reply must match the waiting servo, length, status and checksum', () => {
  const window = new ServoReadWindow()
  const push = (bytes: number[]) => bytes.map((byte) => window.push(byte)).filter((value) => value !== undefined)
  assert.ok(window.begin(1, 2))
  assert.equal(window.begin(2, 1), false)
  assert.deepEqual(push([255, 255, 1, 3, 248, 15, 250]), [])
  assert.deepEqual(push([0x7e, 255, 255, 255, 1, 4, 0, 1, 0x77, 0x82]), [Uint8Array.of(1, 0x77)])
  assert.equal(window.waiting, false)
  assert.ok(window.begin(1, 2))
  assert.deepEqual(push([255, 255, 1, 4, 248, 119, 130, 255, 255, 1, 4, 0, 1, 118, 131]), [Uint8Array.of(1, 118)])

  assert.ok(window.begin(2, 1))
  assert.deepEqual(push([255, 255, 2, 3, 0, 0x61, 255]), [])
  assert.deepEqual(push([255, 255, 2, 3, 0]), [])
  window.reset(2)
  assert.ok(window.begin(2, 1))
  assert.deepEqual(push([0, 250]), [])
  assert.deepEqual(push([255, 255, 2, 3, 0, 0, 250]), [Uint8Array.of(0)])
})

test('measured results distinguish bounded partial motion from stalled, reversed and unsafe travel', () => {
  const start = angle(-19),
    target = angle(-24)
  assert.equal(motionOutcome(start, target, angle(-22.1)), 'partial')
  assert.equal(motionOutcome(angle(-22.8), angle(-27.8), angle(-26.5)), 'partial')
  assert.equal(motionOutcome(start, target, angle(-23.7)), 'reached')
  assert.equal(motionOutcome(start, target, start), 'stalled')
  assert.equal(motionOutcome(start, target, angle(-18)), 'reversed')
  assert.equal(motionOutcome(start, target, angle(-26)), 'overshot')
  assert.equal(motionOutcome(start, target, angle(-24, -18)), 'drift')
  assert.equal(motionOutcome(start, start, start), 'at-limit')
  assert.equal(motionOutcome(start, start, angle(NaN)), 'invalid')
})

test('guarded servo reads can recover a fourth read and never restart once their time budget has elapsed', () => {
  for (const starvation of [false, true]) {
    const attempts: number[] = []
    const result: string[] = []
    let tick = 0
    guardedServoRead({
      initialDelay: 18,
      elapsed: () => tick,
      schedule(callback, delay) {
        tick += delay
        callback()
      },
      request(timeout, success, failure) {
        attempts.push(timeout)
        tick += starvation ? 300 : timeout
        if (attempts.length === 4) success(Uint8Array.of(1))
        else failure(new Error('missing'))
      },
      retryable: () => true,
      done: (_, count) => result.push(`ok ${count}`),
      fail: () => result.push('timeout'),
    })
    assert.deepEqual(result, [starvation ? 'timeout' : 'ok 4'])
    assert.equal(attempts.length, starvation ? 1 : 4)
    if (!starvation) assert.ok(tick <= 260)
  }
})
test('a busy bus and late readback cannot trigger a new servo read', () => {
  for (const late of [false, true]) {
    let attempts = 0
    let tick = 0
    let failed = false
    guardedServoRead({
      initialDelay: 2,
      elapsed: () => tick,
      schedule(callback, delay) {
        tick += delay
        callback()
      },
      request(_timeout, received, failure) {
        attempts++
        if (late) {
          tick += 300
          received(Uint8Array.of(1))
        } else failure(new Error('busy'))
      },
      retryable: () => false,
      done: () => assert.fail('stale or busy'),
      fail: () => {
        failed = true
      },
    })
    assert.equal(attempts, 1)
    assert.equal(failed, true)
  }
})

test('delayed first torque read can still verify the register while stale position reads expire', () => {
  for (const [torqueReadback, wake, allowed] of [
    [true, 291, true],
    [false, 291, false],
    [true, 600, false],
  ] as const) {
    let elapsed = 0
    let requests = 0
    let verified = false
    guardedServoRead({
      torqueReadback,
      initialDelay: 18,
      elapsed: () => elapsed,
      schedule(fn) {
        elapsed = wake
        fn()
      },
      request(_timeout, success) {
        requests++
        success(Uint8Array.of(1))
      },
      retryable: () => true,
      done: () => {
        verified = true
      },
      fail: () => {},
    })
    assert.equal(verified, allowed)
    assert.equal(requests, Number(allowed))
  }
})
