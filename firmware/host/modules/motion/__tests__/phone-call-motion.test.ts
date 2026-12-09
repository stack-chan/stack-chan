import assert from 'node:assert/strict'
import test from 'node:test'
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
