import * as Blockly from 'blockly'
import { setWorkspaceScenes } from '../../../editor/blocks.mjs'
import type { NamedScene } from './project-types'
import { namedSceneBlock } from './scene-usage'

export type SceneOption = Pick<NamedScene, 'id' | 'name'>

const maxBlocks = 100
export const identifier = { type: 'string', minLength: 1, maxLength: 64 }
export const fieldValue = { anyOf: [{ type: 'string', maxLength: 4096 }, { type: 'number' }, { type: 'boolean' }] }

export const appendBlocksSchema = {
  type: 'object',
  additionalProperties: false,
  required: ['blocks'],
  properties: {
    blocks: {
      type: 'array',
      minItems: 1,
      maxItems: maxBlocks,
      items: {
        type: 'object',
        additionalProperties: false,
        required: ['id', 'type'],
        properties: {
          id: { ...identifier, description: 'Unique reference within this request.' },
          type: identifier,
          fields: { type: 'object', maxProperties: 32, propertyNames: identifier, additionalProperties: fieldValue },
          inputs: {
            type: 'object',
            description: 'Map an input name to the local ID of its value or first statement.',
            maxProperties: 32,
            propertyNames: identifier,
            additionalProperties: identifier,
          },
          next: { ...identifier, description: 'Local ID of the next statement.' },
        },
      },
    },
  },
}

function record(value: unknown): Record<string, unknown> {
  if (!value || typeof value !== 'object' || Array.isArray(value)) throw new Error('Expected an object')
  return value as Record<string, unknown>
}

export function keys(value: unknown, allowed: string[]) {
  const obj = record(value)
  if (Object.keys(obj).some((key) => !allowed.includes(key))) throw new Error('Unexpected property')
  return obj
}

export function name(value: unknown) {
  if (typeof value !== 'string' || value.length < 1 || value.length > 64)
    throw new Error('Expected a 1–64 character name')
  return value
}

function entries(value: unknown) {
  const pairs = Object.entries(record(value))
  if (pairs.length > 32) throw new Error('Too many fields or inputs')
  for (const [key] of pairs) name(key)
  return pairs
}

export function setField(block: Blockly.Block, key: string, value: unknown, scenes: readonly SceneOption[]) {
  const field = block.getField(key)
  if (!field?.EDITABLE) throw new Error(`Unknown editable field: ${block.type}.${key}`)
  if (!(typeof value === 'string' && value.length <= 4096) && !Number.isFinite(value) && typeof value !== 'boolean') {
    throw new Error(`Invalid field value: ${key}`)
  }
  if (block.type === namedSceneBlock && key === 'SCENE_ID' && !scenes.some(({ id }) => id === value)) {
    throw new Error('Unknown project scene ID')
  }
  field.setValue(value)
  const expected =
    field instanceof Blockly.FieldCheckbox && typeof value === 'boolean' ? String(value).toUpperCase() : String(value)
  if (String(field.getValue()) !== expected) throw new Error(`Field rejected value: ${block.type}.${key}`)
}

export function connect(
  parent: Blockly.Block,
  destination: Blockly.Connection | null | undefined,
  child?: Blockly.Block
) {
  const source =
    destination?.type === Blockly.ConnectionType.INPUT_VALUE ? child?.outputConnection : child?.previousConnection
  if (
    !child ||
    !destination ||
    !source ||
    (destination.isConnected() && !destination.targetBlock()?.isShadow()) ||
    child.getParent() ||
    child.getDescendants(false).includes(parent) ||
    !parent.workspace.connectionChecker.canConnect(source, destination, false)
  ) {
    throw new Error(`Invalid or occupied connection on ${parent.type}`)
  }
  if (!destination.connect(source)) throw new Error(`Could not connect ${parent.type} to ${child.type}`)
}

