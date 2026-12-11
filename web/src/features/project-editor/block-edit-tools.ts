import * as Blockly from 'blockly'
import { registerWebMCP } from '../../../avatar-dsl/webmcp.mjs'
import { appendBlocks, appendBlocksSchema } from './block-edit'

type Toolbox = { contents: { contents?: { kind: string; type?: string }[] }[] }

function describeBlock(type: string) {
  const workspace = new Blockly.Workspace()
  Blockly.Events.disable()
  try {
    const block = workspace.newBlock(type)
    return {
      type,
      fields: block.inputList.flatMap((input) =>
        input.fieldRow
          .filter((field) => field.name && field.EDITABLE)
          .map((field) => ({
            name: field.name,
            default: field.getValue(),
            ...(field instanceof Blockly.FieldDropdown && {
              options: field.getOptions(false).map(([, value]) => value),
            }),
          }))
      ),
      inputs: block.inputList.flatMap((input) =>
        input.connection
          ? [
              {
                name: input.name,
                kind: input.connection.type === Blockly.ConnectionType.INPUT_VALUE ? 'value' : 'statement',
                check: input.connection.getCheck(),
              },
            ]
          : []
      ),
      previous: Boolean(block.previousConnection),
      next: Boolean(block.nextConnection),
      output: block.outputConnection ? { check: block.outputConnection.getCheck() } : null,
    }
  } finally {
    try {
      workspace.dispose()
    } finally {
      Blockly.Events.enable()
    }
  }
}

export function registerBlockEditTools(
  workspace: Blockly.Workspace,
  context: () => { projectId: string | undefined; target: string; toolbox: Toolbox },
  signal: AbortSignal
) {
  let lastSnapshot: string | undefined
  let revision = ''
  function currentRevision() {
    const { projectId, target } = context()
    if (!projectId || signal.aborted) throw new Error('Editor closed')
    const snapshot = JSON.stringify([projectId, target, Blockly.serialization.workspaces.save(workspace)])
    if (lastSnapshot !== snapshot) {
      lastSnapshot = snapshot
      revision = crypto.randomUUID()
    }
    return revision
  }

  function currentTypes() {
    if (signal.aborted) throw new Error('Editor closed')
    const types = new Set<string>()
    for (const category of context().toolbox.contents) {
      for (const entry of category.contents ?? []) {
        if (entry.kind === 'block' && entry.type) types.add(entry.type)
      }
    }
    return types
  }

  const registration = { document, signal }
  return registerWebMCP(
    [
      {
        name: 'stackchan_blockly_describe_blocks',
        description:
          'List supported block types for the current target. Pass one type to inspect its default fields, dropdown values, named inputs, and connection types.',
        annotations: { readOnlyHint: true },
        inputSchema: { type: 'object', properties: { type: { type: 'string' } }, additionalProperties: false },
        async execute(input: unknown = {}) {
          const types = currentTypes()
          if (
            !input ||
            typeof input !== 'object' ||
            Array.isArray(input) ||
            Object.keys(input).some((key) => key !== 'type')
          ) {
            throw new Error('Expected an object with an optional block type')
          }
          if (!('type' in input)) return { types: [...types], revision: currentRevision() }
          if (typeof input.type !== 'string' || !types.has(input.type)) throw new Error('Unsupported block type')
          return { ...describeBlock(input.type), revision: currentRevision() }
        },
      },
      {
        name: 'stackchan_blockly_append_blocks',
        description:
          'Append connected Blockly blocks as one undoable edit. Read the current revision and block definitions with stackchan_blockly_describe_blocks. Give each new block a local id; inputs maps each input name to its child id and next points to the following statement id. Existing stacks are preserved.',
        inputSchema: {
          ...appendBlocksSchema,
          required: [...appendBlocksSchema.required, 'expectedRevision'],
          properties: {
            ...appendBlocksSchema.properties,
            expectedRevision: { type: 'string', description: 'Latest revision returned by describe or append.' },
          },
        },
        async execute(input: unknown) {
          if (!input || typeof input !== 'object' || !('expectedRevision' in input)) {
            throw new Error('expectedRevision is required')
          }
          const { expectedRevision, ...batch } = input
          if (expectedRevision !== currentRevision()) throw new Error('Stale revision; describe the current workspace')
          const appended = appendBlocks(workspace, currentTypes(), batch)
          return { ...appended, revision: currentRevision() }
        },
      },
    ],
    registration
  )
}
