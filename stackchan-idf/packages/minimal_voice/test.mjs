import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";

const compiled = await WebAssembly.compile((await readFile(process.argv[2])).subarray(20));
for (const failDrain of [false,true]) {
    const requests=[], calls=[], answers=["Hello there!","You said hello."];
    let chunks=[],instance,reply=0;
    const decoder=new TextDecoder();
    instance=await WebAssembly.instantiate(compiled,{stackchan:{call(op,ptr,len) {
        const bytes=new Uint8Array(instance.exports.memory.buffer,ptr,len);
        const data=new DataView(bytes.buffer,ptr,len);
        calls.push(op);
        switch(op) {
        case 25: data.setUint32(0,1,true); break;
        case 12: assert.equal(data.getUint32(0,true),0); break;
        case 14: assert.fail("Muted pipeline read the microphone"); break;
        case 21: {
            const urlSize=data.getUint32(4,true);
            const url=decoder.decode(bytes.subarray(24,24+urlSize));
            const body=bytes.subarray(len-data.getUint32(16,true));
            if (url.endsWith("/respond")) {
                const values=[];
                for(let i=0;i<body.length;) {
                    const header=new DataView(body.buffer,body.byteOffset+i,8);
                    const role=header.getUint32(0,true), count=header.getUint32(4,true);
                    i+=8;
                    values.push([role,decoder.decode(body.subarray(i,i+count))]);
                    i+=count;
                }
                requests.push(values);
                chunks=[new TextEncoder().encode(answers[reply])];
            } else {
                assert.ok(url.endsWith("/synthesize"));
                assert.equal(decoder.decode(body),answers[reply++]);
                chunks=[new Uint8Array([0,1,2,3,4,5])];
            }
            data.setInt32(20,200,true);
            break;
        }
        case 22: {
            const chunk=chunks.shift()??new Uint8Array();
            data.setUint32(0,chunk.length,true);
            bytes.set(chunk,4);
            break;
        }
        case 79: if (failDrain) return -4;
        }
        return 0;
    }}});
    const event=instance.exports.stackchan_event;
    assert.equal(event(3),0);
    for(let i=0;i<64&&!calls.includes(16);i++) {
        const status=event(4);
        if(status<0) assert.ok(failDrain);
    }
    const times=op=>calls.filter(x=>x===op).length;
    assert.equal(times(11),1);
    assert.equal(times(16),1);
    assert.equal(times(79),failDrain?1:2);
    assert.equal(times(15),times(79));
    assert.deepEqual(requests[0],[[0,"Hello."]]);
    if(failDrain) assert.equal(requests.length,1);
    else assert.deepEqual(requests[1],[[0,"Hello."],[1,answers[0]],[0,"What did I just say?"]]);
}
