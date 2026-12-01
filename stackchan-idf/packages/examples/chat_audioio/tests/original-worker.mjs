import assert from 'node:assert/strict'
import {readFileSync} from 'node:fs'
import {runInNewContext} from 'node:vm'
const [modelPath, modPath, actualPath] = process.argv.slice(2)
const modelSource = readFileSync(modelPath,'utf8').replace(/^import .*;?$/gm,'').replace('export default class OpenAIRealTimeModel', 'class OpenAIRealTimeModel')
const guest = JSON.parse(readFileSync(actualPath,'utf8'))
const original = readFileSync(modPath,'utf8')
const instructions = original.match(/const INSTRUCTION_B = `([\s\S]*?)`/)[1]
const modSource=original.replace(/^import .*$/gm,'').replace(/export function/g,'function')
const timers={repeat() {},set() {}}
let onToggle
let functions
const settings={chat:{type:'openAIRealtime'}}
const context = {config:settings, Timer:timers, trace(){}, normalizeChatConfig:c=>({...c.chat}), hasValidChatType:()=>true,
    EmotionNames:['NEUTRAL','ANGRY','SAD','HAPPY','SLEEPY','DOUBTFUL','COLD','HOT'],
    ToolSet:{create(items){functions=items.map(x=>x.definition);return {}}},
    ChatConversation:{create(){return {}}}, ConversationPipeline:{create(){throw new Error('schema captured')}},
    robot:{ui:{drawer:{addDrawerButton(button){if(button.key==='toggleChat')onToggle=button.callback},setDrawerButtonState(){}}},audio:{microphone:{}}}}
runInNewContext(modSource+';onContextCreated(robot)',context)
assert.throws(()=>onToggle(),/schema captured/)
const model = runInNewContext(modelSource+';new OpenAIRealTimeModel({inputSampleRate:8000})',{
    Object:{freeze:x=>x},ChatWebSocketWorker:class {},ArrayBuffer:{fromString:s=>new TextEncoder().encode(s).buffer},config:{}, Uint8Array,
})
const pristineFunctions=JSON.parse(JSON.stringify(functions))
model.configure({instructions,voiceID:'marin',functions})
assert.deepEqual(guest.session,JSON.parse(JSON.stringify(model.session)))
assert.equal(guest.type,'session.update')
assert.match(guest.event_id,/^event_[1-9A-HJ-NP-Za-km-z]{15}$/)
console.log('Original configured worker agrees on complete realtime session, instructions and both tool descriptions')
if(process.argv[5]){
    const source=readFileSync(process.argv[5],'utf8').replace(/^import .*;?$/gm,'').replace('export default class DeepgramVoiceAgentModel','class DeepgramVoiceAgentModel')
    const model=runInNewContext(source+';new DeepgramVoiceAgentModel({inputSampleRate:8000})',{ChatWebSocketWorker:class {},config:{}})
    model.configure({instructions,voiceID:'marin',functions:pristineFunctions})
    assert.deepEqual(JSON.parse(readFileSync(actualPath+'.deepgram','utf8')),JSON.parse(JSON.stringify(model.setup)))
    console.log('Original Deepgram setup agrees on both formats, model, prompt and function declarations')
}
if (process.argv[6]) {
    const source = readFileSync(process.argv[6], 'utf8').replace(/^import .*;?$/gm, '').replace('export default class GoogleGeminiLiveModel', 'class GoogleGeminiLiveModel')
    const model = runInNewContext(source + ';new GoogleGeminiLiveModel({inputSampleRate:24000})', {
        ChatWebSocketWorker: class {}, Object: {freeze:x=>x}, Uint8Array,
        ArrayBuffer: {fromString:s=>new TextEncoder().encode(s).buffer}, config: {}
    })
    model.configure({instructions,voiceID:'marin',functions:pristineFunctions})
    assert.deepEqual(JSON.parse(readFileSync(actualPath+'.gemini','utf8')), JSON.parse(JSON.stringify({setup:model.setup})))
    console.log('Original Gemini Live setup agrees on model, voice, prompt, transcriptions and function declarations')
}
if (process.argv[7]) {
    const source=readFileSync(process.argv[7],'utf8').replace(/^import .*;?$/gm,'').replace('export default class HumeAIEVIModel','class HumeAIEVIModel')
    const model=runInNewContext(source+';new HumeAIEVIModel({inputSampleRate:8000})',{
        ChatWebSocketWorker: class {}, Object:{freeze:x=>x}, Uint8Array,
        ArrayBuffer:{fromString:s=>new TextEncoder().encode(s).buffer}, config:{}
    })
    model.configure({instructions,voiceID:'marin',functions:JSON.parse(JSON.stringify(pristineFunctions))})
    assert.deepEqual(JSON.parse(readFileSync(actualPath+'.hume','utf8')),JSON.parse(JSON.stringify(model.session)))
    assert.deepEqual(JSON.parse(readFileSync(actualPath+'.hume-create','utf8')),JSON.parse(JSON.stringify(model.body)))
    console.log('Original Hume session agrees on linear PCM format, instructions and serialized tool definitions')
}

if(process.argv[8]){
    const source=readFileSync(process.argv[8],'utf8').replace(/^import .*;?$/gm,'').replace('export default class ElevenLabsAgentModel','class ElevenLabsAgentModel')
    const model=runInNewContext(source+';new ElevenLabsAgentModel({inputSampleRate:16000})',{
        ChatWebSocketWorker:class {},Object:{freeze:x=>x},Uint8Array,ArrayBuffer:{fromString:s=>new TextEncoder().encode(s).buffer},config:{}
    })
    model.configure({instructions,voiceID:'marin',functions:JSON.parse(JSON.stringify(pristineFunctions))})
    const actual=JSON.parse(readFileSync(actualPath+'.eleven-create','utf8'))
    const expected=JSON.parse(JSON.stringify(model.body))
    const tools=actual.conversation_config.agent.prompt.tools
    assert.equal(new Set(tools.map(t=>t.id)).size,tools.length)
    for(let i=0;i<tools.length;i++){
        assert.match(tools[i].id,/^tool[1-9A-HJ-NP-Za-km-z]{17}$/)
        expected.conversation_config.agent.prompt.tools[i].id=tools[i].id
    }
    assert.deepEqual(actual,expected)
    console.log('Original ElevenLabs agent creation agrees on schema, audio formats, prompt, voice and tools')
}
