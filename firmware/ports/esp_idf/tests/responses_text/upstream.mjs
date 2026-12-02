import assert from 'node:assert/strict'
import {mkdtempSync,writeFileSync,rmSync} from 'node:fs'
import {tmpdir} from 'node:os'
import {join} from 'node:path'
import {pathToFileURL} from 'node:url'
import {execFileSync} from 'node:child_process'

export async function trace(repo,cases,observed) {
  const tmp=mkdtempSync(join(tmpdir(),'stackchan-responses-oracle-'))
  try {
    const sources=[
      ['core.ts','firmware/host/modules/ai/ai-core.ts'],
      ['image.ts','firmware/host/modules/ai/ai-image.ts'],
      ['wire.ts','firmware/host/modules/ai/ai-wire.ts'],
      ['responses.ts','firmware/host/modules/ai/ai-responses.ts'],
      ['turn.mjs','firmware/mods/examples/provider-dialogues/example-text-turn.js'],
    ]
    for(const [name,path] of sources){
      const src=execFileSync('git',['-c','safe.directory='+repo,'-C',repo,'show','c8fc50f1:'+path],{encoding:'utf8'})
      writeFileSync(join(tmp,name),src.replaceAll("'stackchan-ai-core'","'./core.ts'").replaceAll("'stackchan-ai-wire'","'./wire.ts'").replaceAll("'stackchan-ai-image'","'./image.ts'").replaceAll("'stackchan/ai'","'./core.ts'"))
    }
    writeFileSync(join(tmp,'package.json'),'{"type":"module"}')
    const originalMod=execFileSync('git',['-c','safe.directory='+repo,'-C',repo,'show','c8fc50f1:firmware/mods/examples/ai_stackchan_api/mod.js'],{encoding:'utf8'})
    writeFileSync(join(tmp,'api.mjs'),originalMod.replace(/from '[^']+'/g,"from './context.mjs'"))
    writeFileSync(join(tmp,'context.mjs'),`
      export class Emoticon{}; export const Emotion={},HttpServerService=class{},runTextTurn=()=>{};
      export const OpenAIResponsesLLM={create:options=>options},ToolSet={create:()=>[]},VoiceScope={create:()=>({})}
      export let configuration
      export const stop=new Error('configuration observed')
      export const Agent={create:options=>{configuration={model:options.llm.model,instructions:options.instructions};throw stop}}
    `)
    const api=await import(pathToFileURL(join(tmp,'api.mjs')).href)
    const context=await import(pathToFileURL(join(tmp,'context.mjs')).href)
    assert.throws(()=>api.default.onContextCreated({}, {config:{ai:{token:'fixture'}}}),error=>error===context.stop)
    writeFileSync(new URL('./original-model.json',import.meta.url),JSON.stringify(context.configuration,null,2)+'\n')
    const load=name=>import(pathToFileURL(join(tmp,name)).href)
    const {createResponsesLLM}=await load('responses.ts'),{createAgent,createToolSet}=await load('core.ts'),{runTextTurn}=await load('turn.mjs')
    ArrayBuffer.fromString=s=>new TextEncoder().encode(s).buffer
    String.fromArrayBuffer=b=>new TextDecoder().decode(b)
    let c,request
    const send=async(body,consume,scope,complete)=>{
      request=JSON.parse(Buffer.concat([...body.read()].map(x=>Buffer.from(x))))
      if(c.status!==200)throw Error('HTTP '+c.status)
      const payload=Buffer.from(c.stream)
      for(let i=0;i<payload.length;i+=c.stride){
        await consume(payload.subarray(i,i+c.stride))
        if(complete())break
      }
    }
    const agent=createAgent({llm:createResponsesLLM({model:'oracle-model',provider:'https://api.openai.com/v1/responses#oracle-model',send}),instructions:'oracle instructions',tools:createToolSet(),maxToolRounds:0})
    const state={id:'text-session',nextTurn:0,history:[]},scope={signal:{aborted:false}},results=[]
    for(c of cases){
      request=null;let ok=true,answer=''
      try{answer=await runTextTurn(agent,state,c.input,scope)}catch{ok=false}
      results.push(observed(c.name,ok,answer,request))
    }
    assert.ok(results.some(r=>r.ok));return results
  }finally{rmSync(tmp,{recursive:true,force:true})}
}
