import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";

const module = await WebAssembly.compile((await readFile(process.argv[2])).subarray(20));
const decoder = new TextDecoder();
const encoder = new TextEncoder();
async function fixture() {
    const state = { now: 0n, network: 1, balloons: [], requests: [], history: [], audio: false,
        input: false, micReads: 0, writes: [], drains: 0, aborts: 0, open: "", fail: "" };
    let response = [];
    const { exports } = await WebAssembly.instantiate(module, { stackchan: { call(op, ptr, len) {
        const bytes = new Uint8Array(exports.memory.buffer, ptr, len);
        const data = new DataView(bytes.buffer, ptr, len);
        switch (op) {
        case 8: data.setUint32(0, state.network, true); break;
        case 11:
            assert.equal(data.getUint32(0, true), 2000);
            assert.equal(data.getUint32(4, true), 128 * 1024);
            assert.equal(state.audio, false); state.audio = true; break;
        case 12: state.input = Boolean(data.getUint32(0, true)); break;
        case 13: assert.equal(data.getFloat32(0, true), Math.fround(Number(process.argv[4] ?? 0.25))); break;
        case 14:
            assert.ok(state.audio && state.input);
            assert.equal(data.getUint32(0, true), 16000);
            state.micReads++;
            bytes.fill(17, 4);
            break;
        case 15: state.writes.push([...bytes.subarray(4)]); break;
        case 16: assert.ok(state.audio); state.audio = state.input = false; break;
        case 21: {
            assert.equal(state.open, "");
            const path = new URL(decoder.decode(bytes.subarray(24, 24 + data.getUint32(4, true)))).pathname;
            const body = bytes.subarray(len - data.getUint32(16, true));
            state.open = path;
            state.requests.push(path);
            if (path === "/transcribe-reset") {
                assert.equal(body.length, 0);
                response = [];
            } else if (path === "/transcribe-part" || path === "/transcribe") {
                assert.ok(body.length && body.every(x => x === 17));
                response = path.endsWith("-part") ? [] : [encoder.encode("Hello")];
            } else if (path === "/respond") {
                const messages = [];
                for (let i = 0; i < body.length;) {
                    const head = new DataView(body.buffer, body.byteOffset + i, 8);
                    const size = head.getUint32(4, true);
                    messages.push(decoder.decode(body.subarray(i + 8, i + 8 + size)));
                    i += 8 + size;
                }
                state.history.push(messages);
                response = [encoder.encode("Hi!")];
            } else {
                assert.equal(path, "/synthesize");
                assert.equal(decoder.decode(body), "Hi!");
                response = [Uint8Array.of(3, 1, 4, 1)];
            }
            data.setInt32(20, state.fail === path ? 503 : 200, true);
            break;
        }
        case 22: {
            assert.ok(state.open);
            const chunk = response.shift() ?? [];
            data.setUint32(0, chunk.length, true);
            bytes.set(chunk, 4);
            break;
        }
        case 23: assert.ok(state.open); state.open = ""; break;
        case 27: assert.equal(len, 116 * 3); break;
        case 32: break;
        case 35: data.setBigUint64(0, state.now, true); break;
        case 79: state.drains++; break;
        case 256: state.balloons.push(decoder.decode(bytes.subarray(32))); break;
        case 374: state.aborts++; break;
        default: assert.fail("Unexpected op " + op);
        }
        return 0;
    } } });
    const send = code => assert.equal(exports.stackchan_event(code), 0);
    state.action = id => send(0x10000 + id);
    state.close = () => send(2);
    state.tick = () => send(4);
    state.until = predicate => {
        for (let i = 0; !predicate() && i < 64; i++) state.tick();
        assert.ok(predicate());
    };
    send(3);
    return state;
}
const normal = await fixture();
normal.action(1);
normal.action(1);
normal.tick();
for (let turn = 1; turn <= 2; turn++) {
    normal.action(3);
    normal.tick();
    normal.action(3);
    normal.until(() => normal.drains === turn);
    assert.deepEqual(normal.writes[turn - 1], [3, 1, 4, 1]);
}
assert.deepEqual(normal.history, [["Hello"], ["Hello", "Hi!", "Hello"]]);
normal.close();
assert.equal(normal.audio, false);
assert.equal(normal.open, "");

const full = await fixture();
full.action(1);
full.tick();
full.action(3);
for (let i = 0; i < 125; i++) full.tick();
full.until(() => full.drains === 1);
assert.equal(full.micReads, 125);
assert.equal(full.requests.filter(p => p === "/transcribe-part").length, 4);
full.close();

for (const point of ["connect", "record", "/transcribe", "/respond", "/synthesize", "timeout", "offline", "error"]) {
    const f = await fixture();
    if (point === "connect") f.network = 0;
    if (point === "offline") f.network = 3;
    if (point === "error") f.fail = "/respond";
    f.action(1);
    f.tick();
    if (point === "timeout") {
        f.now = BigInt(process.argv[3] ?? 90000) * 1000n - 1n;
        f.tick();
        assert.equal(f.audio, true);
        f.now++;
        f.tick();
    } else if (point === "connect") {
        f.action(2);
    } else if (point === "offline") {
        assert.match(f.balloons.at(-1), /start failed/);
    } else {
        f.action(3);
        f.tick();
        if (point !== "record") {
            f.action(3);
            if (point === "error") f.until(() => f.balloons.at(-1).endsWith("turn failed"));
            else f.until(() => f.open === point);
        }
        f.close();
        if (point === "/synthesize") assert.equal(f.aborts, 1);
    }
    assert.equal(f.open, "");
    assert.equal(f.audio, false);
    f.network = 1;
    f.action(1);
    f.tick();
    assert.match(f.balloons.at(-1), /ready: record\/send$/);
    f.action(2);
    f.tick();
    assert.equal(f.audio, false);
}
console.log("Voice path guest passed two PTT turns, aborts at each stage, failure, deadline and restart.");
