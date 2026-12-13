import { normalizeSceneName, validateSceneRecords } from '../../../editor/project-format.mjs'
import {
  contentSignature,
  isSceneDraftRef,
  readSceneDraft,
  removeSceneDraft,
  type SceneDraftRef,
} from '../../services/scene-draft-storage'
import type { NamedScene, VisualProject } from '../project-editor/project-types'
import { type Draft, timelineFor } from './model'

export { normalizeSceneName }

const storageKey = 'stackchan-scene-transfer-v1'

type Edit = { projectId: string; scene: NamedScene }
type SendOptions = { projectId?: string; source?: SceneDraftRef }
type Transfer =
  | { kind: 'edit'; edit: Edit }
  | { kind: 'new'; projectId: string }
  | ({ kind: 'send'; scene: NamedScene; edit: Edit | null } & SendOptions)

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

function validProjectId(id: unknown): id is string {
  return typeof id === 'string' && /^[A-Za-z0-9._-]{8,128}$/.test(id)
}

function validateEdit(edit: unknown): asserts edit is Edit {
  if (
    !edit ||
    typeof edit !== 'object' ||
    !('projectId' in edit) ||
    !validProjectId(edit.projectId) ||
    !('scene' in edit)
  ) {
    throw new TypeError('The scene edit target is invalid.')
  }
  validateScenes([edit.scene])
}

function parseTransfer(transfer: unknown): Transfer {
  if (transfer && typeof transfer === 'object' && 'kind' in transfer) {
    if (transfer.kind === 'new' && 'projectId' in transfer && validProjectId(transfer.projectId)) {
      return { kind: 'new', projectId: transfer.projectId }
    }
    if (transfer.kind === 'edit' && 'edit' in transfer) {
      validateEdit(transfer.edit)
      return { kind: 'edit', edit: transfer.edit }
    }
    if (transfer.kind === 'send' && 'scene' in transfer && 'edit' in transfer) {
      const scenes: unknown = [transfer.scene]
      validateScenes(scenes)
      if (transfer.edit !== null) validateEdit(transfer.edit)
      const [scene] = scenes
      if (transfer.edit && scene.id !== transfer.edit.scene.id) {
        throw new TypeError('The staged scene ID differs from the scene being edited.')
      }
      const options = {
        projectId: 'projectId' in transfer ? transfer.projectId : undefined,
        source: 'source' in transfer ? transfer.source : undefined,
      }
      validateSendOptions(options, transfer.edit)
      return { kind: 'send', scene, edit: transfer.edit, ...options }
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
  const transfer = readTransfer()
  return transfer && transfer.kind !== 'new' ? transfer.edit : null
}

export function stageNew(projectId: string): void {
  if (!validProjectId(projectId)) throw new TypeError('The destination project is invalid.')
  stage({ kind: 'new', projectId })
}

export function readNew(): string | null {
  const transfer = readTransfer()
  return transfer?.kind === 'new' ? transfer.projectId : null
}

export function readSend(): ({ name: string; draft: Draft; edit: Edit | null } & SendOptions) | null {
  const transfer = readTransfer()
  if (transfer?.kind !== 'send') return null
  const { scene, edit, projectId, source } = transfer
  return { name: scene.name, draft: scene.draft, edit, ...(projectId && { projectId }), ...(source && { source }) }
}

function validateSendOptions(
  options: { projectId: unknown; source: unknown },
  edit: Edit | null
): asserts options is { projectId: string | undefined; source: SceneDraftRef | undefined } {
  if (
    options.projectId !== undefined &&
    (!validProjectId(options.projectId) || (edit && options.projectId !== edit.projectId))
  ) {
    throw new TypeError('The destination project is invalid.')
  }
  if (
    options.source !== undefined &&
    (!isSceneDraftRef(options.source) ||
      (options.source.scope.kind !== 'sample' &&
        options.source.scope.projectId !== (edit?.projectId ?? options.projectId)) ||
      (edit && options.source.scope.kind === 'project' && options.source.scope.sceneId !== edit.scene.id))
  ) {
    throw new TypeError('The Studio draft reference is invalid.')
  }
}

export function stageSend(name: string, draft: Draft, edit: Edit | null, options: SendOptions = {}): void {
  if (edit !== null) validateEdit(edit)
  validateSendOptions({ projectId: options.projectId, source: options.source }, edit)
  const id =
    edit?.scene.id ??
    globalThis.crypto?.randomUUID?.() ??
    `scene-${Date.now().toString(36)}-${Math.random().toString(36).slice(2)}`
  const scene = { id, name: normalizeSceneName(name), draft }
  validateScenes([scene])
  stage({ kind: 'send', scene, edit, ...options })
}

export function applySend(project: VisualProject): { scene: NamedScene; scenes: NamedScene[]; isNew: boolean } {
  const transfer = readTransfer()
  if (transfer?.kind !== 'send') {
    throw new SceneTransferError('missing-transfer', 'There is no scene waiting to be added to the project.')
  }
  const { scene, edit } = transfer
  const projectId = edit?.projectId ?? transfer.projectId
  if (projectId && project.id !== projectId) {
    throw new SceneTransferError('project-mismatch', 'Open the project this scene came from and try again.')
  }

  const scenes = project.scenes ?? []
  validateScenes(scenes)
  const current = scenes.find((candidate) => candidate.id === scene.id)
  // A retry after saving must not create a second scene or a second playback block.
  if (current && contentSignature(current) === contentSignature(scene)) return { scene: current, scenes, isNew: false }

  if (edit && (!current || contentSignature(current) !== contentSignature(edit.scene))) {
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
    if (transfer?.kind !== 'send' || contentSignature(transfer.scene) !== contentSignature(applied)) return
    if (transfer.source) {
      try {
        const record = readSceneDraft(transfer.source)
        if (
          record &&
          normalizeSceneName(record.contents.name) === applied.name &&
          contentSignature(record.contents.draft) === contentSignature(applied.draft) &&
          record.contents.timeDraft === null &&
          record.contents.durationDraft === null
        ) {
          removeSceneDraft(record)
        }
      } catch {
        // Recovery storage may be unavailable independently of the confirmed project save.
      }
    }
  }
  sessionStorage.removeItem(storageKey)
}
