const assert = require("node:assert/strict");
const fs = require("node:fs");
const { stripTypeScriptTypes } = require("node:module");
const path = require("node:path");
const vm = require("node:vm");

const motion = "firmware/ports/moddable/host/modules/motion";
const context = vm.createContext({ trace() {}, Uint8Array, ArrayBuffer });
const modules = new Map();
const pending = [];
const requests = [];
let repeat, crc;
const timer = {
	set(fn, delay) {
		if (!delay) pending.push(fn);
		return fn;
	},
	clear() {},
	repeat(fn, interval) {
		assert.equal(interval, 1000);
		repeat = fn;
	},
};
class Serial {
	constructor(options) {
		this.receive = options.onReadable;
	}
	read() {
		return this.rx.shift();
	}
	write(bytes) {
		const frame = Buffer.from(bytes);
		const read = frame[7] === 2;
		const address = frame.readUInt16LE(8);
		const data = read ? Buffer.alloc(frame.readUInt16LE(10)) : Buffer.alloc(0);
		if (read)
			data.writeInt32LE(address === 128 ? -9 : frame[4] === 1 ? 2040 : 2044);
		const status = [
			255,
			255,
			253,
			0,
			frame[4],
			4 + data.length,
			0,
			0x55,
			0,
			...data,
		];
		const sum = crc(status);
		const response = Buffer.from([...status, sum & 255, sum >> 8]);
		requests.push([frame, response]);
		pending.push(() => {
			this.rx = [...response];
			this.receive(this.rx.length);
		});
	}
}
function bind(name, exports) {
	modules.set(
		name,
		new vm.SyntheticModule(
			Object.keys(exports),
			function () {
				for (const [key, value] of Object.entries(exports))
					this.setExport(key, value);
			},
			{ context },
		),
	);
}
function load(file) {
	return new vm.SourceTextModule(
		stripTypeScriptTypes(fs.readFileSync(file, "utf8")),
		{
			context,
			identifier: file,
		},
	);
}
async function main() {
	bind("embedded:io/serial", { default: Serial });
	bind("mc/config", { default: {} });
	bind("timer", { default: timer });
	let seed = 1;
	bind("stackchan-util", {
		randomBetween(min, max) {
			seed ^= seed << 13;
			seed ^= seed >>> 17;
			seed ^= seed << 5;
			return min + ((max - min) * (seed >>> 0)) / 0x100000000;
		},
	});
	for (const [name, file] of [
		["payload-buffer", "payload-buffer.ts"],
		["protocols/dynamixel-codec", "protocols/dynamixel-codec.ts"],
		["servo-command-error", "internal/servo-command-error.ts"],
		["single-wait-slot", "internal/single-wait-slot.ts"],
		["protocols/dynamixel", "protocols/dynamixel.ts"],
	])
		modules.set(name, load(path.join(motion, file)));
	const mod = load("firmware/ports/moddable/mods/examples/dynamixel/mod.js");
	await mod.link((name) => modules.get(name));
	await mod.evaluate();
	crc = modules.get("protocols/dynamixel-codec").namespace.dynamixelCrc16;
	function drain() {
		while (pending.length) pending.shift()();
	}
	if (process.argv.includes("--baud")) {
		assert.equal(mod.namespace.changeBaudrate(), false);
		drain();
		assert.equal(repeat, undefined);
	} else {
		assert.equal(mod.namespace.onLaunch(), false);
		drain();
		for (let tick = 0; tick < 3; tick++) {
			repeat();
			drain();
		}
	}
	for (const [frame, response] of requests)
		console.log(frame.toString("hex"), response.toString("hex"));
}
main().catch((error) => {
	console.error(error);
	process.exitCode = 1;
});
