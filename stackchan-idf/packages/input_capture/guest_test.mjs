import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'

// Emit the capture wire format from a compiled guest and a synthetic host.
const bytes = readFileSync(process.argv[2])
assert.equal(bytes.toString('ascii', 0, 4), 'SCM1')
const pending = []
const listeners = new Set(), running = new Set()
let instance, clock
const line = record => console.log('physical-input: ' + record)
const imports = { stackchan: { call(op, ptr, size) {
  const words = new Int32Array(instance.exports.memory.buffer, ptr, size / 4)
  switch (op) {
    case 32: assert.equal(words[0], 60000); break
    case 121: case 122: {
      const set = op === 121 ? listeners : running
      if (words[1]) set.add(words[0])
      else set.delete(words[0])
      break
    }
    case 125:
      words.fill(0)
      if (pending.length) words.set(pending.shift())
      break
    case 127:
      if (words[0]) {
        assert.deepEqual([...listeners], [2,4])
        assert.deepEqual([...running], [2,4])
      }
      line(words[0] ? 'begin' : 'end')
      break
    case 128: {
      const [kind, code, ticks, pos, intensity, , tap, duration, movement, start] = words
      line(['event', ticks, kind, code, tap, duration, movement, start, pos, intensity, clock].join(' '))
      break
    }
    default: throw new Error('unexpected operation ' + op)
  }
  return 0
}}}
;({instance} = await WebAssembly.instantiate(bytes.subarray(20), imports))
const dispatch = event => assert.equal(instance.exports.stackchan_event(event), 0)
dispatch(3)
line('panel 100 3 0 0')
line('imu 100 0 -1 0')
line('panel 150 0 0 3')
line('imu 200 0 -1 0')
line('panel 200 0 0 0')
line('imu 300 0 -1 0')
pending.push([2,0,100,-100,3], [2,2,150,100,3], [2,1,200], [4,1,300])
clock = 301
dispatch(6)
dispatch(4)
dispatch(2)
assert.equal(listeners.size + running.size, 0)
