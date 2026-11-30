import assert from 'node:assert/strict';
import {readFile} from 'node:fs/promises';
let stage=0,calls=0,shown,hidden=0,delay;
const {instance}=await WebAssembly.instantiate((await readFile(process.argv[2])).subarray(20),{stackchan:{call(op,p,n){
    const d=new DataView(instance.exports.memory.buffer,p,n);
    if(op===32) delay=d.getUint32(0,true);
    else if(op===230) {calls++;if(stage===0)return -2;d.setUint32(0,stage===1?1:3,true);d.setInt32(4,-345,true);d.setInt32(8,10000,true);}
    else if(op===256) {const bytes=new Uint8Array(d.buffer,p,n);shown=new TextDecoder().decode(bytes.slice(bytes.indexOf(84)));}
    else if(op===257) hidden++;
    else throw Error('unexpected call '+op);
    return 0;
}}});
const run=e=>assert.equal(instance.exports.stackchan_event(e),0);
run(3);assert.equal(delay,3000);run(4);assert.equal(shown,'Temperature: --\nHumidity: --');assert.equal(delay,10000);
run(4);assert.equal(hidden,1);assert.equal(delay,50000);stage=1;run(4);assert.equal(shown,'Temperature: -3.45 C\nHumidity: --');
run(4);stage=2;run(4);assert.equal(shown,'Temperature: -3.45 C\nHumidity: 100.00 %');run(2);assert.equal(hidden,3);assert.equal(calls,3);
console.log('PASS timed SHT3x balloons, partial CRC, missing sensor and close');
