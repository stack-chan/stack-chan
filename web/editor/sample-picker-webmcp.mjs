import { registerWebMCP } from '../avatar-dsl/webmcp.mjs'

export function registerSamplePicker(open, signal, environment = {}) {
  return registerWebMCP(
    [{
      name: 'stackchan_blockly_open_samples',
      description: 'Open the Blockly sample picker. The user chooses whether to load a sample.',
      inputSchema: { type: 'object', properties: {}, additionalProperties: false },
      async execute(input = {}) {
        if (signal.aborted) throw new Error('Editor closed')
        if (!input || typeof input !== 'object' || Array.isArray(input) || Object.keys(input).length) {
          throw new Error('Expected an empty object')
        }
        open()
        return { opened: true }
      },
    }],
    { ...environment, signal }
  )
}
