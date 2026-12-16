import * as Blockly from 'blockly'
import 'blockly/blocks'
import { afterEach, beforeEach, expect, it, vi } from 'vitest'
import { editBlocks } from './existing-block-edit'

let workspace: Blockly.Workspace
const child = (id: string, input: string) => workspace.getBlockById(id)!.getInputTargetBlock(input)
const edit = (...operations: unknown[]) => editBlocks(workspace, { operations })
const text = (id: string, value: string) => ({ op: 'set_field', id, field: 'TEXT', value })

beforeEach(() => {
  workspace = new Blockly.Workspace()
})
afterEach(() => workspace.dispose())

function setup() {
  Blockly.serialization.blocks.append(
    {
      type: 'text_print',
      id: 'left',
      inputs: { TEXT: { block: { type: 'text', id: 'word', fields: { TEXT: 'before' } } } },
    },
    workspace
  )
  Blockly.serialization.blocks.append(
    {
      type: 'text_print',
      id: 'right',
      inputs: { TEXT: { shadow: { type: 'text', id: 'default', fields: { TEXT: 'sample' } } } },
    },
    workspace
  )
}

it('edits a live shadow field, replaces the default with an existing block and undoes/redoes both batches', async () => {
  setup()
  const id = child('right', 'TEXT')!.id
  edit(text(id, 'user value'))
  const word = child('left', 'TEXT')!
  const result = edit(
    text('word', 'rewired'),
    { op: 'disconnect', id: 'word' },
    { op: 'connect', id: 'word', parentId: 'right', input: 'TEXT' }
  )
  expect(result.changedIds).toEqual(['word'])
  expect(child('right', 'TEXT')).toBe(word)
  expect(child('left', 'TEXT')).toBeNull()
  await vi.waitFor(() => expect(workspace.getUndoStack().at(-1)).toBeInstanceOf(Blockly.Events.BlockMove))
  workspace.undo()
  expect(child('left', 'TEXT')).toBe(word)
  expect(word.getFieldValue('TEXT')).toBe('before')
  expect(child('right', 'TEXT')?.id).toBe(id)
  expect(child('right', 'TEXT')?.getFieldValue('TEXT')).toBe('user value')
  workspace.undo()
  expect(child('right', 'TEXT')?.getFieldValue('TEXT')).toBe('sample')
  workspace.undo(true)
  workspace.undo(true)
  expect(child('right', 'TEXT')).toBe(word)
  expect(word.getFieldValue('TEXT')).toBe('rewired')
})

it('rejects an occupied input, invalid type, cycle or unknown field without modifying the workspace', () => {
  setup()
  const before = Blockly.serialization.workspaces.save(workspace)
  const bad = [
    { op: 'connect', id: 'right', parentId: 'left', input: 'TEXT' },
    { op: 'connect', id: 'left', parentId: 'right', input: 'TEXT' },
    { op: 'connect', id: 'left', parentId: 'left' },
    { op: 'set_field', id: 'word', field: 'unknown', value: 'no' },
    { op: 'disconnect', id: 'default' },
    { op: 'disconnect', id: 'missing' },
  ]
  for (const op of bad) {
    expect(() => edit(text('word', 'bad'), op)).toThrow()
    expect(Blockly.serialization.workspaces.save(workspace)).toEqual(before)
  }
})

it('keeps unrelated pending UI events and restores the prefix on a live-only failure', async () => {
  setup()
  const other = workspace.newBlock('text', 'long-'.repeat(40))
  const field = other.getField('TEXT')!
  other.setFieldValue('UI edit', 'TEXT')
  const source = child('left', 'TEXT')!
  const connect = workspace.getBlockById('right')!.getInput('TEXT')!.connection!
  vi.spyOn(connect, 'connect').mockImplementationOnce(() => {
    throw new Error('live connection failure')
  })
  expect(() =>
    edit(
      text(other.id, 'temporary'),
      { op: 'disconnect', id: 'word' },
      { op: 'connect', id: 'word', parentId: 'right', input: 'TEXT' }
    )
  ).toThrow('live connection failure')
  expect(field.getValue()).toBe('UI edit')
  expect(child('left', 'TEXT')).toBe(source)
  expect(child('right', 'TEXT')?.id).toBe('default')
  await vi.waitFor(() =>
    expect(workspace.getUndoStack().at(-1)).toMatchObject({ blockId: other.id, newValue: 'UI edit' })
  )
  workspace.undo()
  expect(field.getValue()).toBe('')
})

it('rejects a field change that implicitly disconnects a user block', () => {
  const root = Blockly.serialization.blocks.append(
    {
      type: 'math_number_property',
      id: 'predicate',
      fields: { PROPERTY: 'DIVISIBLE_BY' },
      inputs: { DIVISOR: { block: { type: 'math_number', id: 'divisor' } } },
    },
    workspace
  )
  expect(() => edit({ op: 'set_field', id: root.id, field: 'PROPERTY', value: 'EVEN' })).toThrow(/connected block/)
  expect(child(root.id, 'DIVISOR')?.id).toBe('divisor')
})

it('preserves an edited default shadow when changing a field would remove its input', () => {
  const root = Blockly.serialization.blocks.append(
    {
      type: 'math_number_property',
      id: 'predicate',
      fields: { PROPERTY: 'DIVISIBLE_BY' },
      inputs: { DIVISOR: { shadow: { type: 'math_number', id: 'default-number', fields: { NUM: 37 } } } },
    },
    workspace
  )
  expect(() => edit({ op: 'set_field', id: root.id, field: 'PROPERTY', value: 'EVEN' })).toThrow(/connected block/)
  expect(root.getFieldValue('PROPERTY')).toBe('DIVISIBLE_BY')
  expect(child(root.id, 'DIVISOR')?.id).toBe('default-number')
  expect(child(root.id, 'DIVISOR')?.getFieldValue('NUM')).toBe(37)
})

it('preserves the connection on a read-only parent', () => {
  setup()
  workspace.getBlockById('left')!.setEditable(false)
  expect(() => edit({ op: 'disconnect', id: 'word' })).toThrow(/read-only/)
  expect(child('left', 'TEXT')?.id).toBe('word')
})

it('checks the final types of a comparison before editing live connections', () => {
  Blockly.serialization.blocks.append(
    {
      type: 'logic_compare',
      id: 'compare',
      inputs: {
        A: { block: { type: 'math_number', id: 'number-a' } },
        B: { block: { type: 'math_number', id: 'number-b' } },
      },
    },
    workspace
  )
  workspace.newBlock('text', 'text-a')
  workspace.newBlock('text', 'text-b')
  const before = Blockly.serialization.workspaces.save(workspace)
  const replaceA = [
    { op: 'disconnect', id: 'number-a' },
    { op: 'connect', id: 'text-a', parentId: 'compare', input: 'A' },
  ]
  expect(() => edit(...replaceA)).toThrow(/compatible types/)
  expect(Blockly.serialization.workspaces.save(workspace)).toEqual(before)

  edit(
    ...replaceA,
    { op: 'disconnect', id: 'number-b' },
    { op: 'connect', id: 'text-b', parentId: 'compare', input: 'B' }
  )
  expect(child('compare', 'A')?.id).toBe('text-a')
  expect(child('compare', 'B')?.id).toBe('text-b')
})
