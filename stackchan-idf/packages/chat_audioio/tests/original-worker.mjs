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
model.configure({instructions,voiceID:'marin',functions})
assert.deepEqual(guest.session,JSON.parse(JSON.stringify(model.session)))
assert.equal(guest.type,'session.update')
assert.match(guest.event_id,/^event_[1-9A-HJ-NP-Za-km-z]{15}$/)
console.log('Original configured worker agrees on complete realtime session, instructions and both tool descriptions')
