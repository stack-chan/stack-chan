import assert from 'node:assert/strict';
import fs from 'node:fs';

function load(path, handler) {
    let memory;
    const binary = fs.readFileSync(path).subarray(20);
    const instance = new WebAssembly.Instance(new WebAssembly.Module(binary), {
        stackchan: {call(op, offset, bytes) {
            return handler(op, new DataView(memory.buffer, offset, bytes), new Uint8Array(memory.buffer, offset, bytes));
        }}
    });
    memory = instance.exports.memory;
    return event => assert.equal(instance.exports.stackchan_event(event), 0);
}

let open = false, opens = 0, closes = 0, away = 0, retry = 0;
const targets = [];
const chunks = ['{"face":[]}|{"face":[{"x":3', '00,"y":20,"w":40,"h":8}]}|{"face":[', '{"x":284,"y":36,"w":8,"h":8}]}', ''];
const tracker = load(process.argv[2], (op, view, bytes) => {
    switch(op) {
    case 8: view.setUint32(0,1,true); break;
    case 21:
        assert.equal(open,false);
        assert.equal(view.getUint32(0,true),1);
        assert.equal(view.getUint32(16,true),0);
        assert.equal(new TextDecoder().decode(bytes.slice(24)), 'http://unitv2.local/func/result');
        view.setInt32(20, ++opens===1 ? 503 : 200,true); open=true; break;
    case 22: {
        assert.ok(open);
        const next = chunks.shift();
        const limit = bytes.length - 4;
        const chunk = new TextEncoder().encode(next.slice(0, limit));
        if (next.length > limit) chunks.unshift(next.slice(limit));
        view.setUint32(0,chunk.length,true); bytes.set(chunk,4); break;
    }
    case 23: assert.ok(open);open=false;closes++;break;
    case 32: retry=view.getUint32(0,true); break;
    case 181: targets.push([0,4,8].map(i=>view.getFloat32(i,true)));break;
    case 182: away++;break;
    default: throw Error('unhandled tracker call '+op);
    }
    return 0;
});
tracker(3); tracker(4);
assert.equal(retry,1000); assert.equal(closes,1);
while(chunks.length) tracker(4);
assert.equal(targets.length,2);
assert.deepEqual(targets[0],[Math.fround(.8),0,Math.fround(.05)]);
assert.ok(Math.abs(targets[1][1]-.08)<1e-6 && Math.abs(targets[1][2]-40/480)<1e-6);
assert.equal(opens,closes); tracker(2);assert.equal(away,1);

let enabled = false, count = 0, idle = 0;
const around = load(process.argv[3], (op,v)=>{
    switch(op) {
    case 9: v.setUint32(0,17,true); break;
    case 120: v.setUint32(0,1,true); v.setUint32(4,0,true);break;
    case 28: assert.equal(v.getUint32(0,true),1);break;
    case 31: break;
    case 32: assert.equal(v.getUint32(0,true),5000);break;
    case 181: {
        assert.ok(enabled);
        const [x,y,z]=[0,4,8].map(i=>v.getFloat32(i,true));
        assert.ok(x>=.4 && x<=1 && y>=-.4 && y<=.4 && z>=-.02 && z<=.2);count++;break;
    }
    case 182: idle++;break;
    default: throw Error('unhandled look-around call '+op);
    } return 0;
});
around(3);around(4);around(65537);enabled=true;
for(let i=0;i<3;i++) around(4);
around(65537);enabled=false;around(4);around(2);
assert.equal(count,3);assert.equal(idle,3);
console.log('PASS UnitV2 tracking and look-around guest lifecycle');
