import assert from 'node:assert/strict'
import { spawnSync } from 'node:child_process'
import {decodeModel, encodeModel} from '../../../ports/esp_idf/tests/ai_stackchan/model_fixture.mjs'
import { readFile } from 'node:fs/promises'

const wasm = await WebAssembly.compile((await readFile(process.argv[2])).subarray(20))
const chat = process.argv[3] === 'chat'
const turns = 6
const decode = (bytes) => new TextDecoder().decode(bytes)
const encode = (text) => new TextEncoder().encode(text)
const word = (n) => { const b = Buffer.alloc(4); b.writeUInt32LE(n); return b }
let instance, opened, chunks = [], leased = false, recording = false, writes = 0, now = 0n
const states = [], calls = []
function dispatch(op, pointer, length) {
  const bytes = Buffer.from(instance.exports.memory.buffer, pointer, length)
  switch (op) {
    case 8: bytes.writeUInt32LE(1); break
    case 11:
      assert.ok(!leased)
      assert.deepEqual([bytes.readUInt32LE(), bytes.readUInt32LE(4)], [2000, 131072])
      leased = true; break
    case 12: recording = Boolean(bytes.readUInt32LE()); break
    case 13: assert.equal(bytes.readFloatLE(), .25); break
    case 14: assert.ok(recording && leased); assert.equal(bytes.readUInt32LE(), 16000); bytes.fill(17, 4); break
    case 15: assert.equal(bytes.readUInt32LE(), 24000); assert.deepEqual([...bytes.subarray(4)], [3,1]); writes++; break
    case 16: assert.ok(leased); leased = recording = false; break
    case 21: {
      assert.equal(opened, undefined)
      const fields = []
      let offset = 24
      for (let i = 1; i <= 4; i++) {
        const n = bytes.readUInt32LE(4 * i); fields.push(bytes.subarray(offset, offset + n)); offset += n
      }
      opened = new URL(decode(fields[0])).pathname
      calls.push(opened)
      const auth = decode(fields[2])
      if (opened === '/v1/audio/transcriptions') {
        assert.equal(auth, 'Bearer fixture-speech')
        const audio = fields[3].indexOf('RIFF')
        assert.ok(audio > 0)
        assert.equal(fields[3].readUInt32LE(audio + 24), 16000)
        assert.equal(fields[3].readUInt32LE(audio + 40), 640)
        assert.ok(fields[3].subarray(audio + 44, audio + 44 + 640).every(x=>x===17))
        chunks = [encode('{"te'), encode('xt":"hello '+(writes+1)+'"}')]
      } else if (opened === '/v1/responses' || opened === '/v1/chat/completions') {
        assert.equal(auth, 'Bearer fixture-model')
        const request = JSON.parse(decode(fields[3]))
        assert.equal(request.model, 'fixture-model')
        assert.ok(request.stream)
        if (chat) {
          assert.equal(opened,'/v1/chat/completions')
          assert.equal(request.messages[0].content,'Reply in one short sentence. This is an audio path test.')
          assert.equal(request.messages.length, 2 + 2 * Math.min(writes,4))
          const text = ': keepalive\r\n\r\ndata: {"choices":[{"delta":{"content":"fixture "}}]}\r\n\r\ndata: {"choices":[{"delta":{"content":"reply '+(writes+1)+'"},"finish_reason":"stop"}]}\n\ndata: [DONE]\n\n'
          chunks = [...encode(text)].map(n=>Uint8Array.of(n))
        } else {
          assert.equal(request.instructions, 'Reply in one short sentence. This is an audio path test.')
          assert.equal(request.input.length, 1 + 2 * Math.min(writes,4))
        }
        const messages = chat ? request.messages.slice(1) : request.input
        const actual = messages.map(m=>typeof m.content === 'string'?m.content:m.content[0].text)
        const expected = []
        for (let i=Math.max(writes-3,1);i<=writes;i++) expected.push('hello '+i,'fixture reply '+i)
        expected.push('hello '+(writes+1))
        assert.deepEqual(actual,expected)
      } else {
        assert.equal(opened, '/v1/audio/speech')
        assert.equal(auth, 'Bearer fixture-speech')
        const body = JSON.parse(decode(fields[3]))
        assert.deepEqual([body.voice, body.input, body.response_format], ['alloy', 'fixture reply '+(writes+1), 'pcm'])
        chunks = [Uint8Array.of(3), Uint8Array.of(1)]
      }
      bytes.writeInt32LE(200, 20); break
    }
    case 22: {const c = chunks.shift() ?? []; bytes.writeUInt32LE(c.length); bytes.set(c, 4); break}
    case 23: assert.ok(opened); opened = undefined; break
    case 476: {
      const wire = Buffer.concat(chunks).toString()
      assert.ok(wire.endsWith('data: [DONE]\n\n'))
      const parts = wire.split(/\r?\n\r?\n/).filter(s=>s.startsWith('data: {'))
      const result = parts.map(s=>JSON.parse(s.slice(6)).choices[0].delta.content).join('')
      bytes.writeUInt32LE(0); bytes.writeUInt32LE(Buffer.byteLength(result),4)
      bytes.write(result,136);chunks=[];break
    }
    case 27: assert.equal(bytes.length, 348); break
    case 32: break
    case 35: bytes.writeBigUint64LE(now); break
    case 79: case 374: break
    case 256: states.push(decode(bytes.subarray(32))); break
    case 474: return encodeModel(bytes)
    case 461:
      assert.equal(opened, '/v1/responses')
      return bytes.write(JSON.stringify({type:'response.completed',response:{id:'response',status:'completed',
        output:[{id:'message',type:'message',role:'assistant',phase:'final_answer',content:[{type:'output_text',text:'fixture reply '+(writes+1)}]}]}}))
    case 475: return decodeModel(bytes)
    default: assert.fail('Unknown host operation '+op)
  }
  return 0
}
const trace = []
instance = await WebAssembly.instantiate(wasm, {stackchan:{call(op,p,n) {
  const rc=dispatch(op,p,n)
  trace.push(word(op),word(n),word(rc>>>0),Buffer.from(new Uint8Array(instance.exports.memory.buffer,p,n)))
  return rc
}}})
const event = code => {
  trace.push(word(0xffffffff),word(code))
  assert.equal(instance.exports.stackchan_event(code),0)
}
event(3)
event(65537)
event(4)
assert.equal(states.at(-1),'Audio test: ready: record/send')
for (let turn = 0; turn < turns; turn++) {
  event(65539);event(4);event(65539)
  for (let i=0; i<20 && states.at(-1)!=='Audio test: turn completed'; i++) event(4)
  assert.equal(states.at(-1),'Audio test: turn completed')
}
assert.equal(writes,turns)
assert.equal(calls.length,3 * turns)
event(65539); event(4); event(65538)
assert.equal(opened,undefined)
assert.ok(!leased && !recording)
event(65537); now = 90000000n; event(4)
assert.equal(states.at(-1),'Audio test: closed')
assert.ok(!leased)
if (process.argv[4]) {
  const replay=spawnSync(process.argv[4],[process.argv[2]],{input:Buffer.concat(trace),encoding:'utf8'})
  assert.equal(replay.status,0,replay.stderr)
}
console.log('Direct provider guest passed six PTT turns, four-turn history rollover, abort and deadline.')
