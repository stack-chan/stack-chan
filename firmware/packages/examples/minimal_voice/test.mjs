import assert from 'node:assert/strict';
import {readFile} from 'node:fs/promises';
import {spawnSync} from 'node:child_process';
import {decodeModel,encodeModel} from '../../../ports/esp_idf/tests/ai_stackchan/model_fixture.mjs';

const wasm=await WebAssembly.compile((await readFile(process.argv[2])).subarray(20));
const utf8=new TextEncoder(), read=b=>new TextDecoder().decode(b);
const word=(...v)=>{const b=Buffer.alloc(v.length*4);v.forEach((x,i)=>b.writeUInt32LE(x>>>0,4*i));return b;};
const loopback=process.env.MINIMAL_VOICE_LOOPBACK_PORT, ca=process.env.MINIMAL_VOICE_CA;
function postLocal(path, body) {
    assert.match(loopback,/^[1-9][0-9]{0,4}$/);
    assert.ok(Number(loopback)<65536 && ca);
    const response=spawnSync('curl',['--silent','--show-error','--fail','--max-time','15',
        '--noproxy','*','--cacert',ca,'-H','Authorization: Bearer fixture','-H','Content-Type: application/json',
        '--data-binary','@-','https://127.0.0.1:'+loopback+path],{input:body});
    assert.equal(response.status,0,response.stderr.toString());
    return response.stdout;
}
for(const scenario of loopback?['wire']:['two','model-override','missing-token','acquire-failed','tts-failed','model-failed','drain-failed','dispose']) {
    let guest, terminal, requests=0,speech=0,writes=0,drains=0,opens=0,closes=0;
    let play=[],active=false,leased=false,failure=false;const trace=[];
    const reason={type:'reasoning',id:'rs-1',summary:[]};
    const reply=i=>({type:'message',id:'msg-'+i,role:'assistant',phase:'final_answer',content:[{type:'output_text',text:i===1?'Hello!':'You said hello.'}]});
    function host(op,p,n){
        const d=new DataView(guest.exports.memory.buffer,p,n),b=new Uint8Array(d.buffer,p,n);
        if(op===474)return encodeModel(b);
        if(op===475)return decodeModel(b);
        if(op===25){d.setUint32(0,1,true);}else if(op===90){
            const key=read(b.subarray(16,32)).split('\0')[0];
            const value=key==='token'&&scenario!=='missing-token'?'fixture':key==='model'&&scenario==='model-override'?'fixture-model':'';
            if(!value)return -3;
            d.setUint32(32,3,true);d.setUint32(36,value.length,true);b.set(utf8.encode(value),44);
        }else if(op===11){if(scenario==='acquire-failed')return -4; assert.ok(!leased);leased=true;opens++;}
        else if(op===12){assert.equal(d.getUint32(0,true),0);}
        else if(op===14)assert.fail('Muted microphone was read');
        else if(op===16){assert.ok(leased);leased=false;closes++;}
        else if(op===21){
            assert.ok(leased && !active);active=true;let at=24;const fields=[];
            for(let i=1;i<=4;i++){const length=d.getUint32(i*4,true);fields.push(read(b.subarray(at,at+length)));at+=length;}
            assert.equal(fields[2],'Bearer fixture');const body=JSON.parse(fields[3]);
            let status=200;
            if(fields[0]==='https://api.openai.com/v1/responses'){
                requests++; assert.equal(requests,drains+1);
                assert.equal(body.instructions,'Reply in one short sentence.');assert.equal(body.model,scenario==='model-override'?'fixture-model':'gpt-4o-mini');
                assert.equal(body.store,false);assert.equal(body.stream,true); assert.ok(!body.previous_response_id && !body.tools);
                const items=body.input;
                assert.equal(items[0].content[0].text,'Hello.');
                if(requests===2){assert.deepEqual(items.slice(1,3),[reason,reply(1)]);assert.equal(items[3].content[0].text,'What did I just say?');}
                terminal={type:'response.completed',response:{id:'r',status:'completed',output:requests===1?[reason,reply(1)]:[reply(2)]}};
                if(scenario==='wire'){
                    const data=postLocal('/v1/responses',fields[3]).toString();
                    assert.match(data,/^data: /); terminal=JSON.parse(data.slice(6).trim());
                }
                if(scenario==='model-failed')status=503;
            }else{
                assert.equal(fields[0],'https://api.openai.com/v1/audio/speech');speech++;
                assert.deepEqual(body,{model:'tts-1',input:reply(speech).content[0].text,voice:'alloy',response_format:'pcm'});
                if(scenario==='tts-failed')status=503;
                if(scenario==='wire'){
                    const raw=postLocal('/v1/audio/speech',fields[3]);play=[];
                    for(let off=0;off<raw.length;off+=1024)play.push(raw.subarray(off,off+1024));
                }else play=[Uint8Array.of(0x34),Uint8Array.of(0x12,0x78,0x56)];
            }
            d.setInt32(20,status,true);
        }else if(op===461){const v=utf8.encode(JSON.stringify(terminal));b.set(v);return v.length;}
        else if(op===22){assert.ok(active);const v=play.shift()??new Uint8Array();d.setUint32(0,v.length,true);b.set(v,4);}
        else if(op===23){assert.ok(active);active=false;}
        else if(op===15){assert.equal(d.getUint32(0,true),24000);writes+=(n-4)/2;}
        else if(op===79){drains++;if(scenario==='drain-failed')return -4;}
        return 0;
    }
    guest=await WebAssembly.instantiate(wasm,{stackchan:{call(op,p,n){const rc=host(op,p,n);trace.push(word(op,n,rc),Buffer.from(new Uint8Array(guest.exports.memory.buffer,p,n)));return rc;}}});
    const event=e=>{
        const position=trace.length; trace.push(null);
        const status=guest.exports.stackchan_event(e);
        trace[position]=status===0?word(0xffffffff,e):word(0xfffffffe,e,status);
        return status;
    };
    failure=event(3)<0;
    for(let i=0;i<200&&!failure&&leased;i++){
        if(scenario==='dispose' && speech){event(2);break;}
        failure=event(4)<0;
    }
    assert.ok(!leased&&!active);assert.equal(opens,closes);
    if(['two','model-override','wire'].includes(scenario)){
        assert.ok(!failure);assert.deepEqual([requests,speech,writes,drains],[2,2,scenario==='wire'?48000:4,2]);
    }else if(scenario==='dispose'){assert.equal(requests,1);assert.equal(drains,0);}
    else{assert.ok(failure);assert.ok(requests<=1);if(['missing-token','acquire-failed'].includes(scenario))assert.equal(requests,0);}
    if(process.argv[3]){
        const r=spawnSync(process.argv[3],[process.argv[2]],{input:Buffer.concat(trace),encoding:'utf8'});
        assert.equal(r.status,0,r.stderr);
    }
}
