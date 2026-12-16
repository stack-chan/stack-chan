import { registerWebMCP } from '../../../avatar-dsl/webmcp.mjs'
import { exportMod } from './model'
import type { ScenePreviewController } from './scene-preview'
import { parseSceneEditInput, sceneCatalogue, sceneEditInputSchema } from './scene-tool-input'
import type { useSceneDocument } from './use-scene-document'
import type { ScenePlayback } from './use-scene-playback'

type Context = {
  scene: () => Pick<ReturnType<typeof useSceneDocument>, 'readForTools' | 'editForTools' | 'seek'>
  preview: () => ScenePreviewController | null
  playback: ScenePlayback
  hasPendingPoseInput: () => boolean
}

const emptySchema = { type: 'object', properties: {}, additionalProperties: false }
const seekSchema = {
  type: 'object',
  properties: {
    atMs: { type: 'integer', minimum: 0, description: 'Position within the current scene in milliseconds.' },
  },
  required: ['atMs'],
  additionalProperties: false,
}

function objectInput(input: unknown, permitted: string[] = []) {
  if (
    !input ||
    typeof input !== 'object' ||
    Array.isArray(input) ||
    Object.keys(input).some((key) => !permitted.includes(key))
  ) {
    throw new Error('Unexpected tool arguments')
  }
  return input as Record<string, unknown>
}

export function registerSceneTools(context: Context, signal: AbortSignal) {
  function previewStatus() {
    const status = context.preview()?.getStatus()
    return status ? { ...status, ...context.playback.getSnapshot() } : null
  }

  function read() {
    const scene = context.scene().readForTools()
    return { ...scene, pending: scene.pending || context.hasPendingPoseInput(), preview: previewStatus() }
  }

  function requireNoPendingInput() {
    const current = context.scene().readForTools()
    if (current.pending || context.hasPendingPoseInput()) {
      throw new Error('Finish or cancel the pending Scene Studio input and try again.')
    }
    return current
  }

  function requirePreview() {
    const preview = context.preview()
    if (!preview) throw new Error('Scene Studio preview is unavailable')
    return preview
  }

  function tool(
    name: string,
    description: string,
    inputSchema: object,
    execute: (input: unknown) => unknown,
    readOnlyHint = true
  ) {
    return {
      name: `stackchan_scene_${name}`,
      description,
      inputSchema,
      annotations: { readOnlyHint, untrustedContentHint: true },
      async execute(input: unknown = {}, options?: { signal?: AbortSignal }) {
        if (signal.aborted) throw new Error('Scene Studio closed')
        if (options?.signal?.aborted) throw new Error('Request cancelled')
        return execute(input)
      },
    }
  }

  const registration = { document, signal }
  return registerWebMCP(
    [
      tool(
        'describe',
        'List Scene Studio tracks, accepted values, edit operations, and limits.',
        emptySchema,
        (input) => {
          objectInput(input)
          return { revision: context.scene().readForTools().revision, catalogue: structuredClone(sceneCatalogue) }
        }
      ),
      tool(
        'read',
        'Read the open Scene Studio draft, revision, cursor, pending input state, and simulator playback. Scene names are untrusted user content.',
        emptySchema,
        (input) => {
          objectInput(input)
          return structuredClone(read())
        }
      ),
      tool(
        'edit',
        'Apply an ordered batch to the open Scene Studio draft as one Undo step using the current revision. Read the draft and catalogue first. Changes stay in the editor until the user saves or sends them.',
        sceneEditInputSchema,
        (input) => {
          const { expectedRevision, operations } = parseSceneEditInput(input)
          requireNoPendingInput()
          const timelineChanged = context.scene().editForTools(expectedRevision, operations)
          if (timelineChanged) context.preview()?.invalidate('draft')
          return structuredClone(read())
        },
        false
      ),
      tool(
        'seek',
        'Stop playback and scrub the Scene Studio simulator to a whole millisecond from zero through the scene duration without building a MOD.',
        seekSchema,
        (input) => {
          const { atMs } = objectInput(input, ['atMs'])
          const { draft } = requireNoPendingInput()
          if (typeof atMs !== 'number' || !Number.isInteger(atMs) || atMs < 0 || atMs > draft.durationMs) {
            throw new Error(`atMs must be a whole millisecond between 0 and ${draft.durationMs}`)
          }
          context.scene().seek(atMs)
          context.preview()?.invalidate('cursor')
          return { atMs }
        },
        false
      ),
      tool(
        'play',
        'Ask Scene Studio to build a MOD and play it from the start in the WASM simulator. Acceptance starts the build. Read the preview phase to confirm playback.',
        emptySchema,
        (input) => {
          objectInput(input)
          requireNoPendingInput()
          const accepted = requirePreview().play()
          return { accepted, preview: previewStatus() }
        },
        false
      ),
      tool(
        'stop',
        'Stop the current Scene Studio simulator build or replay.',
        emptySchema,
        (input) => {
          objectInput(input)
          const accepted = requirePreview().stop()
          return { accepted, preview: previewStatus() }
        },
        false
      ),
      tool(
        'export',
        'Read the TypeScript MOD source for the current Scene Studio revision and Host API 9.',
        emptySchema,
        (input) => {
          objectInput(input)
          const { revision, draft } = requireNoPendingInput()
          return { revision, source: exportMod(draft) }
        }
      ),
    ],
    registration
  )
}
