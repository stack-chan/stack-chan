import assert from "node:assert/strict";
import fs from "node:fs";
let open = false,
	missing = true,
	card = [],
	sak = 0,
	balloon = "",
	delay = 0,
	writes = 0,
	reads = 0,
	value = "before",
	mismatch = false;
const buttons = [];
let selection;
const { instance } = await WebAssembly.instantiate(
	fs.readFileSync(process.argv[2]).subarray(20),
	{
		stackchan: {
			call(op, p, n) {
				const v = new DataView(instance.exports.memory.buffer, p, n),
					bytes = new Uint8Array(v.buffer, p, n);
				switch (op) {
					case 431: {
						buttons.push(v.getUint32(0, true));
						const labelAt = (offset) =>
							new TextDecoder().decode(
								bytes.subarray(offset, bytes.indexOf(0, offset)),
							);
						assert.equal(labelAt(120), "off");
						assert.deepEqual(
							Array.from({ length: v.getUint16(118, true) }, (_, i) =>
								labelAt(152 + i * 100),
							),
							["off", "250", "1000"],
						);
						break;
					}
					case 433:
						v.setUint16(4, 1, true);
						bytes.set(new TextEncoder().encode(selection), 6);
						break;
					case 28:
						buttons.push(v.getUint32(0, true));
						break;
					case 32:
						delay = v.getUint32(0, true);
						break;
					case 256: {
						const offset = bytes.findIndex((c, i) => i > 20 && c >= 32);
						balloon = new TextDecoder().decode(bytes.slice(offset));
						break;
					}
					case 236:
						v.setUint32(0, 1, true);
						break;
					case 231:
						if (missing) return -2;
						assert.ok(!open);
						open = true;
						break;
					case 232:
						open = false;
						break;
					case 233:
						assert.ok(open);
						bytes.fill(0);
						bytes[0] = card.length;
						bytes[1] = sak;
						bytes.set(card, 2);
						break;
					case 234:
						assert.ok(open);
						reads++;
						v.setUint16(12, 1, true);
						v.setUint16(14, value.length, true);
						bytes.set(new TextEncoder().encode(value), 16);
						break;
					case 235:
						assert.ok(open);
						writes++;
						if (!mismatch) value = "https://stack-chan.com/";
						break;
					default:
						throw Error("unexpected call " + op);
				}
				return 0;
			},
		},
	},
);
const event = (n) => assert.equal(instance.exports.stackchan_event(n), 0);
const press = (n) => event(0x10000 + n);
const select = (value) => {
	selection = value;
	event(0x74000001);
};
event(3);
assert.deepEqual(buttons, [1, 2, 3]);
assert.equal(open, false);
press(3);
assert.match(balloon, /start polling first/);
select("250");
assert.match(balloon, /unavailable/);
assert.equal(delay, 0);
missing = false;
select("1000");
assert.ok(open && delay === 1000);
select("250");
assert.equal(delay, 250);
event(4);
card = [4, 1, 2, 3];
event(4);
assert.match(balloon, /UID: 04010203/);
press(2);
assert.equal(reads, 1);
assert.match(balloon, /before/);
mismatch = true;
press(3);
assert.equal(writes, 1);
assert.match(balloon, /mismatch/);
mismatch = false;
press(3);
assert.match(balloon, /read-back OK/);
assert.equal(writes, 2);
sak = 8;
press(3);
assert.match(balloon, /Type 2 only/);
assert.equal(writes, 2);
card = [];
press(3);
assert.match(balloon, /no card/);
select("off");
assert.ok(!open && delay === 0);
event(2);
assert.equal(open, false);
console.log(
	"PASS simulated RFID presence, polling, UID, Type 2 writes only on action, read-back and close",
);
