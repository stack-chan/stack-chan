import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";

const file = await readFile(process.argv[2]);
let instance;
let text = [];
let pcm = [];
let releases = 0;
let closes = 0;
let reads = 0;
const imports = { stackchan: { call(op, ptr, size) {
    const memory = instance.exports.memory.buffer;
    switch (op) {
    case 100:
    case 103:
        text.push(new TextDecoder().decode(new Uint8Array(memory,ptr+4,size-4)));
        reads = 0;
        break;
    case 104:
        if (reads++) return 0;
        new DataView(memory).setInt16(ptr,-1234,true);
        return 1;
    case 15: {
        const frame = new DataView(memory,ptr,size);
        pcm.push([frame.getUint32(0,true),frame.getInt16(4,true)]);
        break;
    }
    case 16: releases++; break;
    case 102: closes++; break;
    }
    return 0;
} } };
({instance} = await WebAssembly.instantiate(file.subarray(20),imports));
const event = instance.exports.stackchan_event;
assert.equal(event(3),0);
assert.equal(event(1),0);
assert.equal(event(1),0);
assert.equal(text.length,1);
assert.match(text[0],/[ぁ-んァ-ヶ一-龠]/);
assert.equal(event(4),0);
assert.deepEqual(pcm,[[24000,-1234]]);
assert.equal(event(4),0);
assert.equal(releases,1);
assert.equal(closes,1);
assert.equal(event(1),0);
assert.equal(text.length,2);
assert.equal(event(2),0);
assert.equal(event(4),0);
assert.equal(releases,2);
assert.equal(closes,2);
