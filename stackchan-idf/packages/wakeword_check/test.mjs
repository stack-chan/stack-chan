import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";

const wasm = await WebAssembly.compile((await readFile(process.argv[2])).subarray(20));
for (const failure of [0,-4]) {
    let instance, detects=0, hits=0;
    const calls=[];
    instance=await WebAssembly.instantiate(wasm,{stackchan:{call(op,ptr,len) {
        calls.push(op);
        const view=new DataView(instance.exports.memory.buffer,ptr,len);
        switch (op) {
        case 240: return 512;
        case 14:
            assert.equal(view.getUint32(0,true),16000);
            assert.equal(len,644);
            view.setInt16(4,-123,true);
            break;
        case 242:
            assert.equal(len,640);
            assert.equal(view.getInt16(0,true),-123);
            if (++detects%2===0) {hits++; return failure || 1;}
            break;
        }
        return 0;
    }}});
    const event=instance.exports.stackchan_event;
    assert.equal(event(3),0);
    assert.equal(event(4),0);
    assert.equal(event(4),failure);
    assert.equal(hits,1);
    assert.ok(calls.indexOf(244)<calls.indexOf(16));
    assert.equal(event(1),0);
    assert.equal(event(2),0);
    for (const op of [11,16,240,244]) assert.equal(calls.filter(x=>x===op).length,2);
}
