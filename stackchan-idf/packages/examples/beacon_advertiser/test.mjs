import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
const {instance}=await WebAssembly.instantiate((await readFile(process.argv[2])).subarray(20),{
    stackchan:{call(op,ptr,size) {
        const view=new DataView(instance.exports.memory.buffer,ptr,size);
        if(op===10) spoken.push(new TextDecoder().decode(new Uint8Array(view.buffer,ptr,size)));
        if(op===210) {
            assert.equal(view.getUint16(0,true),0x004c);
            packets.push([view.getUint16(2,true),view.getUint16(4,true),view.getInt8(22)]);
            assert.equal(spoken.length,packets.length);
        }
        return 0;
    }}
});
const spoken=[],packets=[];
for (const ev of [3,0x10001,0x10002,2]) assert.equal(instance.exports.stackchan_event(ev),0);
assert.deepEqual(packets,[[1,1,-40],[2,2,-40]]);
console.log("Two spoken greetings preceded the matching BLE commands.");
