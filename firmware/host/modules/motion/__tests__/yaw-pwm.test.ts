import assert from 'node:assert/strict'
import test from 'node:test'
import { YawPWM } from '../phone-call/yaw-pwm.js'

test('yaw PWM survives an interrupted mode change and restores the original limits and lock', async () => {
  const registers = new Uint8Array(64)
  const limits = [0, 19, 3, 231]
  registers.set(limits, 9)
  registers.set([1, 244], 56)
  registers[48] = 1
  let journal: string | undefined
  const writes: [number, number[]][] = []
  const io = {
    read: async (address: number, length: number) => Array.from(registers.slice(address, address + length)),
    write: async (address: number, bytes: number[]) => {
      if (address === 9) {
        assert.ok(journal)
        assert.equal(registers[40], 0)
        assert.equal(registers[48], 0)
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
  assert.deepEqual(Array.from(registers.slice(42, 46)), [1, 244, 0, 0])
  assert.equal(registers[48], 1)
  assert.equal(registers[40], 0)
  assert.equal(journal, undefined)
})
