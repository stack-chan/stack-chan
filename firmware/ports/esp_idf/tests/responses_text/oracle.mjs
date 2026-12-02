import assert from 'node:assert/strict'
import { createHash } from 'node:crypto'
import { readFileSync, writeFileSync } from 'node:fs'
import { spawnSync } from 'node:child_process'

const msg=(id,text,phase)=>({type:'message',id,role:'assistant',...(phase?{phase}:{}),content:[{type:'output_text',text}]})
const done=(output,status='completed')=>({type:'response.'+status,response:{id:'response',status,output}})
const event=o=>'data: '+JSON.stringify(o)+'\r\n\r\n'
const reply=event(done([msg('last','はい。')]))
const cases=[]
function add(name,input,stream=reply,status=200,stride=7){cases.push({name,input,stream,status,stride})}
const final=msg('final','こんにちは😃','final_answer')
final.content.push({type:'refusal',refusal:'。'},{type:'output_text',text:'次です。'})
add('fragmented-commentary-refusal','はじめ',
  ': heartbeat\r\n\r\ndata: [DONE]\r\n\r\n'
  +event({type:'response.output_item.added',item:{id:'c',type:'message',phase:'commentary'}})
  +event({type:'response.output_text.delta',item_id:'c',delta:'内部'})
  +event({type:'response.output_item.done',item:{id:'c'}})
  +'data: {"type":"response.completed",\r\ndata: "response":'+JSON.stringify(done([
      {type:'reasoning',id:'r',summary:[{text:'途中'}]},msg('c','途中','commentary'),final]).response)+'}\r\n\r\n',200,1)
add('http-error','HTTP異常','',503)
add('stream-failed','途中失敗',event({type:'response.failed',response:{error:{code:'fixture'}}}))
add('truncated','途中切断','data: {"type":"response.completed"')
add('incomplete','未完',event(done([{type:'reasoning',id:'skip'},msg('inc','未完')],'incomplete')))
add('invalid-output','出力不正',event(done([msg('valid-before','保存しない'),{type:'message',id:'invalid',role:'assistant',content:[{type:'other'}]}])))
add('zero-tool-rounds','ツール呼出',event(done([{type:'function_call',id:'tool',name:'unused',call_id:'call-id',arguments:'{}'}])))
add('recovery','復帰')
for(let i=0;i<11;++i)add('keep-eight-'+i,'番号'+i)
for(let i=0;i<6;++i)add('unicode-json-budget-'+i,'漢'.repeat(2200)+'😃'.repeat(800)+i)
add('oversize-single-turn','大きい出力',event(done([msg('long','あ'.repeat(6000)+'x'.repeat(10500))])),200,1)
add('after-oversize','記憶確認')
add('invalid-long-input','😃'.repeat(2049))
add('after-invalid','もう一度')
add('long-sse-event','イベント上限','data: '+ ' '.repeat(32768)+'\n\n',200,17)
add('malformed-delta','不正デルタ',event({type:'response.output_text.delta',delta:false}))
add('phase-limit','多数の途中項目',Array.from({length:65},(_,i)=>event({type:'response.output_item.added',item:{id:'phase-'+i,type:'message',phase:'commentary'}})).join('')+reply)
add('released-phase','完了後の空き',Array.from({length:80},(_,i)=>event({type:'response.output_item.added',item:{id:'phase-'+i,type:'message',phase:'commentary'}})+event({type:'response.output_item.done',item:{id:'phase-'+i}})).join('')+reply)
add('recover-again','最終')
function sorted(v){return Array.isArray(v)?v.map(sorted):v&&typeof v==='object'?Object.fromEntries(Object.keys(v).sort().map(k=>[k,sorted(v[k])])):v}
function digest(value){return createHash('sha256').update(JSON.stringify(sorted(value))).digest('hex')}
function observed(name,ok,answer,request){
  if(request){assert.equal(request.store,false);assert.equal(request.stream,true);assert.equal('previous_response_id' in request,false)}
  return {name,ok,answerHash:digest(answer),requestHash:digest(request),items:request?.input.length??0}
}
const golden=new URL('./original.json',import.meta.url)
if(process.argv[2]==='--original'){
  const {trace}=await import('./upstream.mjs')
  const results=await trace(process.argv[3],cases,observed)
  writeFileSync(golden,JSON.stringify(results,null,2)+'\n')
} else {
  const [runner,pkg]=process.argv.slice(2)
  const encoded=[]
  for(const c of cases){
    const a=Buffer.from(c.input),s=Buffer.from(c.stream),header=Buffer.alloc(16)
    ;[a.length,s.length,c.status,c.stride].forEach((v,i)=>header.writeUInt32LE(v,i*4))
    encoded.push(header,a,s)
  }
  const child=spawnSync(runner,[pkg],{input:Buffer.concat(encoded),maxBuffer:8*1024*1024})
  assert.equal(child.status,0,String(child.stderr))
  const gold=JSON.parse(readFileSync(golden));const data=child.stdout;let pos=0
  for(const [i,c] of cases.entries()){
    const ok=data.readInt32LE(pos)===0, a=data.readUInt32LE(pos+4), r=data.readUInt32LE(pos+8);pos+=12
    const answer=data.toString('utf8',pos,pos+a);pos+=a
    const request=r?JSON.parse(data.toString('utf8',pos,pos+r)):null;pos+=r
    assert.deepEqual(observed(c.name,ok,answer,request),gold[i],c.name)
  }
  assert.equal(pos,data.length)
  console.log('Matched original agent/Responses/turn oracle in wasm3 for '+cases.length+' turns.')
}
