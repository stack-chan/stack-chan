import type { Draft } from '../domain/scene/model'
import { type Selection, isTrack } from '../domain/scene/scene-commands'
import { timelineFor } from '../domain/scene/timeline'

export type SceneDraftScope =
  | { kind: 'sample'; sampleId: string }
  | { kind: 'project'; projectId: string; sceneId: string }
  | { kind: 'new'; projectId: string }

export type SceneDraftOrigin = { name: string; draft: Draft }
export type SceneDraftRef = { scope: SceneDraftScope; id: string }
export type SceneDraftContents = SceneDraftOrigin & {
  selection: Selection
  cursorMs: number
  timeDraft: string | null
  durationDraft: string | null
}
export type SceneDraftRecord = SceneDraftRef & {
  updatedAt: number
  original: SceneDraftOrigin
  contents: SceneDraftContents
}

export const draftStoragePrefix = 'stackchan-scene-draft-v1:'

function prefix(scope: SceneDraftScope): string {
  switch (scope.kind) {
    case 'sample':
      return `${draftStoragePrefix}sample:${encodeURIComponent(scope.sampleId)}:`
    case 'project':
      return `${draftStoragePrefix}project:${encodeURIComponent(scope.projectId)}:${encodeURIComponent(scope.sceneId)}:`
    case 'new':
      return `${draftStoragePrefix}new:${encodeURIComponent(scope.projectId)}:`
  }
}

function key(ref: SceneDraftRef): string {
  return `${prefix(ref.scope)}${ref.id}`
}

// Persisted objects from the Block Editor and Studio may have different field ordering.
export function contentSignature(value: unknown): string {
  return JSON.stringify(value, (_key, item) =>
    item && typeof item === 'object' && !Array.isArray(item)
      ? Object.fromEntries(
          Object.keys(item)
            .sort()
            .map((field) => [field, item[field]])
        )
      : item
  )
}

function object(value: unknown): value is Record<string, unknown> {
  return value !== null && typeof value === 'object' && !Array.isArray(value)
}

function identifier(value: unknown): value is string {
  return typeof value === 'string' && /^[A-Za-z0-9._-]{1,128}$/.test(value)
}

export function isSceneDraftRef(value: unknown): value is SceneDraftRef & Record<string, unknown> {
  if (!object(value) || !identifier(value.id) || !object(value.scope)) return false
  const { scope } = value
  if (scope.kind === 'sample') return identifier(scope.sampleId)
  if (scope.kind === 'new') return identifier(scope.projectId)
  return scope.kind === 'project' && identifier(scope.projectId) && identifier(scope.sceneId)
}

function validOrigin(value: unknown): value is SceneDraftOrigin & Record<string, unknown> {
  if (!object(value) || typeof value.name !== 'string' || !object(value.draft)) return false
  if (
    Object.keys(value.draft).length !== 2 ||
    !Object.hasOwn(value.draft, 'durationMs') ||
    !Object.hasOwn(value.draft, 'cues')
  )
    return false
  try {
    timelineFor(value.draft as Draft)
    return true
  } catch {
    return false
  }
}

function validSelection(value: unknown, draft: Draft): value is Selection {
  if (!object(value)) return false
  if (value.kind === 'track') return isTrack(value.track)
  const cue = draft.cues.find(({ atMs }) => atMs === value.atMs)
  return (
    !!cue &&
    (value.kind === 'group' || (value.kind === 'key' && isTrack(value.track) && cue[value.track] !== undefined))
  )
}

function validContents(value: unknown): value is SceneDraftContents {
  if (!validOrigin(value) || !validSelection(value.selection, value.draft)) return false
  return (
    typeof value.cursorMs === 'number' &&
    Number.isInteger(value.cursorMs) &&
    value.cursorMs >= 0 &&
    value.cursorMs <= value.draft.durationMs &&
    (value.timeDraft === null || (typeof value.timeDraft === 'string' && value.selection.kind !== 'track')) &&
    (value.durationDraft === null || typeof value.durationDraft === 'string')
  )
}

function parseRecord(raw: string | null, expectedKey: string): SceneDraftRecord | null {
  if (raw === null) return null
  try {
    const value: unknown = JSON.parse(raw)
    if (!object(value) || !isSceneDraftRef(value) || key(value) !== expectedKey) return null
    if (typeof value.updatedAt !== 'number' || Number.isNaN(new Date(value.updatedAt).getTime())) return null
    return validOrigin(value.original) && validContents(value.contents)
      ? {
          id: value.id,
          scope: value.scope,
          updatedAt: value.updatedAt,
          original: value.original,
          contents: value.contents,
        }
      : null
  } catch {
    return null
  }
}

export function readSceneDraft(ref: SceneDraftRef): SceneDraftRecord | null {
  const recordKey = key(ref)
  return parseRecord(localStorage.getItem(recordKey), recordKey)
}

export function listSceneDrafts(scope: SceneDraftScope): SceneDraftRecord[] {
  const scopePrefix = prefix(scope)
  const records: SceneDraftRecord[] = []
  for (let index = 0; index < localStorage.length; index++) {
    const recordKey = localStorage.key(index)
    if (!recordKey?.startsWith(scopePrefix)) continue
    const record = parseRecord(localStorage.getItem(recordKey), recordKey)
    if (record) records.push(record)
  }
  return records.sort((left, right) => right.updatedAt - left.updatedAt || right.id.localeCompare(left.id))
}

export function removeSceneDraft(ref: SceneDraftRef): void {
  localStorage.removeItem(key(ref))
}

export function saveSceneDraft(
  scope: SceneDraftScope,
  original: SceneDraftOrigin,
  contents: SceneDraftContents,
  previous: SceneDraftRecord | null
): SceneDraftRecord {
  if (
    previous &&
    prefix(previous.scope) === prefix(scope) &&
    contentSignature(previous.original) === contentSignature(original) &&
    contentSignature(previous.contents) === contentSignature(contents) &&
    readSceneDraft(previous)
  ) {
    return previous
  }
  // New keys are immutable. A save or discard in another tab can only remove the revision it observed.
  const id = globalThis.crypto?.randomUUID?.() ?? `${Date.now().toString(36)}-${Math.random().toString(36).slice(2)}`
  const record = { scope, id, updatedAt: Date.now(), original, contents }
  localStorage.setItem(key(record), JSON.stringify(record))
  if (previous) removeSceneDraft(previous)
  return record
}
