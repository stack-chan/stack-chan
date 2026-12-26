import assert from 'node:assert/strict'
import { readFile } from 'node:fs/promises'
import test from 'node:test'

// These tests inject a fake bus and do not use the embedded reset pin.
const source = await readFile(new URL('./si12t.js', import.meta.url), 'utf8')
const { default: Si12T } = await import(
  `data:text/javascript,${encodeURIComponent(source.replace(/import Timer from ['"]timer['"];?/, ''))}`
)

function panel(read) {
  class Bus {
    writeUint8() {}
    readUint8(register) {
      return read(register)
    }
  }
  return new Si12T({ sensor: { io: Bus } })
}

test('writes all 64 combinations into the caller buffer with one register read per poll', () => {
  let bits = 0
  let reads = 0
  const driver = panel((register) => {
    assert.equal(register, 0x10)
    reads++
    return bits
  })
  const sample = []
  for (bits = 0; bits < 64; bits++) {
    assert.equal(driver.sample(sample), sample)
    const expected = [bits % 4, Math.floor(bits / 4) % 4, Math.floor(bits / 16)]
    assert.deepEqual(sample, expected)
    bits += 192
    assert.equal(driver.sample(sample), sample)
    bits -= 192
    assert.deepEqual(sample, expected)
  }
  assert.equal(reads, 128)
})

test('recovers after a failed read and honors channel reconfiguration', () => {
  let fail = false
  const driver = panel((register) => {
    if (fail) throw new Error('bus')
    return register === 0x10 ? 0xe4 : 3
  })
  const before = driver.sample()
  fail = true
  assert.throws(() => driver.sample(), /bus/)
  fail = false
  const fresh = driver.sample()
  assert.deepEqual(fresh, before)
  assert.notEqual(fresh, before)
  const sample = [99, 99]
  driver.configure({ channels: 5 })
  assert.equal(driver.sample(sample), sample)
  assert.deepEqual(sample, [0, 1, 2, 3, 3])
  driver.configure({ channels: 3 })
  assert.equal(driver.sample(sample), sample)
  assert.deepEqual(sample, [0, 1, 2])
  assert.deepEqual(before, [0, 1, 2])
})
