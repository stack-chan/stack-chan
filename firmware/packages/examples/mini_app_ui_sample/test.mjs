import assert from 'node:assert/strict';
import {readFile, writeFile} from 'node:fs/promises';
import path from 'node:path';

const [file, output] = process.argv.slice(2);
const source = await readFile(file);
const decoder = new TextDecoder();
let app, session = 0, widgets = [], buildPending, toast, closed;
const {instance} = await WebAssembly.instantiate(source.subarray(20), {stackchan: {call(op, address, size) {
    const packet = new DataView(instance.exports.memory.buffer, address, size);
    const text = (offset, length) => decoder.decode(new Uint8Array(packet.buffer, address + offset, length)).split('\0')[0];
    switch (op) {
    case 36:
        assert.equal(text(4, 65), 'sample.ui-playground');
        app = packet.getUint32(0, true);
        break;
    case 443:
        assert.equal(packet.getUint32(0, true), app);
        widgets = [];
        buildPending = false;
        packet.setUint32(0, ++session, true);
        break;
    case 153: packet.setUint32(0, session, true); break;
    case 370: {
        assert.equal(packet.getUint32(0, true), session);
        assert.ok(widgets.length < 16);
        const id = widgets.length + 1;
        packet.setUint16(4, id, true);
        widgets.push({
            id, kind: packet.getUint16(8, true), text: text(30, 54), rect: [12, 14, 16, 18].map(offset => packet.getInt16(offset, true)),
            color: packet.getUint16(10, true), pressed: packet.getUint16(24,true), opacity: packet.getUint8(27),
            raw: Buffer.from(new Uint8Array(packet.buffer, address, size))
        });
        break;
    }
    case 372: buildPending = true; break;
    case 43: toast = packet.getUint32(4, true); break;
    case 40: closed = true; break;
    default: throw Error('Unexpected import ' + op);
    }
    return 0;
}}});
const event = n => assert.equal(instance.exports.stackchan_event(n), 0);
function build() {
    for (let i = 0; buildPending; ++i) {
        assert.ok(i < 16);
        buildPending = false;
        event(0x73010000);
    }
}
const lookup = text => widgets.find(n => n.text === text);
const click = text => { const n = lookup(text); assert.equal(n.kind, 22); event(0x73000000 + n.id); build(); };
const mark = () => widgets.find(n => n.rect[2] === 12 && n.rect[3] === 12).rect[1];
async function capture(name) {
    if (output) await writeFile(path.join(output, name + '.nodes'), Buffer.concat(widgets.map(n => n.raw)));
}
event(3);
function open() { closed = false; event(0x20000 + app); build(); }
open();
assert.equal(mark(), 77);
assert.deepEqual(lookup('Ocean').rect, [12,68,296,30]);
assert.deepEqual(lookup('About').rect, [12,164,108,30]);
assert.equal(lookup('About').pressed, 0x1a7b);
assert.equal(lookup('Exit').pressed, 0xcebc);
await capture('initial');
click('Forest');
assert.equal(mark(), 107); assert.ok(lookup('Forest selected')); assert.equal(toast, 1400);
click('Sunset');
assert.equal(mark(), 137); assert.ok(lookup('Sunset selected')); assert.equal(toast, 1400);
await capture('toast');
event(0x60000 + app); build(); assert.ok(lookup('Choose a theme color'));
await capture('sunset');
click('About');
assert.ok(lookup('Choices, overlay, and toast.'));
assert.deepEqual(widgets.find(n => n.opacity === 0).rect, [0,0,320,196]);
await capture('help');
click('Exit'); assert.ok(!closed && lookup('Close'));
click('Forest'); assert.equal(mark(),137);
click('Close'); assert.ok(!lookup('Close'));
click('Exit'); assert.ok(closed);
event(0x30000 + app); open(); assert.equal(mark(),77);
console.log('PASS original layout, styled buttons, renewed toast, timeout, modal isolation, exit and reopen');
