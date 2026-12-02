import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";

const file=await readFile(process.argv[2]);
let held=false, stopped=false, failed=false, closeCount=0, painted=false, delay=0, unavailable=false;
const {instance}=await WebAssembly.instantiate(file.subarray(20),{stackchan:{
    call(op,p,n) {
        const d=new DataView(instance.exports.memory.buffer,p,n);
        switch(op) {
        case 36: return 0;
        case 82:
            assert.equal(held,false);
            assert.equal(d.getUint16(0,true),160);
            assert.equal(d.getUint16(2,true),120);
            assert.equal(d.getUint32(4,true),0);
            d.setUint32(8,17,true); d.setUint32(12,160*120*2,true);
            held=true; stopped=false;
            return 0;
        case 83: {
            if (failed) return -4;
            assert.ok(held);
            const offset = d.getUint32(4,true);
            assert.equal(d.getUint32(0,true),17);
            assert.equal(d.getUint32(8,true),2);
            d.setUint16(12,offset/2,true);
            return 0;
        }
        case 84: assert.ok(held); held=false; return 0;
        case 85: assert.equal(held,false); stopped=true; return 0;
        case 42:
            assert.equal(d.getUint16(2,true),15);
            for (let i=0;i<15;++i) {
                const cmd=8+i*12;
                const x=(i%5)*48,y=Math.floor(i/5)*48;
                const w=Math.min(48,200-x),h=Math.min(48,120-y);
                const color=160*Math.floor(y+h/2)+Math.floor((x+w/2)*160/200);
                assert.equal(d.getInt16(cmd+2,true),60+x);
                assert.equal(d.getInt16(cmd+4,true),16+y);
                assert.equal(d.getUint16(cmd+6,true),w);
                assert.equal(d.getUint16(cmd+8,true),h);
                assert.equal(d.getUint16(cmd+10,true),color);
            }
            painted=true;
            return 0;
        case 43: delay=d.getUint32(4,true); return 0;
        case 40: closeCount++; return 0;
        case 38: unavailable=true; return 0;
        default: throw Error("Unexpected " + op);
        }
    }
}});
const event=instance.exports.stackchan_event;
assert.equal(event(3),0);
assert.equal(event(0x20001),0);
assert.ok(stopped && painted && !held);
assert.equal(delay,5000);
assert.equal(event(0x60001),0);
assert.equal(closeCount,1);
failed=true; stopped=painted=false;
assert.equal(event(0x20001),0);
assert.ok(stopped && !held && !painted && unavailable);
