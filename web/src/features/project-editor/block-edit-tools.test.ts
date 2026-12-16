import * as Blockly from 'blockly'
import 'blockly/blocks'
import { javascriptGenerator, Order } from 'blockly/javascript'
import { expect, onTestFinished, test } from 'vitest'
import { registerStackchanBlocks, setWorkspaceScenes } from '../../../editor/blocks.mjs'
import type { SceneOption } from './block-edit'
import { registerBlockEditTools } from './block-edit-tools'
import { namedSceneBlock } from './scene-usage'

registerStackchanBlocks(Blockly, javascriptGenerator, Order)

async function setup() {
  const workspace = new Blockly.Workspace()
  const lifetime = new AbortController()
  type Tool = { name: string; execute: (input: unknown) => Promise<{ revision: string }> }
  const tools = new Map<string, Tool>()
  Object.defineProperty(document, 'modelContext', {
    configurable: true,
    value: { registerTool: (tool: Tool) => tools.set(tool.name, tool) },
  })
  const context = {
    projectId: 'first',
    target: 'portable',
    toolbox: {
      contents: [
        {
          contents: [
            { kind: 'block', type: 'text' },
            { kind: 'block', type: namedSceneBlock },
          ],
        },
      ],
    },
    scenes: [] as SceneOption[],
    workspaceVersion: 0,
  }
  onTestFinished(() => {
    lifetime.abort()
    Reflect.deleteProperty(document, 'modelContext')
    workspace.dispose()
  })
  await registerBlockEditTools(workspace, () => context, lifetime.signal)
  return { workspace, lifetime, tools, context }
}

test('ties edits to the observed project, target, and live blocks even before queued change events', async () => {
  const { workspace, lifetime, tools, context } = await setup()
  const describe = () => tools.get('stackchan_blockly_describe_blocks')!.execute({})
  const append = (expectedRevision: string) =>
    tools.get('stackchan_blockly_append_blocks')!.execute({
      expectedRevision,
      blocks: [{ id: 'message', type: 'text' }],
    })
  const first = await describe()
  context.projectId = 'second'
  await expect(append(first.revision)).rejects.toThrow(/stale revision/i)
  const second = await describe()
  context.target = 'simulator'
  await expect(append(second.revision)).rejects.toThrow(/stale revision/i)
  expect(workspace.getAllBlocks(false)).toHaveLength(0)

  const beforeManualEdit = await describe()
  workspace.newBlock('text')
  await expect(append(beforeManualEdit.revision)).rejects.toThrow(/stale revision/i)
  expect(workspace.getAllBlocks(false)).toHaveLength(1)

  const beforeAppend = await describe()
  const applied = await append(beforeAppend.revision)
  expect(applied.revision).not.toBe(beforeAppend.revision)
  expect((await describe()).revision).toBe(applied.revision)
  await expect(append(beforeAppend.revision)).rejects.toThrow(/stale revision/i)
  lifetime.abort()
  await expect(append(applied.revision)).rejects.toThrow(/editor closed/i)
  expect(workspace.getAllBlocks(false)).toHaveLength(2)
})

test('reads live field values and shadow connections and uses the returned IDs for an edit', async () => {
  const { workspace, tools } = await setup()
  Blockly.serialization.blocks.append(
    {
      type: 'text_print',
      id: 'print',
      inputs: { TEXT: { shadow: { type: 'text', id: 'value', fields: { TEXT: 'hello' } } } },
      next: { block: { type: 'text_print', id: 'second' } },
    },
    workspace
  )

  const read = () => tools.get('stackchan_blockly_read_workspace')!.execute({})
  const first = await read()
  expect(first).toMatchObject({
    rootIds: ['print'],
    blocks: expect.arrayContaining([
      expect.objectContaining({ id: 'print', fields: {}, inputs: { TEXT: 'value' }, next: 'second' }),
      expect.objectContaining({ id: 'value', shadow: true, fields: { TEXT: 'hello' } }),
      expect.objectContaining({ id: 'second', type: 'text_print', inputs: { TEXT: null } }),
    ]),
  })
  const operations = [{ op: 'disconnect', id: 'second' }]
  const edit = (expectedRevision: string) =>
    tools.get('stackchan_blockly_edit_blocks')!.execute({ expectedRevision, operations })
  const edited = await edit(first.revision)
  const after = await read()
  expect(after).toMatchObject({ revision: edited.revision, rootIds: expect.arrayContaining(['print', 'second']) })
  await expect(edit(first.revision)).rejects.toThrow(/stale revision/i)
})

