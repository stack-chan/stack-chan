import assert from 'node:assert/strict'
import { spawnSync } from 'node:child_process'
import { readFile } from 'node:fs/promises'
import {decodeModel, encodeModel} from '../../../ports/esp_idf/tests/ai_stackchan/model_fixture.mjs'

const [file, kind] = process.argv.slice(2)
const bin = (await readFile(file)).subarray(20)
const u32 = v => {const b = Buffer.alloc(4); b.writeUInt32LE(v); return b}
let instance, issued = 0, replies = 0, stream
const call = (op, ptr, len) => {
  const b = Buffer.from(instance.exports.memory.buffer, ptr, len)
  switch (op) {
    case 8: b.writeUInt32LE(1); break
    case 27: case 32: case 79: case 374: case 256: break
    case 35: b.writeBigUInt64LE(0n); break
    case 450: b.fill(0); b.writeUInt32LE(2); break
    case 458: assert.equal(b.readUInt32LE(676), 2); break
    case 459:
      if (len === 65548) {
        assert.equal(b.readUInt32LE(),kind==='chat'?1:0)
        if (issued >= 3) { b.writeUInt32LE(0,4); break }
        b.writeUInt32LE(++issued,4)
        const texts = issued === 2 ? Array.from({length:128},()=>'\u0001'.repeat(64)) : ['user','bot']
        const data = texts.map((text,i)=>{
          const role = i%2 ? 'assistant' : 'user'
          if(kind==='chat') return {role,content:i%2?text:[{type:'text',text}]}
          return {type:'message',role,...(i%2?{id:'fragment_'+(i+2)}:{}),
            content:[{type:i%2?'output_text':'input_text',text}]}
        }).map(m=>JSON.stringify(m)).join(',')
        b.writeUInt32LE(b.write(data,12),8)
      } else {
        assert.equal(len, 12296)
        assert.equal(b.readUInt32LE(), ++replies)
        assert.equal(b.toString('utf8', 8, 8 + b.readUInt32LE(4)), replies <= 2 ? 'One 🎵' : '')
      }
      break
    case 474: return encodeModel(b)
    case 21: {
      let parts=[], pos=24
      for(let i=1;i<=4;i++) {const n=b.readUInt32LE(4*i);parts.push(b.toString('utf8',pos,pos+n));pos+=n}
      assert.equal(parts[2],'Bearer fixture-model')
      const req=JSON.parse(parts[3])
      assert.equal(req.model,'fixture-model')
      if(kind==='chat') {
        assert.equal(req.messages.length,issued===2?129:3)
        assert.equal(req.messages[1].content[0].text,issued===2?'\u0001'.repeat(64):'user')
        assert.deepEqual(req.messages.at(-1),{role:'assistant',content:issued===2?'\u0001'.repeat(64):'bot'})
        stream=Buffer.from('data: {"choices":[{"delta":{"content":"One 🎵"},"finish_reason":"stop"}]}\n\ndata: [DONE]\n\n')
      } else {
        assert.equal(req.input.length,issued===2?128:2)
        assert.equal(req.input[0].content[0].text,issued===2?'\u0001'.repeat(64):'user')
        assert.equal(req.input.at(-1).id,issued===2?'fragment_129':'fragment_3')
        assert.equal(req.input.at(-1).content[0].text,issued===2?'\u0001'.repeat(64):'bot')
      }
      b.writeInt32LE(issued<=2 ? 200 : 503,20)
      break
    }
    case 22: b.writeUInt32LE(stream?.length ?? 0); if(stream)b.set(stream,4);stream=null;break
    case 23: break
    case 476:
      assert.ok(stream?.includes('data: [DONE]'))
      b.writeUInt32LE(0); b.writeUInt32LE(Buffer.byteLength('One 🎵'),4); b.write('One 🎵',136)
      stream=null; break
    case 461: return b.write(JSON.stringify({type:'response.completed',response:{id:'r',status:'completed',
      output:[{id:'m',type:'message',role:'assistant',phase:'final_answer',content:[{type:'output_text',text:'One 🎵'}]}]}}))
    case 475: return decodeModel(b)
    default: assert.fail('Unexpected operation '+op)
  }
  return 0
}
const trace = []
instance=(await WebAssembly.instantiate(bin,{stackchan:{call(op,ptr,len) {
  const result=call(op,ptr,len)
  trace.push(u32(op),u32(len),u32(result >>> 0),Buffer.from(new Uint8Array(instance.exports.memory.buffer,ptr,len)))
  return result
}}})).instance
for (const event of [3,65537,4,4,4,4,4]) {
  trace.push(u32(0xffffffff),u32(event))
  assert.equal(instance.exports.stackchan_event(event),0)
}
assert.equal(replies,3)
if (process.argv[4]) {
  const replay=spawnSync(process.argv[4],[file],{input:Buffer.concat(trace),encoding:'utf8'})
  assert.equal(replay.status,0,replay.stderr)
}
console.log(kind+' client delegation returned a correlated reply and isolated model failure')
