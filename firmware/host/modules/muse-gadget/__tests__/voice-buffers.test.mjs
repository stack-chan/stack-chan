import assert from 'node:assert/strict'
import test from 'node:test'
import { voiceBuffers } from '../voice-buffers.js'

test('mic wrap, release before polling and an interrupted press preserve the new PCM', () => {
  const main = voiceBuffers()
  const worker = voiceBuffers(main.shared)
  const received = []
  const core = {
    capture(bytes) {
      received.push([bytes[0], bytes.length])
    },
    talk(held) {
      received.push(held)
    },
  }
  main.talk(1, true)
  main.capture(new Uint8Array(65532).fill(1))
  assert.throws(() => main.capture(new Uint8Array(8)))
  worker.transfer(core)
  main.capture(new Uint8Array(2).fill(2))
  main.talk(1, false)
  main.talk(2, true)
  main.capture(new Uint8Array(8).fill(3))
  main.talk(2, false)
  worker.transfer(core)
  worker.transfer(core)
  assert.deepEqual(received, [[1, 65532], true, [3, 2], [3, 6], false])
})

test('old PCM after interrupt and PCM before a flush cannot reach the new turn', () => {
  const main = voiceBuffers()
  const worker = voiceBuffers(main.shared)
  const out = new Uint8Array(4092)
  function write(press, value) {
    const data = [2, null]
    worker.publish(
      {
        read(buf) {
          buf.fill(value)
          return data.shift()
        },
      },
      press,
    )
  }
  write(1, 1)
  main.discard()
  write(1, 2)
  write(2, 3)
  assert.equal(main.read(2, out), 2)
  assert.equal(out[0], 3)
  assert.equal(main.read(2, out), null)
  write(2, 4)
  worker.flush(2)
  write(2, 5)
  assert.equal(main.takeFlush(), 2)
  assert.equal(main.read(2, out), 2)
  assert.equal(out[0], 5)
  assert.equal(main.read(2, out), null)
  assert.equal(main.read(2, out), undefined)
  main.stop()
  assert.equal(worker.stopped(), true)
})

test('backpressure prevents reading or overwriting a full speaker queue', () => {
  const main = voiceBuffers()
  const worker = voiceBuffers(main.shared)
  const out = new Uint8Array(4092)
  let writes = 0
  const core = {
    read(buf) {
      buf.fill(++writes)
      return buf.length
    },
  }
  for (let i = 0; i < 50; i++) worker.publish(core, 1)
  const capacity = writes
  assert.ok(capacity > 0 && capacity * 4092 <= 49152)
  worker.publish(core, 1)
  assert.equal(writes, capacity)
  for (let i = 1; i <= capacity; i++) {
    assert.equal(main.read(1, out), out.length)
    assert.equal(out[0], i)
  }
  assert.equal(main.read(1, out), undefined)
  worker.publish(core, 1)
  main.read(1, out)
  assert.equal(out[0], capacity + 1)
})
