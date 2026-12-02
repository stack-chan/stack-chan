import assert from "node:assert/strict";
import {spawnSync} from "node:child_process";
import {readFile} from "node:fs/promises";

const source=await readFile(new URL("../../../ports/moddable/mods/examples/monologue/speeches_monologue.js",import.meta.url),"utf8");
const {speeches}=await import("data:text/javascript;base64,"+Buffer.from(source).toString("base64"));
const original=Object.values(speeches);
const namedReadings=new Map([
    [2, "nankawasureterukigasuru,."],
    [9, "chapatittehibiki,nandodemokuchinidashiteikitai."],
    [12, "sutakkuchanwakawaii."],
    [13, "chichi,haha,sutakkuchan."],
    [14, "sukisukitaiyakii."],
    [18, "ofutuntogattaishitai.ofutunchanninaru."],
    [20, "sessha,okatazukenigatezamuraidegozaru."],
    [24, "sutakkuchanwafuemasu."],
    [25, "shirabetaruutotokotonarumichio,kandearuitechikokusuru."],
    [28, "heyakaratachiagatteoshigotoshiyoune."],
    [29, "emugosutakku,emufaibusutakku,."],
]);
const expected=original.map((text,i)=>namedReadings.has(i+1)?[100,namedReadings.get(i+1)]:[103,text]);
const expectedLine=(op,text)=>expected.findIndex(([kind,value])=>op===kind && text===value);
assert.equal(original.length,30);
assert.equal(new Set(original).size,original.length);
const words=(...values)=>{const bytes=Buffer.alloc(values.length*4);values.forEach((v,i)=>bytes.writeUInt32LE(v>>>0,i*4));return bytes;};
for(const [index,path] of process.argv.slice(2,4).entries()){
    const ordered=index===1;
    const module=await WebAssembly.compile((await readFile(path)).subarray(20));
    let instance,pressed=false,reads=0,busy=false,closes=0,writes=0;
    const spoken=[],trace=[];
    function host(op,p,n){
        const b=Buffer.from(instance.exports.memory.buffer,p,n);
        switch(op){
        case 120:b.writeUInt32LE(1,0);b.writeUInt32LE(1,4);break;
        case 125:b.writeUInt32LE(1,0);b.writeUInt32LE(0,4);b.writeUInt32LE(Number(pressed),20);break;
        case 11:assert.ok(!busy);busy=true;break;
        case 100:case 103:{
            assert.ok(busy);const at=expectedLine(op,b.subarray(4).toString("utf8"));assert.notEqual(at,-1);
            spoken.push(original[at]);reads=0;break;
        }
        case 104:if(reads++)return 0;b.writeInt16LE(4321);return 1;
        case 15:assert.ok(busy);assert.equal(b.readUInt32LE(0),24000);assert.equal(b.readInt16LE(4),4321);writes++;break;
        case 16:assert.ok(busy);busy=false;closes++;break;
        }
        return 0;
    }
    instance=await WebAssembly.instantiate(module,{stackchan:{call(op,p,n){const code=host(op,p,n);trace.push(words(op,n,code),Buffer.from(new Uint8Array(instance.exports.memory.buffer,p,n)));return code;}}});
    const event=id=>{trace.push(words(0xffffffff,id));assert.equal(instance.exports.stackchan_event(id),0);};
    event(3);event(6);assert.equal(spoken.length,0);
    const seen=new Set();
    for(let i=0;i<500&&seen.size<original.length;i++){
        pressed=true;event(6);assert.ok(busy);assert.equal(spoken.length,i+1);
        event(1);assert.equal(spoken.length,i+1);
        pressed=false;event(6);event(4);event(4);assert.ok(!busy);
        seen.add(spoken.at(-1));
    }
    assert.equal(seen.size,30);
    if(ordered){assert.deepEqual(spoken,original);event(1);assert.equal(spoken.length,30);}
    else assert.ok(spoken.some((text,i)=>text!==original[i%original.length]));
    assert.equal(writes,spoken.length);assert.equal(closes,spoken.length);event(2);
    if(process.argv[4]){
        const result=spawnSync(process.argv[4],[path],{input:Buffer.concat(trace),encoding:"utf8"});
        assert.equal(result.status,0,result.stderr);
    }
    console.log((ordered?"ordered":"normal")+": "+spoken.length+" submissions, all 30 original phrases");
}