test('discovers project scene IDs and only accepts live IDs for new or edited references', async () => {
  const { workspace, tools, context } = await setup()
  context.scenes = [
    { id: 'book', name: 'Read a book' },
    { id: 'idea', name: 'Get an idea' },
  ]
  setWorkspaceScenes(workspace, context.scenes)
  const read = () => tools.get('stackchan_blockly_read_workspace')!.execute({})
  const describe = () => tools.get('stackchan_blockly_describe_blocks')!.execute({ type: namedSceneBlock })
  const appendScene = (expectedRevision: string, fields?: { SCENE_ID: string }) =>
    tools.get('stackchan_blockly_append_blocks')!.execute({
      expectedRevision,
      blocks: [{ id: 'play', type: namedSceneBlock, fields }],
    })
  const editScene = (expectedRevision: string, id: string, value: string) =>
    tools.get('stackchan_blockly_edit_blocks')!.execute({
      expectedRevision,
      operations: [{ op: 'set_field', id, field: 'SCENE_ID', value }],
    })

  const empty = await read()
  expect(empty).toMatchObject({ scenes: context.scenes, blocks: [] })
  expect(await describe()).toMatchObject({
    fields: [{ name: 'SCENE_ID', options: ['book', 'idea'] }],
    revision: empty.revision,
  })
  await expect(appendScene(empty.revision, { SCENE_ID: 'another-project' })).rejects.toThrow(/Unknown project scene/)
  await expect(appendScene(empty.revision)).rejects.toThrow(/scene ID is required/)
  expect(await read()).toEqual(empty)

  await appendScene(empty.revision, { SCENE_ID: 'book' })
  const [block] = workspace.getTopBlocks(false)
  const current = await read()
  expect(current).toMatchObject({ blocks: [{ id: block.id, fields: { SCENE_ID: 'book' } }] })
  expect(block.getField('SCENE_ID')?.getText()).toBe('Read a book')
  await expect(editScene(current.revision, block.id, '')).rejects.toThrow(/Unknown project scene/)
  expect(await read()).toEqual(current)

  // Saved Blockly projects can contain a missing reference. Keep the original ID visible and repair it in place.
  block.setFieldValue('missing', 'SCENE_ID')
  const orphaned = await read()
  expect(orphaned).toMatchObject({ blocks: [{ id: block.id, fields: { SCENE_ID: 'missing' } }] })
  await editScene(orphaned.revision, block.id, 'idea')
  expect(await read()).toMatchObject({ blocks: [{ id: block.id, fields: { SCENE_ID: 'idea' } }] })
  expect(block.getField('SCENE_ID')?.getText()).toBe('Get an idea')
})

test('invalidates revisions on scene library edits and project reloads even with the same graph', async () => {
  const { workspace, tools, context } = await setup()
  context.scenes = [{ id: 'book', name: 'Read a book' }]
  const read = () => tools.get('stackchan_blockly_read_workspace')!.execute({})
  const append = (expectedRevision: string) =>
    tools.get('stackchan_blockly_append_blocks')!.execute({
      expectedRevision,
      blocks: [{ id: 'play', type: namedSceneBlock, fields: { SCENE_ID: 'book' } }],
    })

  const beforeRename = await read()
  context.scenes = [{ id: 'book', name: 'Read another book' }]
  await expect(append(beforeRename.revision)).rejects.toThrow(/Stale revision/)
  const beforeProjectSwitch = await read()
  context.workspaceVersion += 2
  await expect(append(beforeProjectSwitch.revision)).rejects.toThrow(/Stale revision/)
  expect(workspace.getTopBlocks(false)).toHaveLength(0)
})
