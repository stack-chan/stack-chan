import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";

const file = await readFile(process.argv[2]);
let samples = [0], mouth, timer = 0, held = false, enabled = false, failed = false;
const {instance} = await WebAssembly.instantiate(file.subarray(20), {stackchan: {
    call(op, pointer, size) {
        const view = new DataView(instance.exports.memory.buffer, pointer, size);
        switch (op) {
        case 11:
            assert.equal(held, false);
            held = true;
            break;
        case 12: enabled = Boolean(view.getUint32(0, true)); break;
        case 14:
            assert.ok(held && enabled);
            if (failed) return -4;
            assert.equal(view.getUint32(0, true), 16000);
            for (let i = 4; i < size; i += 2)
                view.setInt16(i, samples[((i - 4) / 2) % samples.length], true);
            break;
        case 6: mouth = view.getFloat32(0, true); break;
        case 32: timer = view.getUint32(0, true); break;
        case 16: assert.ok(held); held = enabled = false; break;
        default: throw Error("Unexpected operation " + op);
        }
        return 0;
    }
}});
const event = instance.exports.stackchan_event;
assert.equal(event(3), 0);
for (const [pcm, expected] of [[[0], 0], [[-150, 0], .5], [[-32768, 32767], 1]]) {
    samples = pcm;
    assert.ok(timer);
    assert.equal(event(4), 0);
    assert.equal(mouth, expected);
}
failed = true;
assert.equal(event(4), -4);
assert.equal(timer, 0);
assert.equal(held, false);
assert.equal(event(2), 0);
