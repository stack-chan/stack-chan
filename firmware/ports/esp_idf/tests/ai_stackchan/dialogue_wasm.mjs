import assert from 'node:assert/strict';
import {readFile} from 'node:fs/promises';
import {spawnSync} from 'node:child_process';
import {decodeModel,encodeModel} from './model_fixture.mjs';

const wasm=await WebAssembly.compile((await readFile(process.argv[2])).subarray(20));
const encode=new TextEncoder(), decode=new TextDecoder();
const text=x=>decode.decode(x);
for(const physical of [false,true]) {
    let guest, now=100, pending, terminal, audio=false, motion=false, registered=false, menu=false;
    let emotion=0, button, output=0, transcripts=0, answers=0, speech=0, inputOn=false, reports=[];
    let frame=false, observed=0, widgets=0;
    const emotions=[], menus=[], leases=[];
    const transcript=[];
    const words=(...values)=>{
        const out=Buffer.alloc(values.length*4);
        values.forEach((v,i)=>out.writeUInt32LE(v>>>0,i*4));
        return out;
    };
    function host(op,p,n) {
        const d=new DataView(guest.exports.memory.buffer,p,n), b=new Uint8Array(d.buffer,p,n);
        // Finish boot before exercising IMU and PTT input subscriptions.
        if(op===540) { d.setUint32(0,1,true); return 0; }
        if(op===541) { d.setUint32(4,2,true); return 0; }
        if(op===474) return encodeModel(b);
        if(op===475) return decodeModel(b);
        if(op===90) {
            const key=text(b.subarray(16,32)).split('\0')[0];
            const value=key==='token'?'fixture':undefined;
            if(!value) return -3;
            d.setUint32(32,3,true); d.setUint32(36,value.length,true); b.set(encode.encode(value),44);
        } else if(op===35) d.setBigUint64(0,BigInt(now)*1000n,true);
        else if(op===120) { d.setUint32(0,5,true); d.setUint32(4,Number(physical),true); }
        else if(op===80) d.setUint32(0,Number(!physical),true);
        else if(op===82) {
            assert.ok(!frame);frame=true;d.setUint32(8,15,true);d.setUint32(12,3072,true);
        } else if(op===83) {
            assert.ok(frame);
            const off=d.getUint32(4,true),size=Math.min(2048,3072-off);
            d.setUint32(8,size,true);b.fill(0x5a,12,12+size);
        } else if(op===84){assert.ok(frame);frame=false;}
        else if(op===473) d.setBigUint64(0,1796075999123n,true);
        else if(op===125 && button) { d.setUint32(0,button.imu?4:1,true); d.setUint32(4,button.imu?1:0,true); d.setUint32(20,Number(Boolean(button.pressed)),true); button=undefined; }
        else if(op===470) { assert.ok(!physical); d.setUint32(0,1,true); registered=true; }
        else if(op===471) { assert.ok(registered); registered=false; }
        else if(op===150) { d.setUint16(0,1,true); widgets=0; }
        else if(op===370) {
            assert.equal(d.getUint32(0,true),1);
            assert.equal(d.getUint16(4,true),0);
            assert.ok(d.getUint16(6,true)<=widgets && widgets<16);
            d.setUint16(4,++widgets,true);
        } else if(op===28) {
            const names=text(b);
            if(names.includes('ai-end-conversation')) menu=true;
            menus.push(names);
        } else if(op===29 && text(b).includes('ai-end-conversation')) menu=false;
        else if(op===472) d.setUint32(0,Number(motion),true);
        else if(op===4) { emotion=d.getUint32(0,true); emotions.push(emotion); }
        else if(op===11) {
            const bytes=d.getUint32(4,true);
            if(bytes>24000)return -5;
            assert.equal(audio,false);audio=true;leases.push('open');
            assert.equal(d.getUint32(0,true),250);assert.ok(bytes>=12000);
        }
        else if(op===16) { assert.equal(audio,true);audio=false;leases.push('close'); }
        else if(op===12) inputOn=Boolean(d.getUint32(0,true));
        else if(op===14) { assert.ok(audio && inputOn); assert.equal(d.getUint32(0,true),16000);d.setInt16(4,-1234,true); }
        else if(op===15) { assert.ok(audio);assert.equal(d.getUint32(0,true),24000);assert.equal(d.getInt16(4,true),0x1234);output+=(n-4)/2; }
        else if(op===21) {
            assert.equal(pending,undefined);
            let offset=24;const fields=[];
            for(let i=1;i<5;++i){const len=d.getUint32(i*4,true);fields.push(b.subarray(offset,offset+len));offset+=len;}
            assert.equal(text(fields[2]),'Bearer fixture');
            const path=new URL(text(fields[0])).pathname;
            if(path==='/v1/audio/transcriptions'){
                ++transcripts;
                const body=Buffer.from(fields[3]), start=body.indexOf('RIFF');
                assert.ok(start>=0);assert.equal(body.readInt16LE(start+44),-1234);
                pending=[encode.encode(JSON.stringify({text:'質問'+transcripts}))];
            }else if(path==='/v1/responses'){
                const r=JSON.parse(text(fields[3]));
                const reply=t=>({type:'message',id:'m',role:'assistant',phase:'final_answer',content:[{type:'output_text',text:t}]});
                let items;
                if(!r.tools){
                    assert.ok(frame);assert.ok(r.input[0].content[1].image_url.endsWith('Wlpa'));++observed;items=[reply('見えたよ')];
                }else if(!physical && transcripts===1 && r.input.at(-1).type==='message'){
                    items=[{type:'function_call',id:'f',call_id:'f',name:'set_emotion',arguments:'{"emotion":"HAPPY"}'},
                           {type:'function_call',id:'o',call_id:'o',name:'observe',arguments:'{"question":"なにが見える？"}'}];
                }else{
                    ++answers;
                    if(r.input.at(-1).type==='message') assert.equal(r.input.at(-1).content[0].text,'質問'+transcripts);
                    else assert.deepEqual(JSON.parse(r.input.at(-1).output),{text:'見えたよ',capturedAtMs:1796075999123});
                    if(answers>=2 && answers<=14) {
                        const expected=[];
                        for(let previous=Math.max(1,answers-12);previous<answers;++previous)
                            expected.push('質問'+previous,'返事'+previous);
                        expected.push('質問'+answers);
                        assert.deepEqual(r.input.filter(x=>x.type==='message').map(x=>x.content[0].text),expected);
                    }
                    items=[reply('返事'+answers)];
                }
                terminal={response:{id:'response',status:'completed',output:items}};
                pending=[];
            }else{
                assert.equal(path,'/v1/audio/speech');
                assert.equal(JSON.parse(text(fields[3])).input,'返事'+answers);
                ++speech;
                const samples=speech<=2?24000:1;
                const payload=Buffer.alloc(samples*2,Buffer.from([0x34,0x12]));
                pending=[];
                for(let offset=0;offset<payload.length;offset+=4096)
                    pending.push(payload.subarray(offset,offset+4096));
            }
            d.setInt32(20,200,true);
        } else if(op===22) {
            const part=pending.shift()??new Uint8Array();
            d.setUint32(0,part.length,true);b.set(part,4);
        } else if(op===461) { const part=encode.encode(JSON.stringify(terminal)); b.set(part); return part.length; }
        else if(op===23) { assert.ok(pending); pending=undefined; }
        else if(op===256) reports.push(text(b));
        return 0;
    }
    guest=await WebAssembly.instantiate(wasm,{stackchan:{call(op,p,n){
        const result=host(op,p,n);
        transcript.push(words(op,n,result),Buffer.from(new Uint8Array(guest.exports.memory.buffer,p,n)));
        return result;
    }}});
    const e=guest.exports.stackchan_event;
    const send=(id)=>{transcript.push(words(0xffffffff,id));assert.equal(e(id),0);};
    send(0); send(3);
    assert.equal(registered,!physical);assert.ok(menu);
    const tick=()=>{now+=20;send(4);};
    now+=3100;
    for(let j=0;j<8;++j)tick();
    const fallen=()=>{button={imu:true};send(6);};
    fallen();assert.equal(emotion,1);
    const press=down=>{
        if(physical){button={pressed:down};send(6);}
        else send(0x75000000+2+Number(down));
    };
    press(true);press(false);tick();assert.equal(audio,false);
    let expectedFrames=0;
    for(let i=0;i<14;i++){
        press(true);tick();tick();assert.equal(emotion,3);
        if(i<2)for(let j=0;j<34;++j)tick();
        fallen();assert.equal(emotion,3);
        press(false);assert.equal(emotion,5);
        expectedFrames+=i<2?24000:1;
        for(let j=0;j<160 && (output!==expectedFrames || emotion!==0);j++)tick();
        assert.equal(output,expectedFrames,JSON.stringify(reports));
        assert.equal(emotion,0);
    }
    assert.deepEqual([transcripts,answers,speech],[14,14,14]);
    assert.equal(observed,physical?0:1);assert.ok(!frame);
    send(0x10000+219);
    assert.equal(audio,false);assert.deepEqual(leases,['open','close']);
    press(true);tick();tick();press(false);press(true);tick();tick();press(false);
    ++expectedFrames;
    for(let j=0;j<32 && (output!==expectedFrames || emotion!==0);j++)tick();
    assert.deepEqual([transcripts,answers,speech,output],[15,15,15,expectedFrames],JSON.stringify(reports));
    assert.equal(emotion,0);
    send(2);assert.ok(!registered && !menu);
    if(process.argv[3]){
        const replay=spawnSync(process.argv[3],[process.argv[2]],{input:Buffer.concat(transcript),encoding:'utf8'});
        assert.equal(replay.status,0,replay.stderr || String(replay.error || replay.signal));
    }
}
