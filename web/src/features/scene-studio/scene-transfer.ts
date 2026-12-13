import { normalizeSceneName, validateSceneRecords } from '../../../editor/project-format.mjs'
import type { NamedScene, VisualProject } from '../project-editor/project-types'
import { type Draft, timelineFor } from './model'

export { normalizeSceneName }

const storageKey = 'stackchan-scene-transfer-v1'

type Edit = { projectId: string; scene: NamedScene }
type Transfer = { kind: 'edit'; edit: Edit } | { kind: 'send'; scene: NamedScene; edit: Edit | null }

type SceneTransferErrorCode =
  'duplicate-name' | 'project-mismatch' | 'scene-changed' | 'missing-transfer' | 'invalid-data' | 'id-conflict'

export class SceneTransferError extends Error {
  readonly name = 'SceneTransferError'
  readonly sceneName?: string

  constructor(
    readonly code: SceneTransferErrorCode,
    message: string,
    options?: ErrorOptions & { sceneName?: string }
  ) {
    super(message, options)
    this.sceneName = options?.sceneName
  }
}

export function validateScenes(scenes: unknown): asserts scenes is NamedScene[] {
  validateSceneRecords(scenes)
  for (const scene of scenes as NamedScene[]) {
    try {
      timelineFor(scene.draft)
    } catch (error) {
      const message = error instanceof Error ? error.message : String(error)
      throw new TypeError(`Scene “${scene.name}” is invalid. ${message}`, { cause: error })
    }
  }
}

function validateEdit(edit: unknown): asserts edit is Edit {
  if (
    !edit ||
    typeof edit !== 'object' ||
    !('projectId' in edit) ||
    typeof edit.projectId !== 'string' ||
    !/^[A-Za-z0-9._-]{8,128}$/.test(edit.projectId) ||
    !('scene' in edit)
  ) {
    throw new TypeError('The scene edit target is invalid.')
  }
  validateScenes([edit.scene])
}

function parseTransfer(transfer: unknown): Transfer {
  if (transfer && typeof transfer === 'object' && 'kind' in transfer && 'edit' in transfer) {
    if (transfer.kind === 'edit') {
      validateEdit(transfer.edit)
      return { kind: 'edit', edit: transfer.edit }
    }
    if (transfer.kind === 'send' && 'scene' in transfer) {
      const scenes: unknown = [transfer.scene]
      validateScenes(scenes)
      if (transfer.edit !== null) validateEdit(transfer.edit)
      const [scene] = scenes
      if (transfer.edit && scene.id !== transfer.edit.scene.id) {
        throw new TypeError('The staged scene ID differs from the scene being edited.')
      }
      return { kind: 'send', scene, edit: transfer.edit }
    }
  }
  throw new TypeError('The staged scene has an invalid format.')
}

function readTransfer(): Transfer | null {
  const raw = sessionStorage.getItem(storageKey)
  if (raw === null) return null
  try {
    return parseTransfer(JSON.parse(raw))
  } catch (error) {
    throw new SceneTransferError('invalid-data', 'The staged scene could not be read.', { cause: error })
  }
}

function stage(transfer: Transfer): void {
  sessionStorage.setItem(storageKey, JSON.stringify(transfer))
}

export function stageEdit(projectId: string, scene: NamedScene): void {
  const edit = { projectId, scene }
  validateEdit(edit)
  stage({ kind: 'edit', edit })
}

export function readEdit(): Edit | null {
  return readTransfer()?.edit ?? null
}

export function readSend(): { name: string; draft: Draft; edit: Edit | null } | null {
  const transfer = readTransfer()
  if (transfer?.kind !== 'send') return null
  const { scene, edit } = transfer
  return { name: scene.name, draft: scene.draft, edit }
}

export function stageSend(name: string, draft: Draft, edit: Edit | null): void {
  if (edit !== null) validateEdit(edit)
  const id =
    edit?.scene.id ??
    globalThis.crypto?.randomUUID?.() ??
    `scene-${Date.now().toString(36)}-${Math.random().toString(36).slice(2)}`
  const scene = { id, name: normalizeSceneName(name), draft }
  validateScenes([scene])
  stage({ kind: 'send', scene, edit })
}

// The scene may have been serialized by a project editor that orders fields differently.
function sceneData(scene: NamedScene): string {
  return JSON.stringify(scene, (_key, value) =>
    value && typeof value === 'object' && !Array.isArray(value)
      ? Object.fromEntries(
          Object.keys(value)
            .sort()
            .map((key) => [key, value[key]])
        )
      : value
  )
}

export function applySend(project: VisualProject): { scene: NamedScene; scenes: NamedScene[]; isNew: boolean } {
  const transfer = readTransfer()
  if (transfer?.kind !== 'send') {
    throw new SceneTransferError('missing-transfer', 'There is no scene waiting to be added to the project.')
  }
  const { scene, edit } = transfer
  if (edit && project.id !== edit.projectId) {
    throw new SceneTransferError('project-mismatch', 'Open the project this scene came from and try again.')
  }

  const scenes = project.scenes ?? []
  validateScenes(scenes)
  const current = scenes.find((candidate) => candidate.id === scene.id)
  // A retry after saving must not create a second scene or a second playback block.
  if (current && sceneData(current) === sceneData(scene)) return { scene: current, scenes, isNew: false }

  if (edit && (!current || sceneData(current) !== sceneData(edit.scene))) {
    throw new SceneTransferError(
      'scene-changed',
      'The original scene has changed or been removed. Reopen it in Scene Studio to edit the latest version.'
    )
  }
  if (!edit && current) {
    throw new SceneTransferError(
      'id-conflict',
      'A scene with this ID already exists. Send the scene from Scene Studio again.'
    )
  }
  if (scenes.some((candidate) => candidate.id !== scene.id && candidate.name === scene.name)) {
    throw new SceneTransferError('duplicate-name', `A scene named “${scene.name}” already exists in this project.`, {
      sceneName: scene.name,
    })
  }

  const next = edit ? scenes.map((candidate) => (candidate.id === scene.id ? scene : candidate)) : [...scenes, scene]
  return { scene, scenes: next, isNew: edit === null }
}

export function clearTransfer(applied?: NamedScene): void {
  if (applied) {
    const transfer = readTransfer()
    if (transfer?.kind !== 'send' || sceneData(transfer.scene) !== sceneData(applied)) return
  }
  sessionStorage.removeItem(storageKey)
}
