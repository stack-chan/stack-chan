import { useEffect, useMemo, useRef, useState } from 'react'

import type { Draft, Track, Values } from '@/domain/scene/model'
import {
  applySceneCommand,
  initialSelection,
  valueForNewKey,
  type DurationError,
  type KeyError,
  type KeySelection,
  type SceneCommand,
  type Selection,
} from '@/domain/scene/scene-commands'
import {
  contentSignature,
  draftStoragePrefix,
  listSceneDrafts,
  readSceneDraft,
  removeSceneDraft,
  saveSceneDraft,
  type SceneDraftContents,
  type SceneDraftOrigin,
  type SceneDraftRecord,
  type SceneDraftRef,
  type SceneDraftScope,
} from '@/services/scene-draft-storage'

import { heartSample, sample, sceneSample } from './model'
import { applySceneEdits, type SceneEditOperation } from './scene-tool-input'
import { normalizeSceneName, readEdit, readNew, readSend, stageSend } from './scene-transfer'

export const samples = [
  { id: 'reading', draft: sample },
  { id: 'scene', draft: sceneSample },
  { id: 'heart', draft: heartSample },
] as const

const blankScene: Draft = { durationMs: 1000, cues: [{ atMs: 0, expression: 'NEUTRAL' }] }
const historyLimit = 100
let nextSelectionIdentity = 0

export type SampleId = (typeof samples)[number]['id']
export type ReceivedScene = SceneDraftOrigin & {
  mode: 'edit' | 'retry' | 'new'
  edit: ReturnType<typeof readEdit>
  projectId?: string
  source?: SceneDraftRef
}

export function readStudioScene(): ReceivedScene | 'missing' | null {
  const mode = new URLSearchParams(window.location.search).get('scene')
  try {
    if (mode === 'retry') {
      const pending = readSend()
      return pending ? { ...pending, mode } : 'missing'
    }
    if (mode === 'edit') {
      const edit = readEdit()
      return edit
        ? { mode, name: edit.scene.name, draft: edit.scene.draft, projectId: edit.projectId, edit }
        : 'missing'
    }
    if (mode === 'new') {
      const projectId = readNew()
      return projectId ? { mode, name: '', draft: blankScene, projectId, edit: null } : 'missing'
    }
    return null
  } catch {
    return 'missing'
  }
}

type Snapshot = SceneDraftOrigin & { selection: Selection; cursorRequest: { atMs: number } }
type ValueEdit = { track: Track; atMs: number; before: Snapshot; past: Snapshot[]; future: Snapshot[] }
type Entry = {
  identity: object
  original: SceneDraftOrigin
  scope: SceneDraftScope | null
  value: Snapshot
  selectionIdentity: number
  past: Snapshot[]
  future: Snapshot[]
  nameEditing: boolean
  valueEditing: ValueEdit | null
  timeDraft: string | null
  durationDraft: string | null
  keyError: KeyError | null
  durationError: DurationError | null
  record: SceneDraftRecord | null
  storageFailed: boolean
}

function startEntry(original: SceneDraftOrigin, scope: SceneDraftScope | null, value = original): Entry {
  return {
    identity: {},
    original,
    scope,
    value: {
      name: value.name,
      draft: value.draft,
      selection: initialSelection(value.draft),
      cursorRequest: { atMs: 0 },
    },
    selectionIdentity: ++nextSelectionIdentity,
    past: [],
    future: [],
    nameEditing: false,
    valueEditing: null,
    timeDraft: null,
    durationDraft: null,
    keyError: null,
    durationError: null,
    record: null,
    storageFailed: false,
  }
}

function startSample(id: SampleId): Entry {
  const draft = samples.find((entry) => entry.id === id)!.draft
  return startEntry({ name: '', draft }, { kind: 'sample', sampleId: id })
}

