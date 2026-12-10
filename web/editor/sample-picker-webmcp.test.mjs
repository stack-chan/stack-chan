import assert from 'node:assert/strict'
import test from 'node:test'
import { registerSamplePicker } from './sample-picker-webmcp.mjs'

test('only opens the picker for empty arguments during the editor session', async () => {
  const controller = new AbortController()
  let opened = 0
  let registered
  const document = { modelContext: { registerTool(tool, options) { registered = { tool, options } } } }
  await registerSamplePicker(() => opened++, controller.signal, { document })
  const { tool, options } = registered
  for (const input of [null, [], 'sample', { sample: 'blink' }]) {
    await assert.rejects(tool.execute(input))
  }
  assert.equal(opened, 0)
  await tool.execute({})
  assert.equal(opened, 1)
  controller.abort()
  assert.equal(options.signal.aborted, true)
  await assert.rejects(tool.execute({}))
  assert.equal(opened, 1)
})
