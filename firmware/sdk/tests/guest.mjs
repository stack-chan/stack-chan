import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";

// Accept either the standalone WASM or a v1 package produced by tools/mod.py.
const [hands, voice, http, contracts, rop] = process.argv.slice(2);
async function load(path, handle) {
    let instance;
    const file = await readFile(path);
    const wasm = file.toString("ascii",0,4) === "SCM1" ? file.subarray(20) : file;
    const module = await WebAssembly.compile(wasm);
    assert.deepEqual(WebAssembly.Module.imports(module), [{module:"stackchan", name:"call", kind:"function"}]);
    instance = await WebAssembly.instantiate(module, {stackchan: {call(op, ptr, size) {
        const bytes = new Uint8Array(instance.exports.memory.buffer, ptr, size);
        return handle(op, bytes, new DataView(bytes.buffer, ptr, size));
    }}});
    assert.equal(instance.exports.stackchan_abi_version(), 1);
    assert.equal(instance.exports.stackchan_event(0), 0);
    return instance.exports.stackchan_event;
}

const selections = [];
const select = await load(hands, (op, bytes) => {
    assert.equal(op, 2);
    selections.push(new TextDecoder().decode(bytes));
    return 0;
});
assert.equal(select(3), 0);
for (let i=0; i<14; ++i) assert.equal(select(1), 0);
assert.equal(select(2), 0);
assert.equal(new Set(selections.slice(0,14)).size, 14);
assert.deepEqual([selections[0], selections[1], selections[14], selections[15]], ["sing", "read-book", "sing", ""]);

let inputEnabled = false, leased = false, failRead = false;
let reads = [], writes = [], emotions = [];
const echo = await load(voice, (op, bytes, view) => {
    switch (op) {
        case 4: emotions.push(view.getUint32(0,true)); break;
        case 11:
            assert.equal(leased,false); leased=true;
            assert.equal(view.getUint32(0,true),100); assert.equal(view.getUint32(4,true),3200);
            break;
        case 12: assert.ok(leased); inputEnabled = !!view.getUint32(0,true); break;
        case 14: {
            assert.ok(leased && inputEnabled); assert.equal(view.getUint32(0,true),16000);
            if (failRead) return -4;
            const pcm = bytes.subarray(4);
            for (let i=0; i<pcm.length; ++i) pcm[i] = (i + reads.length) & 255;
            reads.push(Buffer.from(pcm));
            break;
        }
        case 15:
            assert.ok(leased && !inputEnabled); assert.equal(view.getUint32(0,true),16000);
            writes.push(Buffer.from(bytes.subarray(4))); break;
        case 16: assert.ok(leased); leased=false; inputEnabled=false; break;
        default: assert.fail("Unexpected echo operation " + op);
    }
    return 0;
});
assert.equal(echo(3),0); assert.equal(echo(1),0);
assert.equal(reads.length,8); assert.deepEqual(writes,reads);
assert.deepEqual(emotions,[5,3,0]); assert.equal(leased,false);
failRead=true;
assert.equal(echo(1),0); assert.equal(leased,false); assert.equal(emotions.at(-1),2);
failRead=false;
assert.equal(echo(1),0); assert.equal(writes.length,16); assert.equal(leased,false);
assert.equal(echo(2),0);

const httpOps = [];
const request = await load(http, (op, bytes, view) => {
    httpOps.push(op);
    if (op === 21) {
        assert.equal(view.getUint32(0,true),1);
        const sizes = [4,8,12,16].map(offset => view.getUint32(offset,true));
        let offset=24;
        const values=sizes.map(size => { const p=bytes.slice(offset,offset+size); offset+=size; return p; });
        assert.deepEqual(values.slice(0,3).map(p => new TextDecoder().decode(p)),
            ["https://example.test/","application/octet-stream","Bearer token"]);
        assert.deepEqual([...values[3]], [10,0,13]); assert.equal(offset,bytes.length);
        view.setInt32(20,200,true);
    } else if (op === 22) {
        assert.equal(bytes.length,12);
        if (httpOps.length===2) { bytes.set([10,0,13],4); view.setUint32(0,3,true); }
        else view.setUint32(0,0,true);
    } else if (op === 32) {
        assert.equal(view.getUint32(0,true), httpOps.length === 5 ? 25 : 0);
    } else assert.ok(op === 23 || op === 24);
    return 0;
});
assert.equal(request(3),0); assert.deepEqual(httpOps,[21,22,22,23,32]);
assert.equal(request(4),0); assert.deepEqual(httpOps,[21,22,22,23,32,32,24]);
if (contracts) {
    const run = await load(contracts, (op, bytes) => {
        assert.equal(op, 3);
        assert.equal(new TextDecoder().decode(bytes), "heart");
        return 0;
    });
    assert.equal(run(3), 0);
    assert.equal(run(2), 0);
}
if (rop) {
    const calls = [];
    const run = await load(rop, (op, bytes) => {
        assert.equal(op,3);
        calls.push(new TextDecoder().decode(bytes));
        return 0;
    });
    assert.equal(run(3),0);
    assert.deepEqual(calls,["second","nested","first","late","nested","first","value second","value first"]);
}
console.log("Compiled WASM guest lifecycle, hand props, voice pipeline playback/failure/cleanup, and HTTP wire contract passed.");
