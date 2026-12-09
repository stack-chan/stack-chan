import assert from 'node:assert/strict'
import test from 'node:test'
import { YawPWM } from '../phone-call/yaw-pwm.js'

test('yaw PWM survives an interrupted mode change and restores the original limits and lock', async () => {
  const registers = new Uint8Array(64)
  const limits = [0, 19, 3, 231]
  registers.set(limits, 9)
  registers.set([1, 244], 56)
  let journal: string | undefined
  const writes: [number, number[]][] = []
  const io = {
    read: async (address: number, length: number) => Array.from(registers.slice(address, address + length)),
    write: async (address: number, bytes: number[]) => {
      if (address === 9) {
        assert.ok(journal)
        assert.equal(registers[40], 0)
        assert.equal(registers[48], 1)
      }
      registers.set(bytes, address)
      writes.push([address, [...bytes]])
    },
    load: () => journal,
    save: (value: string) => {
      journal = value
    },
    clear: () => {
      journal = undefined
    },
    log() {},
  }
  const yaw = new YawPWM(io)
  await yaw.prepare()
  await yaw.write(-48, () => true)
  await yaw.write(-48, () => true)
  assert.equal(writes.filter(([address, bytes]) => address === 44 && bytes[0] === 4 && bytes[1] === 48).length, 1)
  const restarted = new YawPWM(io)
  const read = io.read
  let failOnce = true
  io.read = async (address, length) => {
    if (address === 9 && failOnce) {
      failOnce = false
      throw new Error('Interrupted recovery')
    }
    return read(address, length)
  }
  await assert.rejects(restarted.stop(), /Interrupted recovery/)
  assert.ok(journal)
  assert.equal(registers[40], 0)
  await restarted.stop()
  assert.deepEqual(Array.from(registers.slice(9, 13)), limits)
  assert.deepEqual(Array.from(registers.slice(42, 46)), [0, 0, 0, 0])
  assert.equal(registers[48], 0)
  assert.equal(registers[40], 0)
  assert.equal(journal, undefined)
})

test('yaw cleanup power-cycles once after persistent lost replies and restores without restarting motion', async () => {
  const registers = new Uint8Array(64)
  const limits = [0, 20, 3, 235]
  registers.set(limits, 9)
  registers.set([2, 0], 56)
  registers[48] = 1
  let journal: string | undefined
  let offline = false
  let resets = 0
  const yaw = new YawPWM({
    async read(address, length) {
      if (offline) throw new Error('No servo reply')
      return Array.from(registers.slice(address, address + length))
    },
    async write(address, values) {
      if (!offline) registers.set(values, address)
    },
    async resetPower() {
      resets++
      offline = false
      registers[40] = 0
      registers.fill(0, 44, 46)
    },
    load: () => journal,
    save: (value) => {
      journal = value
    },
    clear: () => {
      journal = undefined
    },
    log() {},
  })
  await yaw.prepare()
  await yaw.write(128, () => true)
  offline = true
  const stopped = yaw.stop()
  const stale = assert.rejects(
    yaw.write(-112, () => true),
    /Invalid PWM state/,
  )
  await stopped
  await stale
  assert.equal(resets, 1)
  assert.equal(registers[40], 0)
  assert.deepEqual(Array.from(registers.slice(44, 46)), [0, 0])
  assert.deepEqual(Array.from(registers.slice(9, 13)), limits)
  assert.equal(registers[48], 1)
  assert.equal(journal, undefined)
  await yaw.prepare()
  await yaw.write(-112, () => true)
  assert.deepEqual(Array.from(registers.slice(44, 46)), [4, 112])
})

test('a legacy yaw recovery journal repairs limits in persistent memory', async () => {
  const registers = new Uint8Array(64)
  registers[48] = 1
  registers.set([1, 244], 56)
  const limits = [0, 20, 3, 235]
  let persistedLimits = [0, 0, 0, 0]
  let journal: string | undefined = JSON.stringify([1, ...limits])
  const yaw = new YawPWM({
    async read(address, length) {
      return Array.from(registers.slice(address, address + length))
    },
    async write(address, values) {
      registers.set(values, address)
      if (address === 9 && registers[48] === 0) persistedLimits = [...values]
    },
    load: () => journal,
    save: (value) => {
      journal = value
    },
    clear: () => {
      journal = undefined
    },
    log() {},
  })
  await yaw.stop()
  assert.deepEqual(persistedLimits, limits)
  assert.equal(registers[48], 1)
  assert.equal(registers[40], 0)
  assert.equal(journal, undefined)
})

test('closing PWM mode with yaw behind its position range leaves yaw unpowered and does not write a goal', async () => {
  const limits = [0, 20, 3, 235]
  const registers = new Uint8Array(64)
  registers.set(limits, 9)
  registers[48] = 1
  registers.set([3, 132], 56)
  let journal: string | undefined
  let positionWrites = 0
  const yaw = new YawPWM({
    async read(address, length) {
      if (address === 56) throw new Error('Position unavailable in the blind zone')
      return Array.from(registers.slice(address, address + length))
    },
    async write(address, values) {
      if (address === 42) positionWrites++
      registers.set(values, address)
    },
    load: () => journal,
    save: (value) => {
      journal = value
    },
    clear: () => {
      journal = undefined
    },
    log() {},
  })
  await yaw.prepare()
  await yaw.write(128, () => true)
  await yaw.stop()
  assert.equal(registers[40], 0)
  assert.deepEqual(Array.from(registers.slice(44, 46)), [0, 0])
  assert.deepEqual(Array.from(registers.slice(9, 13)), limits)
  assert.equal(registers[48], 1)
  assert.equal(positionWrites, 0)
  assert.equal(journal, undefined)
})
