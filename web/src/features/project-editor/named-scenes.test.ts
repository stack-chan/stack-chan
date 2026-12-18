import * as Blockly from 'blockly'
import { javascriptGenerator, Order } from 'blockly/javascript'
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from 'vitest'
import { generateModSource, registerStackchanBlocks, setWorkspaceScenes } from '../../../editor/blocks.mjs'
import { analyzeWorkspace } from '../../../editor/project-validator.mjs'
import { timelineFor } from '../scene-studio/model'
import { compileWorkspaceScenes } from './blockly-workspace'
import type { NamedScene } from './project-types'

const blockType = 'stackchan_play_named_scene'
type Timeline = ReturnType<typeof timelineFor>
const first: NamedScene = {
  id: 'first-scene',
  name: 'Read a book',
  draft: {
    durationMs: 3000,
    cues: [
      { atMs: 0, expression: 'NEUTRAL', hands: 'read-book' },
      { atMs: 2500, neck: { yaw: 0.3, pitch: 0 }, effect: 'thinking' },
    ],
  },
}
const second: NamedScene = {
  id: 'second-scene',
  name: 'An idea',
  draft: {
    durationMs: 1000,
    cues: [{ atMs: 0, expression: 'HAPPY', hands: 'read-book', effect: 'idea' }],
  },
}
const invalid: NamedScene = {
  id: 'invalid-scene',
  name: 'Imported scene',
  draft: {
    durationMs: 1000,
    cues: [{ atMs: 0, neck: { yaw: "'}; throw new Error('injected')", pitch: 0 } }],
  } as unknown as NamedScene['draft'],
}

function workspaceState(...ids: string[]) {
  const blocks = ids.reduceRight<object | undefined>(
    (next, id) => ({ type: blockType, fields: { SCENE_ID: id }, ...(next && { next: { block: next } }) }),
    undefined
  )
  return { blocks: { languageVersion: 0, blocks: blocks ? [blocks] : [] } }
}

function generatedSetup(workspace: Blockly.Workspace) {
  const source = generateModSource(javascriptGenerator, workspace, compileWorkspaceScenes)
  const evaluate = new Function(
    'defineMod',
    source.replace(/^import .+$/gm, '').replace('export default ', 'return ')
  )
  return evaluate((definition: unknown) => definition).setup
}

