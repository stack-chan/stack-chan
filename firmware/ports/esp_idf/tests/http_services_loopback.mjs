import {spawnSync} from 'node:child_process';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import http from 'node:http';
import {once} from 'node:events';

const encoder = new TextEncoder(), decoder = new TextDecoder();
// The fixture preserves source offsets just as the native JSON selector does.
function selectJson(source, mode, key) {
    try {JSON.parse(source);} catch {return;}
    let pos=0;
    const tokens=/"(?:[^"\\]|\\.)*"|-?[0-9]+(?:\.[0-9]+)?(?:[eE][+-]?[0-9]+)?|true|false|null|[{}\[\],:]/gy;
    function token() {
        while (/\s/.test(source[pos]??'')) ++pos;
        tokens.lastIndex=pos;
        const match=tokens.exec(source);
        pos=tokens.lastIndex;
        return match[0];
    }
    function value() {
        const first=token(), start=pos-first.length, children=new Map;
        if(first==='{' || first==='[') {
            let i=0;
            while(true) {
                const before=pos, t=token();
                if(t==='}' || t===']')break;
                if(t===',')continue;
                let name=i++;
                if(first==='{'){name=JSON.parse(t);token();}else pos=before;
                children.set(name,value());
            }
        }
        return {start,end:pos,children};
    }
    const root=value();
    return mode ? root.children.get(key) : root;
}
async function launch(file, options={}) {
    let memory, pending, answer, live=false, next=0, max=0, provider, providerOffset;
    const spoken=[], emotions=[], effects=[], outgoing=[];
    const prefs = new Map(Object.entries(options.prefs??{}));
    let drawer=false, toggle=false, balloon="";
    const instance = new WebAssembly.Instance(new WebAssembly.Module(fs.readFileSync(file).subarray(20)), {
        stackchan:{call(op,ptr,size) {
            const v=new DataView(memory.buffer,ptr,size);
            const bytes=new Uint8Array(memory.buffer,ptr,size);
            const get=i=>v.getUint32(i,true), set=(i,n)=>v.setUint32(i,n,true);
            const text=(start,len)=>decoder.decode(bytes.slice(start,start+len));
            const cstring=(start,len)=>text(start,len).split('\0')[0];
            switch(op) {
            case 461: {
                const read=spawnSync(process.argv[4],['--transform','461'],{input:provider});
                assert.equal(read.status,0);const n=read.stdout.readInt32LE(0);
                if(n>0)bytes.set(read.stdout.subarray(4));return n;
            }
            case 460: case 462: {
                const result=spawnSync(process.argv[4],['--transform',String(op)],{input:bytes,maxBuffer:512*1024});
                assert.equal(result.status,0,String(result.stderr));bytes.set(result.stdout);return 0;
            }
            case 220: if(options.openError) return -3;assert.equal(live,false);live=true;assert.equal(get(0),8080);max=get(4);set(8,123);return 0;
            case 221:
                assert.equal(get(0),123);bytes.fill(0); if(!pending) return 0;
                set(4,pending.id);set(8,pending.method);set(12,pending.body.length);
                bytes.set(encoder.encode(pending.uri),16);bytes.set(encoder.encode(pending.auth),272);bytes.set(pending.body,528);
                return 0;
            case 222: assert.equal(get(0),123);assert.equal(get(4),pending.id);
                answer={status:get(8),type:get(12) ? 'application/json':'text/plain',body:text(20,get(16))};return 0;
            case 223: assert.equal(get(0),123);assert.ok(live);live=false;return 0;
            case 225: {
                const source=text(80,size-80);
                const found=selectJson(source,get(0),get(0)===1?cstring(16,64):get(4));
                set(8,found?encoder.encode(source.slice(0,found.start)).length:0);
                set(12,found?encoder.encode(source.slice(found.start,found.end)).length:0);
                return 0;
            }
            case 224: bytes.fill(0);bytes.set(encoder.encode('127.0.0.1'));return 0;
            case 8: set(0,1);return 0;
            case 431: if(options.drawerError)return -5;drawer=true;return 0;
            case 432: toggle=!!get(32);return 0;
            case 29: assert.ok(drawer);drawer=false;return 0;
            case 256: balloon=text(0,size);return 0;
            case 257: balloon='';return 0;
            case 32: return options.timerError && get(0) ? -5 : 0; case 28: return 0;
            case 4: emotions.push(get(0));return 0;
            case 415: effects.push(cstring(8,40));return 0;
            case 3: effects.push(text(0,size));return 0;
            case 103: spoken.push(text(4,size-4));return 0;
            case 11: case 16: case 104: case 102: return 0;
            case 120: bytes.fill(0);return 0;
            case 90: {
                const val=prefs.get(cstring(0,16)+'.'+cstring(16,16));
                const raw=encoder.encode(val??'');
                set(32,val===undefined?0:3); set(36,raw.length); bytes.set(raw,44);return 0;
            }
            case 21: {
                const url=text(24,get(4));
                assert.equal(url,'https://api.openai.com/v1/responses');
                assert.equal(text(24+get(4)+get(8),get(12)),'Bearer fixture-key');
                outgoing.push(JSON.parse(text(24+get(4)+get(8)+get(12),get(16))));
                const response={id:"response-"+outgoing.length,status:"completed",output:[{type:'reasoning',id:'r'},{type:'message',id:'m',role:'assistant',content:[{type:'output_text',text:'こんにちは🌟'}]}]};
                provider=encoder.encode('data: '+JSON.stringify({type:'response.completed',response})+'\r\n\r\n');
                providerOffset=0;set(20,200);return 0;
            }
            case 22: {const value=provider.slice(providerOffset,providerOffset+11);providerOffset+=value.length;set(0,value.length);bytes.set(value,4);return 0;}
            case 23: provider=undefined;return 0;
            default: throw Error('unexpected ABI op '+op);
            }
        }}
    });
    memory=instance.exports.memory;
    const event=n=>assert.equal(instance.exports.stackchan_event(n),0);
    const startup=instance.exports.stackchan_event(3);
    if(options.drawerError || options.timerError) {
        assert.equal(startup,-5);assert.equal(live,false);assert.equal(drawer,false);return;
    }
    assert.equal(startup,0);
    const socket=http.createServer(async(req,res)=>{
        const pieces=[];for await(const part of req) pieces.push(part);
        const body=Buffer.concat(pieces);
        if(body.length>max) {res.writeHead(413);res.end();return;}
        const method=['GET','POST','PUT','PATCH','DELETE'].indexOf(req.method);
        pending={id:++next,method,uri:req.url,auth:req.headers.authorization??'',body};answer=undefined;
        event(4);assert.ok(answer);pending=undefined;
        res.writeHead(answer.status,{'content-type':answer.type});res.end(answer.body);
    });
    socket.listen(0,'127.0.0.1');await once(socket,'listening');
    const base='http://127.0.0.1:'+socket.address().port;
    return {request:(path,opts)=>fetch(base+path,opts),prefs,spoken,emotions,effects,outgoing,
        drawerAction(){event(0x10001);return {drawer,toggle,balloon};},
        async close(){event(2);assert.equal(live,false);assert.equal(drawer,false);socket.closeAllConnections();await new Promise(r=>socket.close(r));}};
}

