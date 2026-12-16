import * as Blockly from 'blockly'
import { setWorkspaceScenes } from '../../../editor/blocks.mjs'
import {
  connect,
  fieldValue,
  identifier,
  keys,
  name,
  setField,
  validateComparisons,
  type SceneOption,
} from './block-edit'

const blockId = { type: 'string', minLength: 1 }
const maxOperations = 100

function variant(op: string, properties: Record<string, unknown>, required: string[]) {
  return {
    type: 'object',
    additionalProperties: false,
    properties: { op: { const: op }, id: blockId, ...properties },
    required: ['op', 'id', ...required],
  }
}

export const editBlocksSchema = {
  type: 'object',
  additionalProperties: false,
  required: ['operations'],
  properties: {
    operations: {
      type: 'array',
      minItems: 1,
      maxItems: maxOperations,
      items: {
        oneOf: [
          variant('set_field', { field: identifier, value: fieldValue }, ['field', 'value']),
          variant('disconnect', {}, []),
          variant('connect', { parentId: blockId, input: identifier }, ['parentId']),
        ],
      },
    },
  },
}

function requireBlock(workspace: Blockly.Workspace, id: unknown) {
  const block = typeof id === 'string' && id.length > 0 && workspace.getBlockById(id)
  if (!block) throw new Error('Unknown workspace block ID')
  return block
}

type EditEvent = Blockly.Events.BlockChange | Blockly.Events.BlockMove

function applyOperations(
  workspace: Blockly.Workspace,
  operations: unknown[],
  events: EditEvent[],
  scenes: readonly SceneOption[]
) {
  for (const operation of operations) {
    const op = operation && typeof operation === 'object' && 'op' in operation && operation.op
    if (op !== 'set_field' && op !== 'disconnect' && op !== 'connect') throw new Error('Unknown block operation')
    const allowed = op === 'set_field' ? ['field', 'value'] : op === 'connect' ? ['parentId', 'input'] : []
    const spec = keys(operation, ['id', 'op', ...allowed])
    const block = requireBlock(workspace, spec.id)
    if (!block.isEditable()) throw new Error('Block is read-only')
    if (op === 'set_field') {
      const field = name(spec.field)
      const oldValue = block.getFieldValue(field)
      const children = [...block.getChildren(false)]
      const parent = block.getParent()
      try {
        setField(block, field, spec.value, scenes)
        if (parent !== block.getParent() || children.some((child) => child.getParent() !== block)) {
          throw new Error('Field change would remove a connected block')
        }
      } finally {
        const change = new Blockly.Events.BlockChange(block, 'field', field, oldValue, block.getFieldValue(field))
        if (!change.isNull()) events.push(change)
      }
    } else {
      if (block.isShadow() || !block.isMovable()) throw new Error('Block cannot be moved independently')
      const move = new Blockly.Events.BlockMove(block)
      try {
        if (op === 'disconnect') {
          const parent = block.getParent()
          if (!parent) throw new Error('Block is already disconnected')
          if (!parent.isEditable()) throw new Error('Parent block is read-only')
          block.unplug(false)
        } else {
          const parent = requireBlock(workspace, spec.parentId)
          if (!parent.isEditable()) throw new Error('Parent block is read-only')
          const destination =
            spec.input === undefined ? parent.nextConnection : parent.getInput(name(spec.input))?.connection
          connect(parent, destination, block)
        }
      } finally {
        move.recordNew()
        if (!move.isNull()) events.push(move)
      }
    }
  }
}

export function editBlocks(workspace: Blockly.Workspace, input: unknown, scenes: readonly SceneOption[] = []) {
  const { operations } = keys(input, ['operations'])
  if (!Array.isArray(operations) || !operations.length || operations.length > maxOperations) {
    throw new Error('Expected 1–100 operations')
  }
  const scratch = new Blockly.Workspace()
  const events: EditEvent[] = []
  const previousGroup = Blockly.Events.getGroup()
  const previousRecordUndo = Blockly.Events.getRecordUndo()
  Blockly.Events.setGroup(true)
  try {
    Blockly.Events.disable()
    try {
      try {
        setWorkspaceScenes(scratch, scenes)
        Blockly.serialization.workspaces.load(Blockly.serialization.workspaces.save(workspace), scratch)
        applyOperations(scratch, operations, [], scenes)
        validateComparisons(scratch)
      } finally {
        scratch.dispose()
      }
      try {
        applyOperations(workspace, operations, events, scenes)
      } catch (error) {
        for (const event of events.reverse()) event.run(false)
        throw error
      }
    } finally {
      Blockly.Events.enable()
    }
    for (const event of events) Blockly.Events.fire(event)
    return { changedIds: [...new Set(events.map((event) => event.blockId!))] }
  } finally {
    Blockly.Events.setRecordUndo(previousRecordUndo)
    Blockly.Events.setGroup(previousGroup)
  }
}
