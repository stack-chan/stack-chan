import assert from 'node:assert/strict';
import {readFile} from 'node:fs/promises';
import {decodeModel,encodeModel} from './model_fixture.mjs';

const mod = await WebAssembly.compile((await readFile(process.argv[2])).subarray(20));
for (const camera of [true,false]) {
    let guest, reply, frame = false, requests = 0, effects = 0, closed = 0, cameraStops = 0, balloon;
    const encode = new TextEncoder(), decode = new TextDecoder();
    const captureTime = 1796059000123n;
    const message = (id,text) => ({type:'message',id,role:'assistant',phase:'final_answer',content:[{type:'output_text',text}]});
    const call = (id,name,args) => ({type:'function_call',id,call_id:id,name,arguments:JSON.stringify(args)});
    guest = await WebAssembly.instantiate(mod,{stackchan:{call(op,p,n) {
        const bytes = new Uint8Array(guest.exports.memory.buffer,p,n);
        const data = new DataView(bytes.buffer,p,n);
        if (op === 474) return encodeModel(bytes);
        if (op === 475) return decodeModel(bytes);
        if (op === 80) data.setUint32(0,Number(camera),true);
        else if (op === 82) {
            assert.ok(camera && !frame); frame=true;
            assert.deepEqual([data.getUint16(0,true),data.getUint16(2,true),data.getUint32(4,true)],[176,144,2]);
            data.setUint32(8,9,true); data.setUint32(12,4,true);
        } else if (op === 83) {
            assert.ok(frame); assert.equal(data.getUint32(0,true),9);
            data.setUint32(8,4,true); bytes.set([255,216,255,217],12);
        } else if (op === 84) {
            assert.ok(frame); frame=false;
        } else if (op === 85) {
            assert.ok(camera && !frame); ++cameraStops;
        } else if (op === 473) data.setBigUint64(0,captureTime,true);
        else if (op === 4) { assert.equal(data.getUint32(0,true),3); effects++; }
        else if (op === 21) {
            assert.equal(reply,undefined);
            let off=24;
            const fields=[];
            for (let i=1;i<5;i++) {
                const length=data.getUint32(i*4,true);
                fields.push(decode.decode(bytes.subarray(off,off+length))); off+=length;
            }
            assert.deepEqual(fields.slice(0,3),['https://api.openai.com/v1/responses','application/json','Bearer fixture']);
            const r=JSON.parse(fields[3]);
            ++requests;
            let output;
            if (requests === 1) {
                assert.deepEqual(r.tools.map(t=>t.name),camera ? ['set_emotion','observe'] : ['set_emotion']);
                output=[call('face','set_emotion',{emotion:'HAPPY'})];
                if (camera) output.push(call('eye','observe',{question:'色は？'}));
            } else if (camera && requests === 2) {
                assert.ok(frame);
                assert.equal(r.tools,undefined); assert.equal(r.instructions,undefined);
                assert.deepEqual(r.input[0].content,[{type:'input_text',text:'色は？'},{type:'input_image',image_url:'data:image/jpeg;base64,/9j/2Q=='}]);
                output=[message('vision','赤い')];
            } else {
                assert.ok(!frame);
                const results=r.input.filter(i=>i.type==='function_call_output').map(i=>JSON.parse(i.output));
                assert.deepEqual(results,camera ? [{emotion:'HAPPY'},{text:'赤い',capturedAtMs:Number(captureTime)}] : [{emotion:'HAPPY'}]);
                output=[message('final','うれしいよ')];
            }
            reply=JSON.stringify({type:'response.completed',response:{id:'r'+requests,status:'completed',output}});
            data.setInt32(20,200,true);
        } else if (op === 461) {
            const payload=encode.encode(reply);
            assert.ok(n>=payload.length); bytes.set(payload); return payload.length;
        } else if (op === 23) { reply=undefined; ++closed; }
        else if (op === 256) balloon=decode.decode(bytes).endsWith('うれしいよ');
        else assert.fail('unexpected ABI '+op);
        return 0;
    }}});
    assert.equal(guest.exports.stackchan_event(3),0);
    assert.equal(requests,camera ? 3 : 2);
    assert.equal(closed,requests); assert.equal(effects,1); assert.ok(balloon && !frame);
    assert.equal(cameraStops,Number(camera));
}
