import assert from 'node:assert/strict'
import { readFile } from 'node:fs/promises'
import test from 'node:test'

// Node has no embedded timer module. These tests use the board's reset-free wiring.
const source = await readFile(new URL('./host/si12t.js', import.meta.url), 'utf8')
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

test('polls all three head electrodes without replacing unchanged snapshots', () => {
  let bits = 0
  let reads = 0
  const driver = panel((register) => {
    assert.equal(register, 0x10)
    reads++
    return bits
  })
  for (bits = 0; bits < 64; bits++) {
    const sample = driver.sample()
    const expected = [bits % 4, Math.floor(bits / 4) % 4, Math.floor(bits / 16)]
    assert.deepEqual(sample, expected)
    assert.ok(Object.isFrozen(sample))
    bits += 192
    assert.equal(driver.sample(), sample)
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
  assert.equal(driver.sample(), before)
  driver.configure({ channels: 5 })
  assert.deepEqual(driver.sample(), [0, 1, 2, 3, 3])
  driver.configure({ channels: 3 })
  assert.deepEqual(driver.sample(), [0, 1, 2])
})
