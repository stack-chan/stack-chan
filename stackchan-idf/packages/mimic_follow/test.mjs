import {readFile} from "node:fs/promises";
import assert from "node:assert/strict";
const read=async(path,fn)=>{
    let instance;
    const {instance:i}=await WebAssembly.instantiate((await readFile(path)).subarray(20),{stackchan:{call(op,ptr,size){
        return fn(op,new DataView(instance.exports.memory.buffer,ptr,size),new Uint8Array(instance.exports.memory.buffer,ptr,size));
    }}});
    instance=i;
    return (id)=>assert.equal(i.exports.stackchan_event(id),0);
};
const txt=(msg)=>Object.fromEntries(Array.from((function*(){
    const count=new DataView(msg.buffer,msg.byteOffset).getUint16(194,true);
    for(let i=0;i<count;) {
        const n=msg[196+i++];
        yield new TextDecoder().decode(msg.subarray(196+i,196+i+n)).split("=");
        i+=n;
    }
})()));
let latest,updates=0,claimed=false,sensed=false;
const master=await read(process.argv[2],(op,d,b)=>{
    if(op===200) {claimed=true;d.setUint32(64,1,true);}
    if(op===201) assert.ok(claimed);
    if(op===206) sensed=true;
    if(op===180) {
        assert.ok(sensed);
        d.setFloat32(0,.5,true);d.setFloat32(4,-.25,true);
    }
    if(op===202) {latest=b.slice();++updates;}
    return 0;
});
master(3);master(4);master(4);master(2);
assert.deepEqual(txt(latest),{yaw:"0.500000",pitch:"-0.250000"});
assert.equal(updates,1);
let poses=[],enabled=false;
const follower=await read(process.argv[3],(op,d,b)=>{
    if(op===204) b.set(latest);
    if(op===17) enabled=!!d.getUint32(0,true);
    if(op===18) { assert.ok(enabled); poses.push([0,4,8,12].map(i=>d.getFloat32(i,true))); }
    return 0;
});
follower(3);follower(4);
assert.deepEqual(poses,[[.5,-.25,0,Math.fround(.1)]]);
latest[196+5]=78;
follower(4);follower(2);
assert.equal(poses.length,1);
assert.equal(enabled,false);
console.log("Both mimic MODs exchanged live angles, rejected invalid TXT and released torque.");