function startDocument(received: ReceivedScene | null): Entry {
  if (!received) return startSample('reading')
  const target = received.edit
  const original = target ? { name: target.scene.name, draft: target.scene.draft } : { name: '', draft: blankScene }
  const scope =
    received.source?.scope ??
    (target
      ? { kind: 'project', projectId: target.projectId, sceneId: target.scene.id }
      : received.projectId
        ? { kind: 'new', projectId: received.projectId }
        : { kind: 'sample', sampleId: 'retry' })
  let record: SceneDraftRecord | null = null
  if (received.source) {
    try {
      record = readSceneDraft(received.source)
    } catch {
      // Retry still has the staged transfer when local drafts are unavailable.
    }
  }
  return {
    ...startEntry(record?.original ?? original, scope, received),
    record,
  }
}

function recordContents(entry: Entry): SceneDraftContents {
  const { name, draft, selection, cursorRequest } = entry.value
  return {
    name,
    draft,
    selection,
    cursorMs: cursorRequest.atMs,
    timeDraft: entry.timeDraft,
    durationDraft: entry.durationDraft,
  }
}

function sameDraft(left: Draft, right: Draft): boolean {
  return left === right || contentSignature(left) === contentSignature(right)
}

function sameOrigin(left: SceneDraftOrigin, right: SceneDraftOrigin): boolean {
  return left.name === right.name && sameDraft(left.draft, right.draft)
}

function hasChanges(entry: Entry): boolean {
  return entry.timeDraft !== null || entry.durationDraft !== null || !sameOrigin(entry.original, entry.value)
}

function hasUnsavedChanges(entry: Entry): boolean {
  return hasChanges(entry) && (entry.storageFailed || !matchesSavedContent(entry))
}

function matchesSavedContent(entry: Entry): boolean {
  return !!entry.record && sameOrigin(entry.record.contents, entry.value)
}

function hasPendingToolEdits(entry: Entry): boolean {
  return entry.timeDraft !== null || entry.durationDraft !== null || entry.nameEditing || entry.valueEditing !== null
}

function hasUnsavedSamples(cached: Partial<Record<SampleId, Entry>>, activeId: SampleId): boolean {
  return samples.some(({ id }) => {
    const entry = cached[id]
    return id !== activeId && entry !== undefined && hasUnsavedChanges(entry)
  })
}

function reconcileRecord(entry: Entry): Entry {
  if (!entry.record) return entry
  try {
    return readSceneDraft(entry.record) ? entry : { ...entry, record: null }
  } catch {
    return { ...entry, storageFailed: true }
  }
}

function persist(entry: Entry): Entry {
  if (!entry.scope) return entry
  try {
    if (!hasChanges(entry)) {
      if (entry.record) removeSceneDraft(entry.record)
      return { ...entry, record: null, storageFailed: false }
    }
    const record = saveSceneDraft(entry.scope, entry.original, recordContents(entry), entry.record)
    return { ...entry, record, storageFailed: false }
  } catch {
    return { ...entry, storageFailed: true }
  }
}

function withHistory(entry: Entry, value: Snapshot): Entry {
  if (entry.value.name === value.name && entry.value.draft === value.draft) return { ...entry, value }
  return {
    ...entry,
    value,
    past: [...entry.past.slice(-(historyLimit - 1)), entry.value],
    future: [],
    nameEditing: false,
  }
}

function withSelection(value: Snapshot, selection: Selection): Snapshot {
  return {
    ...value,
    selection,
    cursorRequest: selection.kind === 'track' ? value.cursorRequest : { atMs: selection.atMs },
  }
}

function sameSelection(left: Selection, right: Selection): boolean {
  if (left.kind === 'track') return right.kind === 'track' && right.track === left.track
  if (left.kind === 'group') return right.kind === 'group' && right.atMs === left.atMs
  return right.kind === 'key' && right.atMs === left.atMs && right.track === left.track
}

