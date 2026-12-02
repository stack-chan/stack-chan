import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
let incoming=[1,2,3],spoken=[],closed=false;
const {instance}=await WebAssembly.instantiate((await readFile(process.argv[2])).subarray(20),{
    stackchan:{call(op,ptr,size) {
        const d=new DataView(instance.exports.memory.buffer,ptr,size);
        if(op===211) assert.equal(d.getUint16(0,true),0x004c);
        if(op===212) {
            if(!incoming.length) return -3;
            d.setUint16(4,incoming.shift(),true);
        }
        if(op===10) spoken.push(new TextDecoder().decode(new Uint8Array(d.buffer,ptr,size)));
        if(op===213) closed=true;
        return 0;
    }}
});
for(const event of [3,4,4,4,4,2]) assert.equal(instance.exports.stackchan_event(event),0);
assert.deepEqual(spoken,["おはよー！","ばいばーい！"]);
assert.ok(closed);
console.log("Scanner spoke for hello/bye, ignored unknown command, closed its role.");
