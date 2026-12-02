import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
import {crc32} from "node:zlib";

const packageBytes = await readFile(process.argv[2]);
const tts = process.argv[3] === "--tts";
const signal = Uint8Array.from({length: tts ? 1312382 : 96000}, (_, i) => i * 133 + Math.floor(i / 351));
for (const failStats of [false, true]) {
    let pcm = signal;
    let guest, position, written, drained, posted = 0;
    let online = false, verifier = false;
    let ticks = 0, reads = 0, drainTick = -1;
    const {instance} = await WebAssembly.instantiate(packageBytes.subarray(20), {stackchan: {call(op, ptr, size) {
        const bytes = new Uint8Array(guest.memory.buffer, ptr, size);
        const view = new DataView(bytes.buffer, ptr, size);
        const u32 = offset => view.getUint32(offset, true);
        const put = (offset, value) => view.setUint32(offset, value, true);
        switch (op) {
            case 1: assert.equal(new TextDecoder().decode(bytes), "clap"); break;
            case 4: case 23: case 32: break;
            case 25: put(0, online ? 1 : 3); break;
            case 26: put(0, crc32(bytes.subarray(4), u32(0))); break;
            case 11: assert.equal(u32(0), 750); assert.equal(u32(4), 24000); drained = false; break;
            case 13: assert.equal(view.getFloat32(0, true), 0.75); break;
            case 15:
                assert.ok(position >= Math.min(16000,pcm.length));
                assert.equal(u32(0), 16000);
                assert.deepEqual(bytes.subarray(4), pcm.subarray(written, written + size - 4));
                written += size - 4;
                break;
            case 16: assert.equal(reads, 0); drained = true; drainTick = ticks; break;
            case 33:
                if (!u32(0)) { 
                    assert.ok(drained);
                    put(4, 72);
                    [3000000n, 42000n, 2990000n, 60000n].forEach((v, i) => view.setBigUint64(8 + i * 8, v, true));
                }
                break;
            case 34:
                assert.equal(size, 28);
                if (!verifier) return -4;
                assert.ok(drained);
                if (failStats) return -4;
                [written / 2, 144000, 48000, 2, 1300, 0, 9000].forEach((v, i) => put(i * 4, v));
                break;
            case 21:
                if (!verifier) return -4;
                if (!u32(0) || new TextDecoder().decode(bytes.subarray(24,24+u32(4))).endsWith("/synthesize")) {
                    if (tts) {
                        assert.equal(u32(0), 1);
                        const text = new TextDecoder("utf-8", {fatal:true}).decode(bytes.subarray(size - u32(16)));
                        assert.match(text, /スタックチャン/);
                        pcm = signal.subarray(0,[1312382,341444,122][posted % 3]);
                    } else assert.equal(u32(0),0);
                    position = written = 0;
                    put(20, 200);
                } else {
                    assert.ok(drainTick < ticks);
                    const report = new DataView(bytes.buffer, ptr + size - 80, 80);
                    assert.equal(report.getUint32(0, true), pcm.length);
                    assert.equal(report.getUint32(4, true), crc32(pcm));
                    assert.equal(report.getUint32(12, true), 72);
                    const stats = Array.from({length:7}, (_, i) => report.getUint32(48 + i * 4, true));
                    assert.deepEqual(stats, failStats ? Array(7).fill(0) : [pcm.length/2,144000,48000,2,1300,0,9000]);
                    assert.equal(report.getInt32(76, true), failStats ? -4 : 0);
                    put(20, ++posted % 3 === 0 ? 204 : 202);
                }
                break;
            case 22: {
                assert.ok(++reads <= (tts ? 8 : 4));
                const fragment = tts ? 3201 + position % 4991 : 1 + position % 997;
                const n = Math.min(pcm.length - position, size - 4, fragment);
                bytes.set(pcm.subarray(position, position + n), 4);
                put(0, n);
                position += n;
                break;
            }
            default: assert.fail("Unexpected host operation " + op);
        }
        return 0;
    }}});
    guest = instance.exports;
    assert.equal(guest.stackchan_event(3), 0);
    online = true;
    assert.equal(guest.stackchan_event(1), 0);
    const timerEvent = () => {
        ++ticks;
        reads = 0;
        assert.equal(guest.stackchan_event(4), 0);
    };
    for (let i = 0; i < 3; ++i) timerEvent();
    verifier = true;
    for (const target of [3, 6]) {
        assert.equal(guest.stackchan_event(1), 0);
        for (let i = 0; posted < target && i < 400; ++i) {
            assert.equal(guest.stackchan_event(1), 0);
            timerEvent();
        }
        assert.equal(posted, target);
    }
    assert.equal(guest.stackchan_event(2), 0);
}
console.log("Verified offline and verifier failure recovery, touch reruns, prefill, PCM integrity and playback stats.");



