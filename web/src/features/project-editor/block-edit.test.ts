import * as Blockly from 'blockly'
import 'blockly/blocks'
import { afterEach, expect, it, vi } from 'vitest'
import { appendBlocks } from './block-edit'

const workspace = new Blockly.Workspace()
const types = new Set(['controls_repeat_ext', 'text_print', 'text', 'math_number'])
const blocks = [
  { id: 'word', type: 'text', fields: { TEXT: 'A new program' } },
  { id: 'repeat', type: 'controls_repeat_ext', inputs: { TIMES: 'count', DO: 'print' } },
  { id: 'print', type: 'text_print', inputs: { TEXT: 'word' }, next: 'again' },
  { id: 'again', type: 'text_print' },
  { id: 'count', type: 'math_number', fields: { NUM: 4 } },
]

afterEach(() => {
  workspace.clear()
  workspace.clearUndo()
})

it('appends a connected program with fields and one undo step, preserving existing blocks', async () => {
  const existing = workspace.newBlock('text')
  const { blockIds, rootIds } = appendBlocks(workspace, types, { blocks })
  const root = workspace.getBlockById(blockIds.repeat)!
  expect(rootIds).toEqual([root.id])
  expect(root.getInputTargetBlock('TIMES')?.getFieldValue('NUM')).toBe(4)
  const print = root.getInputTargetBlock('DO')!
  expect(print.getInputTargetBlock('TEXT')?.getFieldValue('TEXT')).toBe('A new program')
  expect(print.getNextBlock()?.id).toBe(blockIds.again)
  await new Promise((resolve) => setTimeout(resolve, 30))
  workspace.undo()
  expect(workspace.getAllBlocks(false)).toEqual([existing])
  workspace.undo(true)
  expect(workspace.getBlockById(blockIds.repeat)?.getInputTargetBlock('DO')?.id).toBe(blockIds.print)
})

it.each([
  [{ id: 'repeat', type: 'text' }],
  [{ id: 'bad', type: 'unknown' }],
  [{ id: 'bad', type: 'text', fields: { MISSING: 'value' } }],
  [{ id: 'bad', type: 'math_number', fields: { NUM: 'invalid' } }],
  [{ id: 'bad', type: 'text_print', inputs: { TEXT: 'missing' } }],
  [{ id: 'bad', type: 'text_print', next: 'bad' }],
  [{ id: 'bad', type: 'text_print', next: 'word' }],
  [{ id: 'bad', type: 'text_print', next: 'print' }],
  [{ id: 'bad', type: 'text_print', extraState: {} }],
])('rejects an invalid batch without applying its valid prefix: %j', (invalid) => {
  const existing = workspace.newBlock('text')
  expect(() => appendBlocks(workspace, types, { blocks: [...blocks, invalid] })).toThrow()
  expect(workspace.getAllBlocks(false)).toEqual([existing])
})

it('removes the entire batch when the live workspace cannot create the second stack', () => {
  const existing = workspace.newBlock('text')
  const newBlock = workspace.newBlock.bind(workspace)
  vi.spyOn(workspace, 'newBlock').mockImplementation((...args) => {
    if (args[0] === 'math_number') throw new Error('Creation failed')
    return newBlock(...args)
  })
  const blocks = [
    { id: 'first', type: 'text' },
    { id: 'second', type: 'math_number' },
  ]
  expect(() => appendBlocks(workspace, types, { blocks })).toThrow('Creation failed')
  expect(workspace.getAllBlocks(false)).toEqual([existing])
})
