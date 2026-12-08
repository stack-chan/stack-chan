import assert from 'node:assert/strict'
import test from 'node:test'
import { Dult, DultMotion } from './dult.js'
import { Rotation } from './privacy.js'

function harness() {
  const replies = []
  let complete
  let time = 100
  const io = {
    modelId: Uint8Array.of(1, 2, 3), manufacturer: Uint8Array.of(65), model: Uint8Array.of(66),
    firmwareVersion: 0x12345678, motionReady: () => true, separated: () => true, now: () => time, identifier: () => new Uint8Array(18),
    startSound: (duration, done) => { assert.equal(duration, 12000); complete = done; return true },
    stopSound: () => {}, indicate: (connection, bytes) => replies.push([connection, ...bytes])
  }
  const service = new Dult(io)
  const write = (code, connection = 4) => {
    service.write(connection, Uint8Array.of(code, code >> 8))
    return replies.at(-1)
  }
  return { service, io, write, replies, finish: () => complete(), advance: ms => { time += ms } }
}

test('non-owner information requires separation, except for physical identifier consent', () => {
  const h = harness()
  assert.deepEqual(h.write(3), [4, 3, 8, 0, 0, 0, 0, 0, 1, 2, 3])
  assert.deepEqual(h.write(10), [4, 10, 8, 0x78, 0x56, 0x34, 0x12])
  h.io.separated = () => false
  for (const code of [3, 4, 5, 6, 7, 8, 9, 10, 11, 0x300, 0x301, 0x404]) {
    assert.deepEqual(h.write(code), [4, 2, 3, code & 255, code >> 8, 255, 255])
  }
  h.service.identify()
  h.advance(299999)
  assert.deepEqual(h.write(0x404), [4, 5, 4, ...new Uint8Array(18)])
  h.advance(1)
  assert.deepEqual(h.write(0x404), [4, 2, 3, 4, 4, 255, 255])
  h.service.identify()
  h.service.reset()
  assert.deepEqual(h.write(0x404), [4, 2, 3, 4, 4, 255, 255])
})

test('sound completion belongs to initiating connection and stale callbacks are ignored', () => {
  const h = harness()
  assert.deepEqual(h.write(0x300), [4, 2, 3, 0, 3, 0, 0])
  assert.deepEqual(h.write(0x300, 9), [9, 2, 3, 0, 3, 1, 0])
  assert.deepEqual(h.write(0x301, 9), [9, 2, 3, 1, 3, 1, 0])
  assert.deepEqual(h.write(0x301), [4, 3, 3])
  h.finish()
  assert.equal(h.replies.length, 4)
  h.write(0x300)
  h.finish()
  assert.deepEqual(h.replies.at(-1), [4, 3, 3])
  h.write(0x300)
  h.service.disconnect(4)
  h.finish()
  assert.equal(h.replies.length, 7)
  h.service.identify()
  h.write(0x300)
  h.service.stopByUser()
  assert.deepEqual(h.replies.at(-1), [4, 3, 3])
  assert.equal(h.write(0x404)[1], 5)
})

test('malformed commands and missing registered product data do not activate sound', () => {
  const h = harness()
  h.service.write(4, Uint8Array.of(0, 3, 17))
  assert.deepEqual(h.replies, [[4, 2, 3, 0, 3, 3, 0]])
  h.io.modelId = undefined
  assert.equal(h.service.ready, false)
  h.write(0x300)
  assert.equal(h.replies.length, 1)
})

test('EID and NRPA change together after jitter; separated address remains fixed for a day', () => {
  let seed = 0
  const entropy = n => n === 1 ? Uint8Array.of(255) : new Uint8Array(n).fill(++seed)
  const r = new Rotation(entropy)
  const first = r.update(0, false)
  assert.equal(first.changed, true)
  assert.deepEqual(r.update(1227, false).address, first.address)
  assert.equal(r.update(1227, false).changed, false)
  const second = r.update(1228, false)
  assert.equal(second.eidTime, 1024)
  assert.notDeepEqual(second.address, first.address)
  const sep = r.update(1300, true)
  assert.deepEqual(sep.address, second.address)
  assert.equal(r.update(5000, true).eidTime, 4096)
  assert.deepEqual(r.update(87699, true).address, sep.address)
  const reboot = new Rotation(entropy)
  assert.deepEqual(reboot.update(87699, true, sep).address, sep.address)
  const tomorrow = reboot.update(87700, true)
  assert.notDeepEqual(tomorrow.address, sep.address)
  assert.notDeepEqual(reboot.update(87701, false).address, tomorrow.address)
})

test('separation persists the random alarm deadline, polls motion and backs off after ten sounds', () => {
  const times = []
  const deadlines = []
  let angle = 0
  let sounds = 0
  let sleeps = 0
  const io = {
    random: () => 0.5,
    sample: () => { times.push(angle); return { x: Math.sin(angle), y: 0, z: Math.cos(angle) } },
    ring: () => { sounds++; return true },
    sleep: () => { sleeps++ },
    saveDue: value => deadlines.push(value),
  }
  const h = new DultMotion(io)
  h.tick(0, true)
  const start = 16 * 3600000
  assert.deepEqual(deadlines, [start / 1000])
  const afterRestart = new DultMotion(io)
  afterRestart.tick(start - 1, true, deadlines[0])
  assert.equal(times.length, 0)
  afterRestart.tick(start, true, deadlines[0])
  angle += 9 * Math.PI / 180
  afterRestart.tick(start + 10000, true)
  assert.equal(sounds, 0)
  angle += 2 * Math.PI / 180
  afterRestart.tick(start + 20000, true)
  assert.equal(sounds, 1)
  for (let i = 1; i <= 9; i++) {
    angle += 11 * Math.PI / 180
    afterRestart.tick(start + 20000 + 500 * i, true)
  }
  assert.equal(sounds, 10)
  assert.equal(sleeps, 1)
  assert.equal(deadlines[1], Math.ceil((start + 24500 + 6 * 3600000) / 1000))
  afterRestart.tick(start + 25000, true)
  assert.equal(times.length, 12)
  afterRestart.tick(start + 26000, false)
  assert.equal(deadlines.at(-1), undefined)
})