function hasSelection(draft: Draft, selection: Selection): boolean {
  if (selection.kind === 'track') return true
  const cue = draft.cues.find(({ atMs }) => atMs === selection.atMs)
  return !!cue && (selection.kind === 'group' || cue[selection.track] !== undefined)
}

function selectedAfterMove(previous: Selection, current: Selection, target: KeySelection): KeySelection {
  if (previous.kind === 'track' || current.kind === 'track' || target.atMs !== previous.atMs) return target
  if (previous.kind === 'group' || (target.kind === 'key' && previous.track === target.track)) {
    return { ...target, atMs: current.atMs }
  }
  return target
}

type PendingField = 'both' | 'time' | 'duration'
type PendingResult = { ok: boolean; entry: Entry }
const wholeNumber = (value: string) => (/^\d+$/.test(value) ? Number(value) : Number.NaN)

function applyPending(entry: Entry, field: PendingField): PendingResult {
  const { value } = entry
  const editTime = field !== 'duration' && entry.timeDraft !== null && value.selection.kind !== 'track'
  const editDuration = field !== 'time' && entry.durationDraft !== null
  if (!editTime && !editDuration) return { ok: true, entry }
  const durationMs = editDuration ? wholeNumber(entry.durationDraft ?? '') : value.draft.durationMs
  const command: SceneCommand =
    editTime && value.selection.kind !== 'track'
      ? { kind: 'move', source: value.selection, atMs: wholeNumber(entry.timeDraft ?? ''), durationMs }
      : { kind: 'resize', durationMs }
  const result = applySceneCommand(value.draft, command)
  if (!result.ok) {
    return {
      ok: false,
      entry: result.field === 'key' ? { ...entry, keyError: result.error } : { ...entry, durationError: result.error },
    }
  }
  const cursorRequest =
    value.cursorRequest.atMs > result.draft.durationMs ? { atMs: result.draft.durationMs } : value.cursorRequest
  let next = { ...value, draft: result.draft, cursorRequest }
  if (result.selection) next = withSelection(next, result.selection)
  return {
    ok: true,
    entry: withHistory(
      {
        ...entry,
        timeDraft: editTime ? null : entry.timeDraft,
        durationDraft: editDuration ? null : entry.durationDraft,
        keyError: editTime ? null : entry.keyError,
        durationError: editDuration ? null : entry.durationError,
      },
      next
    ),
  }
}

