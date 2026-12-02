import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
const file=await readFile(process.argv[2]);
const imported=await WebAssembly.compile(file.subarray(20));
let instance, interval, writes=[], toggles=[];
instance=await WebAssembly.instantiate(imported,{stackchan:{call(op,ptr,len) {
    const mem=new DataView(instance.exports.memory.buffer,ptr,len);
    switch(op) {
    case 64: break;
    case 66: toggles.push(mem.getUint32(0,true)); break;
    case 111: interval=mem.getUint32(0,true); break;
    case 112:
        mem.setUint32(0,interval,true);
        for(let off=4;off<len;off+=4) mem.setUint32(off,0,true);
        mem.setFloat32(4,1,true);
        mem.setFloat32(8,1,true);
        break;
    case 113:
        writes.push(Array.from({length:8},(_,i)=>mem.getFloat32(4*i,true)));
        break;
    default: return -1;
    }
    return 0;
}}});
const event=instance.exports.stackchan_event;
assert.equal(event(3),0);
assert.equal(interval,33);
for(let i=0;i<50;i++) assert.equal(event(5),0);
assert.equal(new Set(writes.map(row=>row[0])).size,2);
for (const [left,right,mouth,breath,lx,,rx] of writes) {
    assert.equal(left,lx>0 ? .125 : 1);
    assert.equal(right,1);
    assert.equal(mouth,breath);
    assert.equal(lx,rx);
}
assert.equal(event(1),0);
assert.equal(event(1),0);
assert.deepEqual(toggles,[0,1]);
console.log("Two guest callbacks composed in order for 50 ticks.");