describe('named Scene blocks', () => {
  let workspace: Blockly.Workspace

  beforeAll(() => registerStackchanBlocks(Blockly, javascriptGenerator, Order))
  beforeEach(() => {
    workspace = new Blockly.Workspace()
    setWorkspaceScenes(workspace, [first, second])
  })
  afterEach(() => workspace.dispose())

  it('uses stable IDs and updates labels in the owning workspace', () => {
    Blockly.serialization.workspaces.load(workspaceState(first.id), workspace)
    const field = workspace.getTopBlocks(false)[0].getField('SCENE_ID') as Blockly.FieldDropdown
    expect(field.getValue()).toBe(first.id)
    expect(field.getText()).toBe(first.name)
    const other = new Blockly.Workspace()
    try {
      const renamed = { ...first, name: 'Renamed scene' }
      setWorkspaceScenes(other, [renamed])
      Blockly.serialization.workspaces.load(workspaceState(first.id), other)
      expect(other.getTopBlocks(false)[0].getField('SCENE_ID')?.getText()).toBe(renamed.name)
      expect(field.getText()).toBe(first.name)
      setWorkspaceScenes(workspace, [renamed, second])
      expect(field.getText()).toBe(renamed.name)
      expect(field.getValue()).toBe(first.id)
    } finally {
      other.dispose()
    }
    const saved = Blockly.serialization.workspaces.save(workspace)
    expect(saved.blocks.blocks[0].fields).toEqual({ SCENE_ID: first.id })
    expect(analyzeWorkspace(saved, { target: 'simulator' }).requirements).toEqual(['scene'])
    expect(analyzeWorkspace(saved, { target: 'portable' }).canBuild).toBe(false)
  })

  it('retains a missing selection after restoration and blocks generation until repaired', () => {
    const missing = 'deleted-scene'
    Blockly.serialization.workspaces.load(workspaceState(missing), workspace)
    const block = workspace.getTopBlocks(false)[0]
    const field = block.getField('SCENE_ID') as Blockly.FieldDropdown
    expect(field.getValue()).toBe(missing)
    expect(field.getText()).toContain(missing)
    expect(() => generateModSource(javascriptGenerator, workspace, compileWorkspaceScenes)).toThrow(missing)
    expect(Blockly.serialization.workspaces.save(workspace).blocks.blocks[0].fields).toEqual({ SCENE_ID: missing })
    block.setFieldValue(second.id, 'SCENE_ID')
    expect(field.getText()).toBe(second.name)
    expect(generatedSetup(workspace)).toBeTypeOf('function')
    setWorkspaceScenes(workspace, [])
    expect(field.getValue()).toBe(second.id)
    expect(field.getText()).toContain(second.id)
    expect(() => generatedSetup(workspace)).toThrow(second.id)
  })

  it('rejects unselected and invalid referenced timelines', () => {
    Blockly.serialization.workspaces.load(workspaceState(''), workspace)
    const block = workspace.getTopBlocks(false)[0]
    expect(block.getFieldValue('SCENE_ID')).toBe('')
    expect(() => generatedSetup(workspace)).toThrow()
    setWorkspaceScenes(workspace, [invalid])
    block.setFieldValue(invalid.id, 'SCENE_ID')
    expect(() => generatedSetup(workspace)).toThrow(invalid.name)
  })

  it('reuses referenced timelines and atlas frames, and waits for each Scene playback', async () => {
    setWorkspaceScenes(workspace, [first, second, invalid])
    Blockly.serialization.workspaces.load(workspaceState(first.id, first.id, second.id), workspace)
    const completed: (() => void)[] = []
    const create = vi.fn((timeline: Timeline) => ({
      ok: true,
      value: { play: () => new Promise((resolve) => completed.push(() => resolve({ ok: true }))) },
    }))
    const running = generatedSetup(workspace)({ scene: { create } })
    expect(create).toHaveBeenCalledTimes(1)
    completed.shift()!()
    await vi.waitFor(() => expect(create).toHaveBeenCalledTimes(2))
    completed.shift()!()
    await vi.waitFor(() => expect(create).toHaveBeenCalledTimes(3))
    completed.shift()!()
    await running

    const [firstTimeline, repeatedTimeline, secondTimeline] = create.mock.calls.map(([timeline]) => timeline)
    expect(firstTimeline).toEqual(timelineFor(first.draft))
    expect(secondTimeline).toEqual(timelineFor(second.draft))
    expect(repeatedTimeline).toBe(firstTimeline)
    expect(secondTimeline.cues[0].frame.object).toBe(firstTimeline.cues[0].frame.object)
  })

  it('surfaces Scene create and playback errors and skips subsequent blocks', async () => {
    Blockly.serialization.workspaces.load(workspaceState(first.id, second.id), workspace)
    const setup = generatedSetup(workspace)
    const rejectedCreate = vi.fn(() => ({ ok: false, error: { code: 'invalid-timeline' } }))
    await expect(setup({ scene: { create: rejectedCreate } })).rejects.toThrow('invalid-timeline')
    expect(rejectedCreate).toHaveBeenCalledTimes(1)

    const play = vi.fn(async () => ({ ok: false, error: { code: 'busy' } }))
    const rejectedPlay = vi.fn(() => ({ ok: true, value: { play } }))
    await expect(setup({ scene: { create: rejectedPlay } })).rejects.toThrow('busy')
    expect(rejectedPlay).toHaveBeenCalledTimes(1)
    expect(play).toHaveBeenCalledOnce()
  })
})
