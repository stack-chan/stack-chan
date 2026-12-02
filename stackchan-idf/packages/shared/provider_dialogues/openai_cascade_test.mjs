import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";

const wasm=await WebAssembly.compile((await readFile(process.argv[2])).subarray(20));
let instance, chunks, endpoint;
const calls=[], decoder=new TextDecoder(), encoder=new TextEncoder();
instance=await WebAssembly.instantiate(wasm,{stackchan:{call(op,address,length){
    const view=new DataView(instance.exports.memory.buffer,address,length);
    const bytes=new Uint8Array(view.buffer,address,length);
    if(op===21){
        assert.equal(chunks,undefined);
        let offset=24;
        const parts=[];
        for(let i=1;i<=4;++i){
            const n=view.getUint32(i*4,true);
            parts.push(bytes.subarray(offset,offset+n));offset+=n;
        }
        const [url,type,auth]=parts.slice(0,3).map(s=>decoder.decode(s));
        assert.equal(auth,"Bearer fixture");
        endpoint=new URL(url).pathname;calls.push(endpoint);
        if(endpoint==="/v1/audio/transcriptions"){
            assert.match(type,/^multipart\/form-data; boundary=/);
            const buffer=Buffer.from(parts[3]);
            const start=buffer.indexOf("RIFF");
            assert.ok(start>0);assert.equal(buffer.readUInt32LE(start+24),16000);
            assert.deepEqual([0,2,4].map(n=>buffer.readInt16LE(start+44+n)),[100,-200,300]);
            chunks=[encoder.encode('{"te'),encoder.encode('xt":"hello"}')];
        }else{
            assert.equal(endpoint,"/v1/audio/speech");
            assert.equal(type,"application/json");assert.equal(JSON.parse(decoder.decode(parts[3])).input,"answer!");
            chunks=[new Uint8Array([0x34]),new Uint8Array([0x12])];
        }
        view.setInt32(20,200,true);
    }else if(op===22){
        const chunk=chunks.shift()??[];
        view.setUint32(0,chunk.length,true);bytes.set(chunk,4);
    }else if(op===23){ assert.ok(chunks);chunks=undefined; }
    else assert.equal(op,79);
    return 0;
}}});
const event=instance.exports.stackchan_event;
assert.equal(event(0),0);
assert.equal(event(3),0);
assert.equal(event(4),0);assert.equal(event(4),0);
assert.equal(event(2),0);
assert.deepEqual(calls,[...Array(2)].flatMap(()=>["/v1/audio/transcriptions","/v1/audio/speech"]));
console.log("PASS two serialized microphone-to-TTS fixture turns, commentary exclusion and owned reply text");
