import assert from 'node:assert/strict'
import { spawnSync } from 'node:child_process'
import { readFile } from 'node:fs/promises'

const [file, delegation] = process.argv.slice(2)
const binary = (await readFile(file)).subarray(20)
let instance, state = 0, time = 0n, opens = 0, closes = 0, network = 1, failTimer = false
const balloons = []
const decode = bytes => new TextDecoder().decode(bytes)
const call = (op, pointer, size) => {
  const bytes = Buffer.from(instance.exports.memory.buffer, pointer, size)
  const string = offset => decode(bytes.subarray(offset, bytes.indexOf(0, offset)))
  switch (op) {
    case 8: bytes.writeUInt32LE(network); break
    case 32:
      if (failTimer) { failTimer = false; return -5 }
      break
    case 27: case 79: case 374: break
    case 35: bytes.writeBigUint64LE(time); break
    case 256: balloons.push(decode(bytes.subarray(32))); break
    case 450: bytes.fill(0); bytes.writeUInt32LE(state); break
    case 453: ++closes; state = 3; break
    case 458:
      assert.equal(state, 0)
      assert.deepEqual([string(0), string(64), string(128), string(160)], [
        'fixture-live', delegation === 'hosted' ? 'fixture-hosted' : '', 'marin',
        'Reply in one short sentence. This is an audio path test.',
      ])
      assert.deepEqual([672, 676, 680, 684].map(i => bytes.readUInt32LE(i)),
        [25, Number(delegation === 'hosted'), 2000, 131072])
      assert.equal(string(688), 'fixture-live-key')
      ++opens
      state = 1
      break
    default: assert.fail('unknown operation ' + op)
  }
  return 0
}
const trace = []
const word = n => {const b = Buffer.alloc(4); b.writeUInt32LE(n >>> 0); return b}
instance = (await WebAssembly.instantiate(binary, {stackchan: {call(op,p,n) {
  const result=call(op,p,n)
  trace.push(word(op),word(n),word(result),Buffer.from(new Uint8Array(instance.exports.memory.buffer,p,n)))
  return result
}}})).instance
const event = (id, expected=0) => {
  trace.push(word(expected===0?0xffffffff:0xfffffffe),word(id))
  if (expected) trace.push(word(expected))
  assert.equal(instance.exports.stackchan_event(id),expected)
}
event(3)
network=0;event(65537);failTimer=true
event(4,-5)
assert.equal(balloons.at(-1),'Audio test: closed')
network=1
event(65537); event(4); event(4)
state = 2; event(4)
assert.equal(balloons.at(-1), 'Audio test: ready: speak')
event(65539); event(65538); event(65537); event(4)
assert.equal(balloons.at(-1), 'Audio test: closing')
assert.deepEqual([opens, closes], [1, 1])
state = 0; event(4)
assert.equal(balloons.at(-1), 'Audio test: closed')
event(65537); event(4)
time = 90000000n; event(4)
state = 5; event(4)
assert.equal(balloons.at(-1), 'Audio test: closed: remote state unknown')
assert.deepEqual([opens, closes], [2, 2])
state=0;time=0n
event(65537);event(4);state=2;event(4);event(65538)
failTimer=true;event(4,-5)
assert.equal(balloons.at(-1),'Audio test: closed: remote state unknown')
state=0;event(65537);event(4)
assert.equal(opens,4)
event(65538)
time += 11000000n
event(4)
assert.equal(balloons.at(-1), 'Audio test: closed: remote state unknown')
assert.equal(closes,4)
if (process.argv[4]) {
  const replay=spawnSync(process.argv[4],[file],{input:Buffer.concat(trace),encoding:'utf8'})
  assert.equal(replay.status,0,replay.stderr)
}
console.log('WebRTC guest verified ' + delegation + ' configuration, close fence and deadline')
