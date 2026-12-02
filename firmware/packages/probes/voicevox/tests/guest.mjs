import assert from "node:assert/strict";
import fs from "node:fs";
import {spawnSync} from "node:child_process";

const [file, port, scenario, frames] = process.argv.slice(2);
let emotion, guest, body, cursor, timer = false, reads = 0, count = 0, leased = false, sawRelease = false;
const send = (code, address, length) => {
    const data = Buffer.from(guest.exports.memory.buffer, address, length);
    switch (code) {
    case 21: { // SC_HTTP_OPEN
        assert.equal(body, undefined);
        let pos = 24;
        const field = (i) => { let n=data.readUInt32LE(i); let out=data.subarray(pos,pos+n); pos+=n; return out; };
        const url = new URL(field(4).toString());
        const contentType = field(8).toString();
        assert.equal(field(12).length, 0);
        const input = field(16);
        assert.equal(url.host, "voicevox.local:50021");
        assert.equal(data.readUInt32LE(0), 1);
        const res = spawnSync("curl", ["--silent","--show-error","--max-time","5","--noproxy","*",
            "--header", "Content-Type: " + contentType, "--data-binary","@-","--write-out","%{http_code}",
            "http://127.0.0.1:" + port + url.pathname + url.search], {input});
        assert.equal(res.status, 0, res.stderr?.toString());
        body = res.stdout.subarray(0,-3);
        data.writeInt32LE(Number(res.stdout.subarray(-3).toString()),20);
        cursor = reads = 0;
        return 0;
    }
    case 22: { // SC_HTTP_READ
        assert.ok(body);
        const sizes = [1,7,13,1024,2047];
        const n = Math.min(sizes[reads++ % sizes.length], data.length-4, body.length-cursor);
        body.copy(data,4,cursor,cursor+n); cursor += n; data.writeUInt32LE(n,0);
        return 0;
    }
    case 4: emotion = data.readUInt32LE(0); return 0;
    case 32: timer = data.readUInt32LE(0) > 0; return 0;
    case 23: body = undefined; return 0;
    case 11: assert.equal(leased,false); leased=true; return 0;
    case 15:
        assert.ok(leased && length > 4 && length <= 2052);
        assert.equal(data.readUInt32LE(0),24000);
        for (let pos=4; pos<length; pos+=2) assert.equal(data.readInt16LE(pos), (count++ % 30000)-15000);
        return 0;
    case 16: assert.ok(leased); leased=false; sawRelease=true; return 0;
    default: throw Error("unexpected operation " + code);
    }
};
({instance:guest} = await WebAssembly.instantiate(fs.readFileSync(file), {stackchan:{call:send}}));
assert.equal(guest.exports.stackchan_event(0), 0);
assert.equal(guest.exports.stackchan_event(3), 0);
let result = guest.exports.stackchan_event(1);
while (!result && timer) { timer = false; result = guest.exports.stackchan_event(4); }
assert.equal(result, 0);
assert.equal(emotion, scenario === "ok" ? 0 : 2);
assert.equal(body, undefined);
assert.equal(leased, false);
if (scenario === "ok") assert.equal(count, Number(frames));
if (scenario === "truncated") assert.ok(count > 0 && count < Number(frames));
if (scenario === "stereo" || scenario === "provider-error") assert.equal(count, 0);
assert.equal(sawRelease, scenario === "ok" || scenario === "truncated");
assert.equal(guest.exports.stackchan_event(2), 0);