await launch(process.argv[2],{drawerError:true});
await launch(process.argv[2],{timerError:true});
const missingToken=await launch(process.argv[2]);
try {assert.equal((await missingToken.request('/mcp',{method:'POST',headers:{Authorization:'Bearer other'},body:'{}'})).status,401);}
finally {await missingToken.close();}
const failedListen=await launch(process.argv[2],{openError:true});
try {assert.match(failedListen.drawerAction().balloon,/failed to start/);}
finally {await failedListen.close();}
const mcp=await launch(process.argv[2],{prefs:{'mcp.token':'s3cret'}});
try {
    const rpc=(body,auth)=>mcp.request('/mcp',{method:'POST',headers:auth ? {Authorization:auth}:{},body:typeof body==='string'?body:JSON.stringify(body)});
    assert.deepEqual(await (await mcp.request('/health?q=1')).json(),{status:'ok'});
    assert.equal((await rpc({},'Bearer wrong')).status,401);
    const opened=mcp.drawerAction();assert.ok(opened.toggle);assert.match(opened.balloon,/127.0.0.1:8080/);assert.equal(mcp.drawerAction().toggle,false);
    assert.equal((await rpc({})).status,401);
    assert.equal((await rpc({},'Bearer wrong')).status,401);
    const send=async method=>(await rpc({jsonrpc:'2.0',id:'call',method},'bEaReR  s3cret')).json();
    assert.equal((await send('initialize')).result.protocolVersion,'2024-11-05');
    assert.deepEqual((await send('tools/list')).result.tools.map(t=>t.name),['set_emotion','say_message']);
    assert.equal((await send('missing')).error.code,-32601);
    assert.equal((await(await rpc('{','Bearer s3cret')).json()).error.code,-32700);
    const use=async(name,args)=>(await rpc({jsonrpc:'2.0',id:7,method:'tools/call',params:{name,arguments:args}},'Bearer s3cret')).json();
    assert.equal((await use('set_emotion',{emotion:'hApPy'})).result.content[0].text,'Robot emotion changed to: HAPPY');
    assert.deepEqual(mcp.emotions,[3]);
    const escaped='{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"say_message","arguments":{"message":"A\\n日\\ud83d\\ude42"}}}';
    assert.ok((await(await rpc(escaped,'Bearer s3cret')).json()).result.content[0].text.includes('日🙂'));
    assert.equal(mcp.spoken.at(-1),'A\n日🙂');
    assert.equal((await mcp.request('/mcp')).status,404);
    const both=await Promise.all([use('set_emotion',{emotion:'SAD'}),use('say_message',{message:'並行リクエスト'})]);
    assert.match(both[0].result.content[0].text,/SAD/);assert.match(both[1].result.content[0].text,/並行/);
    assert.equal((await use('missing',{})).id,null);
} finally {await mcp.close();}

