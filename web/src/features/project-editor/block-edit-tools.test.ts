import * as Blockly from 'blockly'
import 'blockly/blocks'
import { expect, test } from 'vitest'
import { registerBlockEditTools } from './block-edit-tools'

test('ties edits to the observed project, target, and live blocks even before queued change events', async () => {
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
    toolbox: { contents: [{ contents: [{ kind: 'block', type: 'text' }] }] },
  }
  try {
    await registerBlockEditTools(workspace, () => context, lifetime.signal)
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
  } finally {
    lifetime.abort()
    Reflect.deleteProperty(document, 'modelContext')
    workspace.dispose()
  }
})