export function validateComparisons(workspace: Blockly.Workspace) {
  // Blockly checks these two inputs against each other in onchange. Scratch edits suppress that event.
  for (const block of workspace.getBlocksByType('logic_compare', false)) {
    const left = block.getInputTargetBlock('A')?.outputConnection
    const right = block.getInputTargetBlock('B')?.outputConnection
    if (left && right && !workspace.connectionChecker.doTypeChecks(left, right)) {
      throw new Error('Comparison inputs must have compatible types')
    }
  }
}

export function appendBlocks(
  workspace: Blockly.Workspace,
  allowedTypes: ReadonlySet<string>,
  input: unknown,
  scenes: readonly SceneOption[] = []
) {
  const { blocks } = keys(input, ['blocks'])
  if (!Array.isArray(blocks) || !blocks.length || blocks.length > maxBlocks) throw new Error('Expected 1–100 blocks')
  const scratch = new Blockly.Workspace()
  const byId = new Map<string, Blockly.Block>()
  const roots: Blockly.serialization.blocks.State[] = []
  Blockly.Events.disable()
  try {
    setWorkspaceScenes(scratch, scenes)
    const variableSerializer = new Blockly.serialization.variables.VariableSerializer()
    variableSerializer.load(variableSerializer.save(workspace) ?? [], scratch)
    const nodes = blocks.map((item: unknown) => {
      const spec = keys(item, ['id', 'type', 'fields', 'inputs', 'next'])
      const id = name(spec.id)
      const type = name(spec.type)
      if (!allowedTypes.has(type)) throw new Error(`Unavailable block type: ${type}`)
      if (byId.has(id)) throw new Error(`Duplicate local ID: ${id}`)
      const block = scratch.newBlock(type)
      byId.set(id, block)
      if (spec.fields !== undefined)
        for (const [key, value] of entries(spec.fields)) setField(block, key, value, scenes)
      if (type === namedSceneBlock && !block.getFieldValue('SCENE_ID')) {
        throw new Error('A project scene ID is required')
      }
      return { block, spec }
    })
    for (const { block, spec } of nodes) {
      if (spec.inputs !== undefined) {
        for (const [key, id] of entries(spec.inputs))
          connect(block, block.getInput(key)?.connection, byId.get(name(id)))
      }
      if (spec.next !== undefined) connect(block, block.nextConnection, byId.get(name(spec.next)))
    }
    validateComparisons(scratch)
    for (const root of scratch.getTopBlocks(false)) roots.push(Blockly.serialization.blocks.save(root)!)
  } finally {
    try {
      scratch.dispose()
    } finally {
      Blockly.Events.enable()
    }
  }

  const priorBlocks = new Set(workspace.getAllBlocks(false))
  const variables = workspace.getVariableMap()
  const priorVariables = new Set(variables.getAllVariables())
  const pasted: Blockly.Block[] = []
  Blockly.Events.disable()
  try {
    let y =
      workspace instanceof Blockly.WorkspaceSvg && priorBlocks.size ? workspace.getBlocksBoundingBox().bottom + 32 : 24
    for (const state of roots) {
      const root = Blockly.serialization.blocks.append({ ...state, x: 24, y }, workspace)
      pasted.push(root)
      y += (root instanceof Blockly.BlockSvg ? root.getHeightWidth().height : 100) + 32
    }
  } catch (error) {
    for (const root of workspace.getTopBlocks(false)) if (!priorBlocks.has(root)) root.dispose(false)
    for (const variable of variables.getAllVariables())
      if (!priorVariables.has(variable)) variables.deleteVariable(variable)
    throw error
  } finally {
    Blockly.Events.enable()
  }

  const group = Blockly.Events.getGroup()
  Blockly.Events.setGroup(true)
  try {
    for (const variable of variables.getAllVariables()) {
      if (!priorVariables.has(variable)) Blockly.Events.fire(new Blockly.Events.VarCreate(variable))
    }
    for (const root of pasted) Blockly.Events.fire(new Blockly.Events.BlockCreate(root))
  } finally {
    Blockly.Events.setGroup(group)
  }
  return {
    blockIds: Object.fromEntries(Array.from(byId, ([id, block]) => [id, block.id])),
    rootIds: pasted.map((root) => root.id),
  }
}