const ai=await launch(process.argv[3]);
try {
    const post=(p,form)=>ai.request(p,{method:'POST',body:new URLSearchParams(form)});
    assert.equal(await (await ai.request('/')).text(),'Hello! Stach-chan web server.');
    for(const p of ['/apikey','/apikey_set','/role_get','/setting']) assert.equal((await ai.request(p)).status,501);
    for(const p of ['/role_set','/setting']) assert.equal((await post(p,{})).status,501);
    assert.equal(await(await post('/speech',{say:'こんにちは ＆+'})).text(),'OK');
    assert.equal(ai.spoken.at(-1),'こんにちは ＆+');
    assert.equal(await(await post('/face',{expression:1})).text(),'OK');
    assert.equal(ai.emotions.at(-1),3);assert.equal(ai.effects.at(-1),'heart');
    assert.equal(await(await post('/chat',{text:'hello'})).text(),'問題が発生しました');
    ai.prefs.set('ai.token','fixture-key');
    for(const text of ['一言目','二言目']) assert.equal(await(await post('/chat',{text})).text(),'こんにちは🌟');
    const defaults=JSON.parse(fs.readFileSync(new URL("./responses_text/original-model.json",import.meta.url)));
    assert.equal(ai.outgoing[1].model,defaults.model);assert.equal(ai.outgoing[1].instructions,defaults.instructions);
    assert.equal(ai.outgoing[1].store,false);assert.equal(ai.outgoing[1].stream,true);
    assert.equal('previous_response_id' in ai.outgoing[1],false);
    assert.deepEqual(ai.outgoing[1].input.filter(x=>x.role==='user').map(x=>x.content[0].text),['hello','一言目','二言目']);
    assert.deepEqual(ai.outgoing[1].input.find(x=>x.type==='reasoning'),{type:'reasoning',id:'r'});
    assert.equal((await ai.request('/speech',{method:'POST',body:'x'.repeat(16385)})).status,413);
    assert.equal((await ai.request('/unknown')).status,404);
} finally {await ai.close();}
console.log('PASS loopback HTTP, MCP auth and JSON-RPC, AI forms, speech and two chat turns');
