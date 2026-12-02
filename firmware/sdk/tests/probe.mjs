import assert from "node:assert/strict";
import { crc32 } from "node:zlib";
import { spawn } from "node:child_process";
import { once } from "node:events";
import { readFile } from "node:fs/promises";
import { fileURLToPath } from "node:url";
import { Worker, isMainThread, parentPort } from "node:worker_threads";

if (!isMainThread) {
    let reader, pending = new Uint8Array();
    parentPort.on("message", async ({op, headers, body, capacity, mailbox}) => {
        const state = new Int32Array(mailbox, 0, 3);
        try {
            if (op === 21) {
                const response = await fetch(headers.url, {
                    method: headers.method, body, headers: headers.contentType ? {"Content-Type":headers.contentType} : {}
                });
                reader = response.body?.getReader();
                state[1] = response.status;
            } else if (op === 22) {
                if (pending.length === 0) pending = (await reader.read()).value ?? new Uint8Array();
                const count = Math.min(capacity, pending.length);
                new Uint8Array(mailbox, 12).set(pending.subarray(0,count));
                state[1] = count;
                pending = pending.subarray(count);
            } else {
                await reader?.cancel();
                reader = undefined;
                pending = new Uint8Array();
            }
        } catch (error) {
            console.error(error);
            state[2] = -4;
        } finally {
            Atomics.store(state,0,1);
            Atomics.notify(state,0);
        }
    });
} else {
    // Build the probe with --origin http://127.0.0.1:PORT. The transport
    // uses real HTTP. Frame progress here models a display ticking at 25 Hz.
    const [path, port] = process.argv.slice(2);
    const origin = "http://127.0.0.1:" + port;
    const verifier = fileURLToPath(new URL("../../packages/probes/render_while_receiving/probe.py", import.meta.url));
    const server = spawn(process.env.PYTHON || "python", ["-u", verifier, "serve", "--port", port, "--runs", "2", "--timeout", "25"]);
    const ended = once(server,"exit");
    const net = new Worker(new URL(import.meta.url));
    try {
        await Promise.race([once(server.stdout, "data"), ended.then(() => { throw Error("server startup failed"); })]);
        const file = await readFile(path);
        let wasm;
        const emotions = [];
        let windowStart=0, scheduled=0, trials=0;
        const rows = [];
        server.stdout.on("data", chunk => rows.push(chunk.toString()));
        const {instance} = await WebAssembly.instantiate(file.subarray(20), {stackchan:{call(op, ptr, size) {
            const bytes = new Uint8Array(wasm.memory.buffer, ptr, size);
            const view = new DataView(wasm.memory.buffer, ptr, size);
            if (op === 1) { assert.equal(new TextDecoder().decode(bytes),"clap"); return 0; }
            if (op === 4) { emotions.push(view.getUint32(0,true)); return 0; }
            if (op === 25) { assert.equal(view.getUint32(0,true),20000); view.setUint32(0,1,true); return 0; }
            if (op === 26) { view.setUint32(0,crc32(bytes.subarray(4),view.getUint32(0,true)),true); return 0; }
            if (op === 32) { scheduled = view.getUint32(0,true); return 0; }
            if (op === 33) {
                const now = Math.floor(performance.now()*1000);
                if (view.getUint32(0,true) === 1) { windowStart = now; return 0; }
                assert.ok(windowStart);
                const first = (Math.floor(windowStart/40000)+1)*40000;
                const last = Math.floor(now/40000)*40000;
                const frames = last >= first ? (last-first)/40000+1 : 0;
                view.setUint32(4,frames,true);
                view.setBigUint64(8,BigInt(now-windowStart),true);
                view.setBigUint64(16,BigInt(frames ? first-windowStart : 0),true);
                view.setBigUint64(24,BigInt(frames ? last-windowStart : 0),true);
                view.setBigUint64(32,BigInt(frames > 1 ? 40000 : 0),true);
                windowStart = 0;
                return 0;
            }
            assert.ok([21,22,23].includes(op));
            const mailbox = new SharedArrayBuffer(12 + 8192);
            const state = new Int32Array(mailbox,0,3);
            let body, headers;
            if (op === 21) {
                let offset = 24;
                const fields = [4,8,12,16].map(i => {
                    const next = offset + view.getUint32(i,true);
                    const result = bytes.slice(offset,next);
                    offset = next;
                    return result;
                });
                const url = new TextDecoder().decode(fields[0]);
                assert.equal(new URL(url).origin, origin);
                headers = {url, method:view.getUint32(0,true) ? "POST" : "GET",
                    contentType:new TextDecoder().decode(fields[1])};
                body = fields[3].length ? fields[3] : undefined;
            }
            net.postMessage({op,headers,body,capacity:size-4,mailbox});
            assert.notEqual(Atomics.wait(state,0,0,12000),"timed-out");
            if (state[2]) return state[2];
            if (op === 21) view.setInt32(20,state[1],true);
            if (op === 22) {
                view.setUint32(0,state[1],true);
                bytes.set(new Uint8Array(mailbox,12,state[1]),4);
            }
            return 0;
        }}});
        wasm = instance.exports;
        for (const event of [0,3]) assert.equal(wasm.stackchan_event(event),0);
        while (scheduled) {
            assert.equal(scheduled,2000);
            await new Promise(done => setTimeout(done,scheduled));
            scheduled = 0;
            assert.ok(++trials <= 2);
            assert.equal(wasm.stackchan_event(4),0);
        }
        assert.equal(trials,2);
        assert.equal(wasm.stackchan_event(2),0);
        assert.deepEqual(emotions,[3]);
        assert.equal((await ended)[0],0);
        const summary = JSON.parse(rows.join("").trim().split("\n").at(-1));
        assert.equal(summary.runs,2);
        for (const name of ["idle","stream"]) {
            assert.equal(summary[name].weighted_fps,25);
            assert.equal(summary[name].max_gap_us,40000);
        }
        console.log("Paired idle/stream trials passed over TCP, including weighted FPS and maximum gap (simulated display).");
    } finally {
        server.kill();
        await net.terminate();
    }
}