export function useSceneDocument(received: ReceivedScene | null) {
  const [sampleId, setSampleId] = useState<SampleId>('reading')
  const [entry, setEntry] = useState(() => startDocument(received))
  const current = useRef(entry)
  const toolRevision = useRef<string | undefined>(undefined)
  const sampleEdits = useRef<Partial<Record<SampleId, Entry>>>({})
  const handedOff = useRef<Snapshot | null>(null)
  const [recovery, setRecovery] = useState<{ records: SceneDraftRecord[]; unavailable: boolean }>({
    records: [],
    unavailable: false,
  })

  useEffect(() => {
    const scope = entry.scope
    if (!scope) return
    const refresh = () => {
      try {
        setRecovery({ records: listSceneDrafts(scope), unavailable: false })
      } catch {
        setRecovery({ records: [], unavailable: true })
      }
    }
    const onStorage = (event: StorageEvent) => {
      if (event.key !== null && !event.key.startsWith(draftStoragePrefix)) return
      const reconciled = reconcileRecord(current.current)
      if (reconciled !== current.current) {
        current.current = reconciled
        setEntry(reconciled)
      }
      for (const { id } of samples) {
        const cached = sampleEdits.current[id]
        if (cached) sampleEdits.current[id] = reconcileRecord(cached)
      }
      refresh()
    }
    refresh()
    window.addEventListener('storage', onStorage)
    return () => window.removeEventListener('storage', onStorage)
  }, [entry.scope])

  const isDirty = hasUnsavedChanges(entry)
  const hasUnsavedWork = isDirty || hasUnsavedSamples(sampleEdits.current, sampleId)
  useEffect(() => {
    if (!hasUnsavedWork) return
    const preventLoss = (event: BeforeUnloadEvent) => {
      const entry = current.current
      const transferred = handedOff.current === entry.value && entry.timeDraft === null && entry.durationDraft === null
      if (hasUnsavedSamples(sampleEdits.current, sampleId) || (hasUnsavedChanges(entry) && !transferred)) {
        event.preventDefault()
      }
    }
    window.addEventListener('beforeunload', preventLoss)
    return () => window.removeEventListener('beforeunload', preventLoss)
  }, [hasUnsavedWork, sampleId])

  function publish(next: Entry, autosave = false): Entry {
    const saved = autosave ? persist(next) : next
    if (autosave && !saved.storageFailed && next.record && next.record.id !== saved.record?.id) {
      setRecovery((previous) => ({
        ...previous,
        records: previous.records.filter((record) => record.id !== next.record?.id),
      }))
    }
    const before = current.current
    if (
      before.identity !== saved.identity ||
      before.value.name !== saved.value.name ||
      before.value.draft !== saved.value.draft
    ) {
      toolRevision.current = undefined
    }
    current.current = saved
    setEntry(saved)
    return saved
  }

  function prepare(field: PendingField = 'both', continueValueEdit = false): Entry | null {
    const before = current.current
    const prepared = applyPending(before, field)
    const next =
      prepared.entry.nameEditing || (prepared.entry.valueEditing && !continueValueEdit)
        ? {
            ...prepared.entry,
            nameEditing: false,
            valueEditing: continueValueEdit ? prepared.entry.valueEditing : null,
          }
        : prepared.entry
    const saved = next === before ? before : publish(next, prepared.ok)
    return prepared.ok ? saved : null
  }

  function run(draftEntry: Entry, command: SceneCommand, edit?: ValueEdit): boolean {
    const started = applySceneCommand(draftEntry.value.draft, command)
    if (!started.ok) {
      publish(
        started.field === 'key'
          ? { ...draftEntry, keyError: started.error }
          : { ...draftEntry, durationError: started.error }
      )
      return false
    }
    const value = { ...draftEntry.value, draft: started.draft }
    const chosen = started.selection ? withSelection(value, started.selection) : value
    const sameKey = sameSelection(
      draftEntry.value.selection,
      command.kind === 'move' ? command.source : chosen.selection
    )
    const selectionIdentity = sameKey ? draftEntry.selectionIdentity : ++nextSelectionIdentity
    const next = { ...draftEntry, selectionIdentity, keyError: null, durationError: null }
    if (edit) {
      const reverted = sameOrigin(edit.before, chosen)
      publish(
        {
          ...next,
          value: reverted ? { ...chosen, draft: edit.before.draft } : chosen,
          valueEditing: edit,
          past: reverted ? edit.past : [...edit.past.slice(-(historyLimit - 1)), edit.before],
          future: reverted ? edit.future : [],
        },
        true
      )
    } else {
      publish(withHistory(next, chosen), true)
    }
    return true
  }

  function select(target: Selection): boolean {
    const before = current.current.value.selection
    const ready = prepare()
    if (!ready) return false
    const { value } = ready
    const next = target.kind === 'track' ? target : selectedAfterMove(before, value.selection, target)
    const chosen = hasSelection(value.draft, next) ? next : value.selection
    const selectionIdentity = sameSelection(value.selection, chosen) ? ready.selectionIdentity : ++nextSelectionIdentity
    publish({ ...ready, value: withSelection(value, chosen), selectionIdentity, keyError: null })
    return true
  }

  function seek(atMs: number): boolean {
    const ready = prepare()
    if (!ready || !Number.isFinite(atMs)) return false
    const bounded = Math.max(0, Math.min(Math.round(atMs), ready.value.draft.durationMs))
    publish({ ...ready, value: { ...ready.value, cursorRequest: { atMs: bounded } } })
    return true
  }

  function move(source: KeySelection, atMs: number): boolean {
    const before = current.current.value.selection
    const ready = prepare()
    return (
      !!ready && run(ready, { kind: 'move', source: selectedAfterMove(before, ready.value.selection, source), atMs })
    )
  }

  function addKey(track: Track, atMs: number): boolean {
    const ready = prepare()
    return !!ready && run(ready, { kind: 'add', track, atMs, value: valueForNewKey(ready.value.draft, track, atMs) })
  }

  function changeKey(
    kind: 'edit' | 'delete',
    track: Track,
    atMs: number,
    value?: Values[Track],
    continuation?: boolean
  ): boolean {
    const before = current.current.value.selection
    const ready = prepare('both', continuation === true)
    if (!ready) return false
    const target = selectedAfterMove(before, ready.value.selection, { kind: 'key', track, atMs })
    let edit: ValueEdit | undefined
    if (continuation !== undefined) {
      const currentEdit = ready.valueEditing
      edit =
        currentEdit && currentEdit.track === track && currentEdit.atMs === target.atMs
          ? currentEdit
          : { track, atMs: target.atMs, before: ready.value, past: ready.past, future: ready.future }
    }
    return kind === 'delete'
      ? run(ready, { kind, track, atMs: target.atMs })
      : value !== undefined && run(ready, { kind, track, atMs: target.atMs, value }, edit)
  }

  function finishValueEdit(): void {
    const before = current.current
    if (before.valueEditing) publish({ ...before, valueEditing: null })
  }

  function setName(name: string): void {
    finishValueEdit()
    const before = current.current
    if (name === before.value.name) return
    const value = { ...before.value, name }
    const next = before.nameEditing ? { ...before, value } : { ...withHistory(before, value), nameEditing: true }
    publish(next, true)
  }

  function finishNameEdit(): void {
    if (current.current.nameEditing) publish({ ...current.current, nameEditing: false })
  }

  function setTimeDraft(value: string): void {
    finishValueEdit()
    finishNameEdit()
    const before = current.current
    if (before.value.selection.kind === 'track') return
    publish(
      { ...before, timeDraft: value === String(before.value.selection.atMs) ? null : value, keyError: null },
      true
    )
  }

  function setDurationDraft(value: string): void {
    finishValueEdit()
    finishNameEdit()
    const before = current.current
    publish(
      { ...before, durationDraft: value === String(before.value.draft.durationMs) ? null : value, durationError: null },
      true
    )
  }

  function cancelPending(field: PendingField = 'both'): void {
    const before = current.current
    publish(
      {
        ...before,
        ...(field !== 'duration' && { timeDraft: null, keyError: null }),
        ...(field !== 'time' && { durationDraft: null, durationError: null }),
      },
      true
    )
  }

  function changeSample(id: string): boolean {
    const next = samples.find((candidate) => candidate.id === id)
    if (received || !next || next.id === sampleId) return false
    const ready = prepare()
    if (!ready) return false
    sampleEdits.current[sampleId] = ready
    setSampleId(next.id)
    setRecovery({ records: [], unavailable: false })
    publish(sampleEdits.current[next.id] ?? startSample(next.id))
    return true
  }

  function undo(): boolean {
    const ready = prepare()
    const previous = ready?.past.at(-1)
    if (!ready || !previous) return false
    publish(
      {
        ...ready,
        value: previous,
        selectionIdentity: ++nextSelectionIdentity,
        past: ready.past.slice(0, -1),
        future: [ready.value, ...ready.future],
        keyError: null,
        durationError: null,
      },
      true
    )
    return true
  }

  function redo(): boolean {
    const ready = prepare()
    const next = ready?.future[0]
    if (!ready || !next) return false
    publish(
      {
        ...ready,
        value: next,
        selectionIdentity: ++nextSelectionIdentity,
        past: [...ready.past, ready.value],
        future: ready.future.slice(1),
        keyError: null,
        durationError: null,
      },
      true
    )
    return true
  }

  function saveDraft(): boolean {
    const ready = prepare()
    return !!ready && !publish(ready, true).storageFailed
  }

  function restore(id: string, asNew: boolean): boolean {
    const ready = prepare()
    if (!ready?.scope) return false
    try {
      const record = recovery.records.find((candidate) => candidate.id === id)
      const latest = record ? readSceneDraft(record) : null
      if (!latest || (!asNew && !sameOrigin(latest.original, ready.original))) return false
      const working = hasUnsavedChanges(ready) ? publish(ready, true) : ready
      if (hasUnsavedChanges(working)) return false
      const { name, draft, selection, cursorMs, timeDraft, durationDraft } = latest.contents
      const value = { name, draft, selection, cursorRequest: { atMs: cursorMs } }
      if (asNew && ready.scope.kind !== 'sample') {
        const scope = { kind: 'new', projectId: ready.scope.projectId } as const
        const fresh = startEntry({ name: '', draft: blankScene }, scope)
        setRecovery({ records: [], unavailable: false })
        // Write the recovered copy before retiring the old revision. On failure both the loaded copy and the original remain recoverable.
        publish({ ...fresh, value, record: latest, timeDraft, durationDraft }, true)
        return true
      }
      // The previous working draft keeps its own record. A history from it must never overwrite the recovered draft.
      const fresh = startEntry(ready.original, ready.scope)
      setRecovery({ records: listSceneDrafts(ready.scope), unavailable: false })
      publish({ ...fresh, value, record: latest, timeDraft, durationDraft }, asNew)
      return true
    } catch {
      publish({ ...ready, storageFailed: true })
      return false
    }
  }

  function discardDraft(id?: string): boolean {
    const before = current.current
    try {
      if (id !== undefined) {
        const record = recovery.records.find((candidate) => candidate.id === id)
        if (!record) return false
        removeSceneDraft(record)
        setRecovery({ unavailable: false, records: recovery.records.filter((candidate) => candidate.id !== id) })
      } else {
        if (before.record) removeSceneDraft(before.record)
        publish(startEntry(before.original, before.scope))
        setRecovery({
          unavailable: false,
          records: recovery.records.filter((candidate) => candidate.id !== before.record?.id),
        })
      }
      return true
    } catch {
      publish({ ...before, storageFailed: true })
      return false
    }
  }

  function sendScene(asNew: boolean): { ok: true } | { ok: false; reason: 'pending' | 'name' | 'storage' } {
    const ready = prepare()
    if (!ready) return { ok: false, reason: 'pending' }
    let name: string
    try {
      name = normalizeSceneName(ready.value.name)
    } catch {
      return { ok: false, reason: 'name' }
    }
    const saved = publish(ready, true)
    try {
      const edit = asNew || saved.scope?.kind === 'new' ? null : (received?.edit ?? null)
      const projectId = received?.projectId ?? received?.edit?.projectId
      const source =
        !saved.storageFailed && saved.record ? { scope: saved.record.scope, id: saved.record.id } : undefined
      stageSend(name, saved.value.draft, edit, { projectId, source })
      handedOff.current = saved.value
      return { ok: true }
    } catch {
      return { ok: false, reason: 'storage' }
    }
  }

  function readForTools() {
    const live = current.current
    const { value, past, future } = live
    return {
      revision: (toolRevision.current ??= crypto.randomUUID()),
      name: value.name,
      draft: value.draft,
      selection: value.selection,
      cursorMs: value.cursorRequest.atMs,
      pending: hasPendingToolEdits(live),
      canUndo: past.length > 0,
      canRedo: future.length > 0,
    }
  }

  function editForTools(expectedRevision: string, operations: SceneEditOperation[]): boolean {
    const before = current.current
    const live = readForTools()
    if (expectedRevision !== live.revision) throw new Error('Stale revision. Read the current Scene Studio draft.')
    if (live.pending) throw new Error('Finish or cancel the pending Scene Studio input before editing.')
    const { name, draft, selection } = applySceneEdits(before.value, operations)
    const draftChanged = !sameDraft(before.value.draft, draft)
    if (!draftChanged && name === before.value.name) return false
    let next = { ...before.value, name, draft: draftChanged ? draft : before.value.draft }
    if (next.cursorRequest.atMs > draft.durationMs) next.cursorRequest = { atMs: draft.durationMs }
    if (draftChanged && selection) next = withSelection(next, selection)
    else if (!hasSelection(draft, next.selection)) next = withSelection(next, initialSelection(draft))
    const selectionIdentity = sameSelection(before.value.selection, next.selection)
      ? before.selectionIdentity
      : ++nextSelectionIdentity
    publish(withHistory({ ...before, selectionIdentity, keyError: null, durationError: null }, next))
    return draftChanged
  }

  const { name, draft, selection, cursorRequest } = entry.value
  const selectedTime = selection.kind === 'track' ? null : selection.atMs
  const selectedTrack = selection.kind === 'group' ? null : selection.track
  const changed = hasChanges(entry)
  const hasUnappliedDraft = entry.timeDraft !== null || entry.durationDraft !== null
  const pendingValid = useMemo(() => applyPending(entry, 'both').ok, [entry])
  const recoveredAsNew = entry.scope?.kind === 'new' && !!received?.edit
  return {
    sampleId,
    name,
    draft,
    selection,
    selectionIdentity: entry.selectionIdentity,
    cursorRequest,
    cursor: cursorRequest.atMs,
    selectedTime,
    selectedTrack,
    selectedCue: draft.cues.find(({ atMs }) => atMs === selectedTime),
    keyCount: draft.cues.reduce((sum, cue) => sum + Object.keys(cue).length - 1, 0),
    timeValue: entry.timeDraft ?? String(selectedTime ?? cursorRequest.atMs),
    durationValue: entry.durationDraft ?? String(draft.durationMs),
    hasTimeDraft: entry.timeDraft !== null,
    hasDurationDraft: entry.durationDraft !== null,
    hasUnappliedDraft,
    pendingValid,
    keyError: entry.keyError,
    durationError: entry.durationError,
    canUndo: entry.past.length > 0 || (hasUnappliedDraft && pendingValid),
    canRedo: entry.future.length > 0 && !hasUnappliedDraft,
    canUpdateOriginal: !!received?.edit && entry.scope?.kind !== 'new',
    recoveredAsNew,
    hasLocalChanges: changed,
    isDirty,
    draftStatus:
      entry.storageFailed || recovery.unavailable
        ? ('unavailable' as const)
        : matchesSavedContent(entry)
          ? ('saved' as const)
          : ('idle' as const),
    availableDrafts: recovery.records
      .filter((candidate) => candidate.id !== entry.record?.id)
      .map((record) => ({
        id: record.id,
        name: record.contents.name,
        updatedAt: record.updatedAt,
        stale: !sameOrigin(record.original, entry.original),
      })),
    setName,
    finishNameEdit,
    setTimeDraft,
    setDurationDraft,
    cancelPending,
    applyTime: () => prepare('time') !== null,
    applyDuration: () => prepare('duration') !== null,
    commitPending: () => prepare()?.value ?? null,
    readForTools,
    editForTools,
    select,
    seek,
    move,
    addKey,
    editValue: (track: Track, atMs: number, value: Values[Track], continuation?: boolean) =>
      changeKey('edit', track, atMs, value, continuation),
    finishValueEdit,
    removeKey: (track: Track, atMs: number) => changeKey('delete', track, atMs),
    changeSample,
    undo,
    redo,
    saveDraft,
    restoreDraft: (id: string) => restore(id, false),
    recoverDraftAsNew: (id: string) => restore(id, true),
    discardDraft,
    sendScene,
  }
}
