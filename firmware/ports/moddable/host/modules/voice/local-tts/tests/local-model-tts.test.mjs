import assert from 'node:assert/strict'
import { spawnSync } from 'node:child_process'
import { copyFileSync, mkdirSync, mkdtempSync, realpathSync, rmSync, writeFileSync } from 'node:fs'
import { createRequire } from 'node:module'
import { tmpdir } from 'node:os'
import path from 'node:path'
import { test } from 'node:test'
import { fileURLToPath } from 'node:url'

test('local model uses streaming TTS PCM, releases and cancels', (t) => {
  const work = mkdtempSync(path.join(tmpdir(), 'sc-local-tts-js-'))
  const parent = realpathSync(tmpdir())
  const owned = realpathSync(work)
  assert.equal(path.dirname(owned), parent)
  assert.ok(path.basename(owned).startsWith('sc-local-tts-js-'))
  t.after(() => rmSync(owned, { recursive: true, force: true }))
  const voice = fileURLToPath(new URL('../../', import.meta.url))
  const typings = fileURLToPath(new URL('../../../../../typings/', import.meta.url))
  const built = path.join(work, 'built')
  writeFileSync(
    path.join(work, 'timer.d.ts'),
    "declare module 'timer' { const Timer: {set(cb:()=>void,ms:number):number;clear(id:number):void};export default Timer }",
  )
  writeFileSync(
    path.join(work, 'tsconfig.json'),
    JSON.stringify({
      compilerOptions: {
        strict: true,
        target: 'es2022',
        module: 'commonjs',
        lib: ['es2023'],
        rootDir: voice,
        outDir: built,
        paths: { 'stackchan/voice/*': [path.join(voice, '*')] },
        skipLibCheck: true,
        esModuleInterop: true,
      },
      files: [
        path.join(voice, 'local-tts/local-model-tts.ts'),
        path.join(typings, 'local-tts-native.d.ts'),
        path.join(work, 'timer.d.ts'),
      ],
    }),
  )
  const require = createRequire(import.meta.url)
  const compiler =
    process.env.TSC_JS || path.join(path.dirname(require.resolve('typescript/package.json')), 'bin', 'tsc')
  const compiled = spawnSync(process.execPath, [compiler, '-p', path.join(work, 'tsconfig.json')], { encoding: 'utf8' })
  assert.equal(compiled.status, 0, compiled.stderr + compiled.stdout)
  const modules = path.join(built, 'node_modules')
  for (const name of ['stackchan/voice', 'timer', 'local-tts-native'])
    mkdirSync(path.join(modules, name), { recursive: true })
  for (const name of ['scope', 'media', 'synthesis', 'contracts'])
    copyFileSync(path.join(built, `${name}.js`), path.join(modules, 'stackchan/voice', `${name}.js`))
  writeFileSync(path.join(modules, 'timer/index.js'), 'module.exports = {set:setTimeout,clear:clearTimeout}')
  writeFileSync(
    path.join(modules, 'local-tts-native/index.js'),
    `
class Native {
  constructor(){ this.index=0; this.closed=false; ++Native.opens }
  start(text,preset,voice,speedPercent){ Native.requests.push({text,preset,voice,speedPercent}); if (Native.busy || Native.owner) return 6; Native.owner=this; return 0 }
  read(buffer){
    if (this.closed) throw Error('closed native read')
    if (Native.pendingOnly || this.index++ === 0) return 0
    if (this.index > 3) return -1
    new Int16Array(buffer).set([1,-2,3])
    return 3
  }
  close(){ if (!this.closed) { this.closed=true; if (Native.owner===this) Native.owner=null; ++Native.closes } }
}
Native.opens=0; Native.closes=0; Native.requests=[]; Native.busy=false; Native.pendingOnly=false; Native.owner=null
module.exports=Native
`,
  )
  writeFileSync(
    path.join(built, 'test.cjs'),
    `
const assert = require('node:assert/strict')
const {createLocalModelTTS} = require('./local-tts/local-model-tts')
const {createVoiceScope} = require('stackchan/voice/scope')
const {readSource} = require('stackchan/voice/media')
const Native = require('local-tts-native')
const format = {encoding:'pcm_s16le',sampleRate:24000,channels:1}
async function exercise(){
  for (const [preset,voice] of [['kome-min',0],['kome',0],['mame',1]]) {
    const tts=createLocalModelTTS(preset,voice,120)
    const scope=createVoiceScope()
    const synthesis=await tts.open({signal:scope.signal,format})
    await assert.rejects(tts.open({signal:scope.signal,format}),{code:'device_busy'})
    let bytes=0
    const reader=readSource(synthesis.output,b=>{bytes+=b.length})
    await synthesis.write('こんにちは。')
    await synthesis.endInput()
    await synthesis.close()
    reader.close()
    assert.equal(bytes,12)
    assert.equal(Native.requests.at(-1).speedPercent,120)
    const next=await tts.open({signal:scope.signal,format})
    await next.close()
    scope.dispose()
  }
  const tts=createLocalModelTTS('kome-min')
  const scope=createVoiceScope()
  Native.pendingOnly=true
  const synth=await tts.open({signal:scope.signal,format})
  const reader=readSource(synth.output,()=>{})
  await synth.write('cancel')
  const finishing=synth.endInput()
  await new Promise(r=>setTimeout(r,15))
  scope.abort()
  await assert.rejects(finishing)
  await synth.close().catch(()=>{})
  reader.close()
  assert.equal(Native.opens,Native.closes)
  Native.pendingOnly=false
  const aScope=createVoiceScope(), bScope=createVoiceScope()
  const a=await createLocalModelTTS('kome-min').open({signal:aScope.signal,format})
  const b=await createLocalModelTTS('mame',1).open({signal:bScope.signal,format})
  Native.pendingOnly=true
  const aReader=readSource(a.output,()=>{})
  await a.write('first')
  const aDone=a.endInput()
  await new Promise(r=>setTimeout(r,15))
  await b.write('second')
  await assert.rejects(b.endInput(),{code:'device_busy'})
  await b.close().catch(()=>{})
  assert.ok(Native.owner)
  aScope.abort()
  await assert.rejects(aDone)
  await a.close().catch(()=>{})
  aReader.close()
  assert.equal(Native.owner,null)
  Native.pendingOnly=false
  Native.busy=true
  const s2=createVoiceScope()
  const busy=await tts.open({signal:s2.signal,format})
  await busy.write('busy')
  await assert.rejects(busy.endInput(),{code:'device_busy'})
  await busy.close().catch(()=>{})
  assert.equal(Native.opens,Native.closes)
}
exercise().catch(e=>{console.error(e);process.exitCode=1})
`,
  )
  const result = spawnSync(process.execPath, [path.join(built, 'test.cjs')], { encoding: 'utf8', timeout: 10000 })
  assert.equal(result.status, 0, result.stderr + result.stdout)
})
