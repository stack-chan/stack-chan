import assert from 'node:assert/strict'
import test from 'node:test'
import * as Blockly from 'blockly'
import { javascriptGenerator, Order } from 'blockly/javascript'
import { generateModSource, registerStackchanBlocks } from './blocks.mjs'


import { VISUAL_SAMPLES, sampleById } from './samples.mjs'
import { analyzeWorkspace } from './project-validator.mjs'

function blockTypes(block, result = []) {
  if (!block) return result
  result.push(block.type)
  for (const input of Object.values(block.inputs ?? {})) {
    blockTypes(input.block, result)
    blockTypes(input.shadow, result)
  }
  blockTypes(block.next?.block, result)
  return result
}

test('official samples have unique ids and buildable workspace structure', () => {
  for (const id of ['hello', 'buttons', 'timer-motion', 'sensors', 'logic', 'scene', 'web-radio', 'local-peer', 'camera', 'conversation']) {
    assert.equal(sampleById(id).id, id)
  }
  assert.equal(new Set(VISUAL_SAMPLES.map((sample) => sample.id)).size, VISUAL_SAMPLES.length)
  for (const sample of VISUAL_SAMPLES) {
    const analysis = analyzeWorkspace(sample.workspace, { target: 'm5stackchan-cores3' })
    assert.equal(analysis.canBuild, true, `${sample.id}: ${JSON.stringify(analysis.diagnostics)}`)
    assert.deepEqual(analysis.diagnostics, [], `${sample.id}: no warnings in the starting point`)
  }
  const logic = sampleById('logic').workspace
  const logicTypes = logic.blocks.blocks.flatMap((block) => blockTypes(block))
  for (const type of [
    'variables_set',
    'variables_get',
    'lists_create_with',
    'lists_getIndex',
    'procedures_callnoreturn',
  ]) {
    assert.ok(logicTypes.includes(type), `logic sample must exercise ${type}`)
  }
  assert.equal(sampleById('missing'), VISUAL_SAMPLES[0])
})

test('sensor sample targets the CoreS3 head LED', () => {
  const sensorBlocks = sampleById('sensors').workspace.blocks.blocks
  const imuBlock = sensorBlocks.find((block) => block.type === 'stackchan_on_imu')
  const rainbowBlock = imuBlock?.inputs?.DO?.block

  assert.equal(rainbowBlock?.type, 'stackchan_light_rainbow')
  assert.equal(rainbowBlock?.fields?.NAME, 'head')
})

test('every official preset loads into Blockly and generates JavaScript', () => {
  registerStackchanBlocks(Blockly, javascriptGenerator, Order)
  for (const sample of VISUAL_SAMPLES) {
    const workspace = new Blockly.Workspace()
    try {
      Blockly.serialization.workspaces.load(sample.workspace, workspace)
      const source = generateModSource(javascriptGenerator, workspace)
      assert.doesNotThrow(() => new Function(source.replace(/^import .*$/gm, '').replace('export default ', 'return ')), sample.id)
    } finally {
      workspace.dispose()
    }
  }
})

test('capability presets report the requirements supported by each target', () => {
  const cases = [
    ['scene', ['scene'], []],
    ['camera', ['camera'], []],
    ['web-radio', ['audio.media', 'connectivity.network'], ['audio.media', 'connectivity.network']],
    ['local-peer', ['connectivity.localPeer', 'face'], ['connectivity.localPeer']],
    ['conversation', ['audio.usb', 'conversation.remote'], ['audio.usb', 'conversation.remote']],
  ]
  for (const [id, capabilities, unsupported] of cases) {
    const { workspace } = sampleById(id)
    const hardware = analyzeWorkspace(workspace, { target: 'm5stackchan-cores3' })
    assert.deepEqual(hardware.requirements, [...capabilities, 'input.buttons'].sort(), id)
    assert.deepEqual(hardware.diagnostics, [], id)

    const simulator = analyzeWorkspace(workspace, { target: 'simulator' })
    assert.deepEqual(simulator.requirements, hardware.requirements, id)
    assert.equal(simulator.canBuild, unsupported.length === 0, id)
    assert.deepEqual(
      simulator.diagnostics.map(({ code, capability }) => [code, capability]),
      unsupported.map((capability) => ['VP_UNSUPPORTED_CAPABILITY', capability]),
      id,
    )
  }

  const gestures = structuredClone(sampleById('sensors').workspace)
  gestures.blocks.blocks[0].inputs.DO.block = { type: 'stackchan_set_emotion', fields: { EMOTION: 'HAPPY' } }
  const simulator = analyzeWorkspace(gestures, { target: 'simulator' })
  assert.deepEqual(simulator.requirements, ['face', 'input.headTouch', 'input.imu', 'ui.drawer'])
  assert.equal(simulator.canBuild, true)
})
