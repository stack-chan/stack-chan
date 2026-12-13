import * as Blockly from 'blockly'
import 'blockly/blocks'
import { javascriptGenerator, Order } from 'blockly/javascript'
import { afterEach, beforeAll, beforeEach, describe, expect, it } from 'vitest'
import { registerStackchanBlocks, setWorkspaceScenes } from '../../../editor/blocks.mjs'
import { findSceneUses, namedSceneBlock } from './scene-usage'

const sceneId = 'reading-scene'
const play = (id: string): Blockly.serialization.blocks.State => ({
  type: namedSceneBlock,
  id,
  fields: { SCENE_ID: sceneId },
})
const start = (block: Blockly.serialization.blocks.State): Blockly.serialization.blocks.State => ({
  type: 'stackchan_on_start',
  inputs: { DO: { block } },
})

describe('scene library usage from Blockly', () => {
  let workspace: Blockly.Workspace

  beforeAll(() => registerStackchanBlocks(Blockly, javascriptGenerator, Order))
  beforeEach(() => {
    workspace = new Blockly.Workspace()
    setWorkspaceScenes(workspace, [{ id: sceneId, name: 'Reading' }])
  })
  afterEach(() => workspace.dispose())

  function load(...blocks: Blockly.serialization.blocks.State[]) {
    Blockly.serialization.workspaces.load({ blocks: { languageVersion: 0, blocks } }, workspace)
  }

  function events(id: string) {
    return findSceneUses(workspace)
      .get(sceneId)
      ?.find(({ blockId }) => blockId === id)?.events
  }

  it('distinguishes connected blocks from loose blocks and blocks nested in loose stacks', () => {
    const nested = (block: Blockly.serialization.blocks.State): Blockly.serialization.blocks.State => ({
      type: 'controls_repeat_ext',
      inputs: { DO: { block } },
    })
    load(start(nested(play('connected'))), nested(play('orphan-child')), play('orphan'))

    expect(events('connected')).toEqual([expect.stringMatching(/started|スタート/iu)])
    expect(events('orphan-child')).toEqual([])
    expect(events('orphan')).toEqual([])

    const original = workspace.getBlockById('connected')!
    const free = workspace.getBlockById('orphan')!
    const target = original.previousConnection!.targetConnection!
    original.unplug()
    target.connect(free.previousConnection!)
    expect(events('connected')).toEqual([])
    expect(events('orphan')).toEqual([expect.stringMatching(/started|スタート/iu)])
  })

  it('honors disabled events, parents and play blocks and still follows the next statement', () => {
    load(
      { ...start(play('play-in-disabled-event')), id: 'disabled-event' },
      start({
        type: 'controls_repeat_ext',
        id: 'disabled-container',
        inputs: { DO: { block: play('play-in-disabled-container') } },
        next: { block: { ...play('disabled-play'), next: { block: play('enabled-play') } } },
      })
    )
    for (const id of ['disabled-event', 'disabled-container', 'disabled-play']) {
      workspace.getBlockById(id)!.setDisabledReason(true, 'test')
    }

    for (const id of ['play-in-disabled-event', 'play-in-disabled-container', 'disabled-play']) {
      expect(events(id)).toEqual([])
    }
    expect(events('enabled-play')).toEqual([expect.stringMatching(/started|スタート/iu)])
  })

  it('finds which events call a procedure, including recursion, and ignores uncalled procedures', () => {
    const call = (name: string): Blockly.serialization.blocks.State => ({
      type: 'procedures_callnoreturn',
      extraState: { name },
    })
    load(
      {
        type: 'procedures_defnoreturn',
        fields: { NAME: 'read' },
        inputs: { STACK: { block: { ...play('inside-procedure'), next: { block: call('read') } } } },
      },
      {
        type: 'procedures_defnoreturn',
        fields: { NAME: 'unused' },
        inputs: { STACK: { block: play('inside-unused-procedure') } },
      },
      start(call('read')),
      { type: 'stackchan_every', fields: { SECONDS: 3 }, inputs: { DO: { block: call('read') } } }
    )

    expect(events('inside-procedure')).toEqual(
      expect.arrayContaining([
        expect.stringMatching(/started|スタート/iu),
        expect.stringMatching(/3.*(?:seconds|秒)/iu),
      ])
    )
    expect(events('inside-procedure')).toHaveLength(2)
    expect(events('inside-unused-procedure')).toEqual([])
  })
})
