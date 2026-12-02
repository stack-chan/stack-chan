// Run from the repository root with node --experimental-vm-modules.
const fs = require("node:fs");
const path = require("node:path");
const vm = require("node:vm");
const root = process.cwd();
const { stripTypeScriptTypes } = require("node:module");
const motion = path.join(root, "firmware/ports/moddable/host/modules/motion");
const frames = [];
let timeout;
class Serial {
	write(bytes) {
		frames.push(Buffer.from(bytes));
	}
}
const modules = {
	"embedded:io/serial": Serial,
	"mc/config": {},
	timer: {
		set(fn) {
			timeout = fn;
			return 1;
		},
		clear() {
			timeout = undefined;
		},
	},
};
const context = vm.createContext({ trace() {}, Uint8Array, ArrayBuffer });
const linked = new Map();
for (const [name, value] of Object.entries(modules)) {
	linked.set(
		name,
		new vm.SyntheticModule(
			["default"],
			function () {
				this.setExport("default", value);
			},
			{ context },
		),
	);
}
function load(file) {
	return new vm.SourceTextModule(
		stripTypeScriptTypes(fs.readFileSync(file, "utf8")),
		{ context, identifier: file },
	);
}
async function main() {
	for (const [name, file] of [
		["payload-buffer", "payload-buffer.ts"],
		["servo-command-error", "internal/servo-command-error.ts"],
		["single-wait-slot", "internal/single-wait-slot.ts"],
	])
		linked.set(name, load(path.join(motion, file)));
	const protocol = load(path.join(motion, "protocols/rs30x.ts"));
	const mod = load(
		path.join(root, "firmware/ports/moddable/mods/examples/setup_rs30x/mod.js"),
	);
	for (const module of [protocol, mod]) {
		await module.link((name) => linked.get(name));
		await module.evaluate();
	}
	const Servo = protocol.namespace.default;
	const example = mod.namespace.default;
	const button = {};
	example.onContextCreated({
		input: { button: { a: button } },
		_driver: { _pan: new Servo({ id: 7 }) },
	});
	for (const pressed of [false, true, false, true, true]) {
		button.onEvent({ pressed });
		if (timeout) {
			const expire = timeout;
			timeout = undefined;
			expire();
		}
	}
	for (const frame of frames) console.log(frame.toString("hex"));
}
main().catch((error) => {
	console.error(error);
	process.exitCode = 1;
});
