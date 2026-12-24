// Node 24. Use a pinned Git tree so this test does not require a second SDK checkout.
import { execFileSync } from 'node:child_process'
import { stripTypeScriptTypes } from 'node:module'
import assert from 'node:assert/strict'

const ref = process.argv[3] ?? '3906ecfa92402bc8074c9f9914d45b6b62556a89'
const url = source => 'data:text/javascript;base64,' + Buffer.from(source).toString('base64')
function read(path) {
  return stripTypeScriptTypes(execFileSync('git', ['show', ref + ':firmware/host/modules/' + path + '.ts'], { encoding: 'utf8' }))
}
const scope = url(read('voice/scope'))
const { createVoiceScope } = await import(scope)
const { createConversationPipeline } = await import(url(read('voice/pipeline')
  .replace("'domain-values'", JSON.stringify(url(read('util/domain-values'))))
  .replace("'stackchan/voice/scope'", JSON.stringify(scope))
  .replace("'timer'", JSON.stringify(url('export default {set:setTimeout,clear:clearTimeout}')))))

const native = execFileSync(process.argv[2], { encoding: 'utf8' }).trim().split(/\r?\n/)
const expected = []
for (let scenario = 0; scenario < 4; ++scenario) {
  let trace = ''
  const port = { runtime: { acquire() {
    trace += 'A'
    return {
      setInputEnabled(enabled) { trace += enabled ? 'I' : 'i' },
      close() { trace += 'R' },
    }
  } } }
  const parent = createVoiceScope()
  const pipeline = createConversationPipeline({
    microphone: port, speaker: port, microphoneMuted: true,
    conversation: { open({ onEvent }) {
      trace += 'O'
      onEvent({ type: 'turn.started' })
      return {
        setInputEnabled(enabled) { trace += enabled ? 'P' : 'p' },
        close() {
          trace += 'C'
          if (scenario === 2) throw new Error('close failed')
        },
      }
    } },
    onEvent(event) {
      if (event.type !== 'turn.started') return
      trace += 'E'
      if (scenario === 1) void pipeline.close()
    },
  })
  if (scenario === 1) await assert.rejects(pipeline.start(parent))
  else await pipeline.start(parent)
  await assert.rejects(pipeline.start())
  if (!scenario) await pipeline.setMicrophoneMuted(false)
  if (scenario === 3) parent.abort()
  if (scenario === 2) await assert.rejects(pipeline.close())
  else await pipeline.close()
  expected.push(trace)
}
assert.deepEqual(native, expected)
console.log('Matched Moddable', ref, expected)
