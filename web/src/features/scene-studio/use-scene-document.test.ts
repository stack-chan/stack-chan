import { act, renderHook } from '@testing-library/react'
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest'

import { listSceneDrafts } from '@/services/scene-draft-storage'
import type { VisualProject } from '../project-editor/project-types'
import { moveCue, sample } from './model'
import { applySend, clearTransfer, readSend, stageNew } from './scene-transfer'
import { readStudioScene, useSceneDocument, type ReceivedScene } from './use-scene-document'

const group = (atMs: number) => ({ kind: 'group', atMs }) as const
const expression = (atMs: number) => ({ kind: 'key', track: 'expression', atMs }) as const
const reading = { kind: 'sample', sampleId: 'reading' } as const
const projectId = 'project-reading'
const original = { id: 'scene-reading', name: 'Reading', draft: sample }
const edit = { projectId, scene: original }

function project(id = projectId, scenes = [original]): VisualProject {
  return {
    format: 'tech.stackchan.visual-project',
    version: 1,
    id,
    name: 'My MOD',
    target: 'm5stackchan-cores3',
    workspace: {},
    assets: [],
    scenes,
    settings: { educationalProfile: false, embedAssets: false, faceAsset: null },
    createdAt: '2026-01-01T00:00:00Z',
    updatedAt: '2026-01-01T00:00:00Z',
  }
}

beforeEach(() => {
  localStorage.clear()
  sessionStorage.clear()
  window.history.replaceState(null, '', '/scene-studio/')
})

afterEach(() => vi.restoreAllMocks())

describe('Scene Studio document', () => {
  it('commits the previous key when selecting another, and undo and redo restore the moved key selection', () => {
    const { result } = renderHook(() => useSceneDocument(null))
    act(() => {
      result.current.select(group(2000))
      result.current.setTimeDraft('2500')
      expect(result.current.select(expression(4000))).toBe(true)
    })
    expect(result.current.draft).toEqual(moveCue(sample, 2000, 2500))
    expect(result.current.selection).toEqual(expression(4000))
    act(() => {
      expect(result.current.undo()).toBe(true)
    })
    expect(result.current.draft).toEqual(sample)
    expect(result.current.selection).toEqual(group(2000))
    expect(result.current.cursor).toBe(2000)
    act(() => {
      expect(result.current.redo()).toBe(true)
    })
    expect(result.current.draft.cues[1].atMs).toBe(2500)
    expect(result.current.selection).toEqual(expression(4000))
  })

  it('blocks a colliding move across selection, sample switch, and send, then cancels it explicitly', () => {
    const { result } = renderHook(() => useSceneDocument(null))
    act(() => {
      result.current.setName('Reading')
      result.current.select(group(2000))
      result.current.setTimeDraft('4000')
      expect(result.current.select(group(0))).toBe(false)
      expect(result.current.changeSample('heart')).toBe(false)
      expect(result.current.sendScene(false)).toEqual({ ok: false, reason: 'pending' })
    })
    expect(result.current.keyError).toBe('collision')
    expect(result.current.pendingValid).toBe(false)
    expect(result.current.selection).toEqual(group(2000))
    expect(result.current.timeValue).toBe('4000')
    expect(result.current.draft).toEqual(sample)
    expect(readSend()).toBeNull()
    act(() => {
      result.current.cancelPending('time')
      expect(result.current.select(group(0))).toBe(true)
    })
    expect(result.current.timeValue).toBe('0')
    expect(result.current.keyError).toBeNull()
  })

  it('validates a moved last group and shorter duration together and restores both with one undo', () => {
    const { result } = renderHook(() => useSceneDocument(null))
    act(() => {
      result.current.select(group(4000))
      result.current.setTimeDraft('2500')
      result.current.setDurationDraft('3000')
      expect(result.current.commitPending()?.draft.durationMs).toBe(3000)
    })
    expect(result.current.draft.cues.map((cue) => cue.atMs)).toEqual([0, 2000, 2500])
    act(() => {
      result.current.undo()
    })
    expect(result.current.draft).toEqual(sample)
    expect(result.current.selection).toEqual(group(4000))
  })

  it('keeps sample histories independent and coalesces name edits until the next action', () => {
    const { result } = renderHook(() => useSceneDocument(null))
    act(() => {
      result.current.setName('R')
      result.current.setName('Re')
      result.current.setName('Reading')
      result.current.select(group(2000))
      result.current.setTimeDraft('2500')
      expect(result.current.changeSample('heart')).toBe(true)
    })
    expect(result.current.name).toBe('')
    expect(result.current.canUndo).toBe(false)
    act(() => {
      result.current.changeSample('reading')
    })
    expect(result.current.name).toBe('Reading')
    expect(result.current.selection).toEqual(group(2500))
    act(() => {
      result.current.undo()
    })
    expect(result.current.draft).toEqual(sample)
    expect(result.current.name).toBe('Reading')
    act(() => {
      result.current.undo()
    })
    expect(result.current.name).toBe('')
    expect(result.current.canUndo).toBe(false)
  })

  it('restores raw in-progress input only after explicit choice and replaces the older draft on save', () => {
    const first = renderHook(() => useSceneDocument(null))
    act(() => {
      first.result.current.setName('Reading')
      first.result.current.select(group(2000))
      first.result.current.setTimeDraft('4000')
    })
    expect(listSceneDrafts(reading)).toHaveLength(1)
    first.unmount()
    const { result } = renderHook(() => useSceneDocument(null))
    expect(result.current.name).toBe('')
    expect(result.current.availableDrafts).toHaveLength(1)
    const [{ id }] = result.current.availableDrafts
    act(() => {
      expect(result.current.restoreDraft(id)).toBe(true)
    })
    expect(result.current.selection).toEqual(group(2000))
    expect(result.current.timeValue).toBe('4000')
    expect(result.current.pendingValid).toBe(false)
    act(() => {
      result.current.setTimeDraft('2500')
      expect(result.current.saveDraft()).toBe(true)
    })
    expect(result.current.availableDrafts).toEqual([])
    expect(listSceneDrafts(reading)).toEqual([
      expect.objectContaining({
        contents: expect.objectContaining({ name: 'Reading', draft: moveCue(sample, 2000, 2500), timeDraft: null }),
      }),
    ])
  })

  it('keeps concurrent local drafts, preserving failed sends and newer edits during cleanup', () => {
    const left = renderHook(() => useSceneDocument(null))
    const right = renderHook(() => useSceneDocument(null))
    act(() => {
      left.result.current.setName('Reading')
      right.result.current.setName('Other tab')
      window.dispatchEvent(new StorageEvent('storage'))
    })
    expect(left.result.current.name).toBe('Reading')
    expect(right.result.current.name).toBe('Other tab')
    expect(left.result.current.availableDrafts.map(({ name }) => name)).toEqual(['Other tab'])
    expect(listSceneDrafts(reading)).toHaveLength(2)
    act(() => {
      expect(left.result.current.sendScene(false)).toEqual({ ok: true })
    })
    expect(() => applySend(project(projectId, [{ ...original, name: 'Reading' }]))).toThrow()
    expect(listSceneDrafts(reading)).toHaveLength(2)
    const applied = applySend(project(projectId, []))
    act(() => {
      left.result.current.setName('Newer left revision')
    })
    clearTransfer(applied.scene)
    expect(readSend()).toBeNull()
    expect(
      listSceneDrafts(reading)
        .map(({ contents }) => contents.name)
        .sort()
    ).toEqual(['Newer left revision', 'Other tab'])
    act(() => {
      expect(left.result.current.sendScene(false)).toEqual({ ok: true })
    })
    clearTransfer(applySend(project(projectId, [])).scene)
    expect(listSceneDrafts(reading).map(({ contents }) => contents.name)).toEqual(['Other tab'])
  })

  it('keeps a stale revision available as a fresh scene without replacing the original', () => {
    const received: ReceivedScene = { mode: 'edit', name: original.name, draft: original.draft, edit }
    const older = renderHook(() => useSceneDocument(received))
    act(() => {
      older.result.current.setName('Saved copy')
    })
    older.unmount()
    const revised = { ...original, draft: moveCue(sample, 2000, 2500) }
    const latest = { ...received, draft: revised.draft, edit: { projectId, scene: revised } }
    const { result } = renderHook(() => useSceneDocument(latest))
    expect(result.current.draft).toEqual(revised.draft)
    expect(result.current.availableDrafts).toEqual([expect.objectContaining({ stale: true })])
    const [{ id }] = result.current.availableDrafts
    act(() => {
      expect(result.current.restoreDraft(id)).toBe(false)
      expect(result.current.recoverDraftAsNew(id)).toBe(true)
    })
    expect(result.current.recoveredAsNew).toBe(true)
    expect(result.current.canUpdateOriginal).toBe(false)
    expect(result.current.draft).toEqual(sample)
    act(() => {
      expect(result.current.sendScene(false)).toEqual({ ok: true })
    })
    const applied = applySend(project(projectId, [revised]))
    expect(applied.isNew).toBe(true)
    expect(applied.scene.id).not.toBe(revised.id)
    expect(applied.scenes).toEqual([revised, expect.objectContaining({ name: 'Saved copy', draft: sample })])
  })

  it('preserves both stored drafts when another one is restored within the editor', () => {
    const first = renderHook(() => useSceneDocument(null))
    act(() => {
      first.result.current.setName('Draft A')
    })
    first.unmount()
    const { result } = renderHook(() => useSceneDocument(null))
    const [{ id }] = result.current.availableDrafts
    act(() => {
      result.current.setName('Draft B')
      expect(result.current.restoreDraft(id)).toBe(true)
      expect(result.current.undo()).toBe(false)
      expect(result.current.redo()).toBe(false)
    })
    expect(result.current.name).toBe('Draft A')
    expect(result.current.availableDrafts.map(({ name }) => name)).toEqual(['Draft B'])
    expect(
      listSceneDrafts(reading)
        .map(({ contents }) => contents.name)
        .sort()
    ).toEqual(['Draft A', 'Draft B'])
  })

  it('keeps unsaved current work in place if storage prevents saving before a restore', () => {
    const first = renderHook(() => useSceneDocument(null))
    act(() => {
      first.result.current.setName('Earlier draft')
    })
    first.unmount()
    const { result } = renderHook(() => useSceneDocument(null))
    const [{ id }] = result.current.availableDrafts
    vi.spyOn(Storage.prototype, 'setItem').mockImplementation(() => {
      throw new Error('Storage full')
    })
    act(() => {
      result.current.setName('Unsaved current work')
      expect(result.current.restoreDraft(id)).toBe(false)
    })
    expect(result.current.name).toBe('Unsaved current work')
    expect(result.current.isDirty).toBe(true)
    expect(listSceneDrafts(reading).map(({ contents }) => contents.name)).toEqual(['Earlier draft'])
    expect(window.dispatchEvent(new Event('beforeunload', { cancelable: true }))).toBe(false)
  })

  it('marks active and cached drafts unsaved when another tab edits their stored revision', () => {
    const first = renderHook(() => useSceneDocument(null))
    act(() => {
      first.result.current.setName('Reading draft')
    })
    const second = renderHook(() => useSceneDocument(null))
    const [{ id }] = second.result.current.availableDrafts
    act(() => {
      second.result.current.restoreDraft(id)
      second.result.current.setName('Other tab update')
      window.dispatchEvent(new StorageEvent('storage'))
    })
    expect(first.result.current.name).toBe('Reading draft')
    expect(first.result.current.isDirty).toBe(true)
    expect(first.result.current.draftStatus).toBe('idle')
    act(() => {
      first.result.current.saveDraft()
      first.result.current.changeSample('heart')
    })
    const third = renderHook(() => useSceneDocument(null))
    const alternative = third.result.current.availableDrafts.find(({ name }) => name === 'Reading draft')!
    act(() => {
      third.result.current.restoreDraft(alternative.id)
      third.result.current.setName('Cached tab update')
      window.dispatchEvent(new StorageEvent('storage'))
      first.result.current.changeSample('reading')
    })
    expect(first.result.current.name).toBe('Reading draft')
    expect(first.result.current.isDirty).toBe(true)
    expect(window.dispatchEvent(new Event('beforeunload', { cancelable: true }))).toBe(false)
  })

  it('autosaves live pose values, coalesces an interaction and allows exact rollback', () => {
    const { result, unmount } = renderHook(() => useSceneDocument(null))
    const pose = { kind: 'key', track: 'neck', atMs: 500 } as const
    act(() => {
      result.current.changeSample('scene')
    })
    const original = result.current.draft.cues[1].neck!
    act(() => {
      result.current.select(pose)
      result.current.editValue('neck', 500, { ...original, yaw: 0.2 }, false)
      result.current.editValue('neck', 500, { ...original, yaw: 0.5 }, true)
      result.current.editValue('neck', 500, original, true)
      result.current.finishValueEdit()
    })
    expect(result.current.canUndo).toBe(false)
    expect(result.current.selectedCue?.neck).toEqual(original)
    act(() => {
      result.current.editValue('neck', 500, { ...original, yaw: 0.2 }, false)
      result.current.editValue('neck', 500, { ...original, yaw: 0.5 }, true)
      result.current.move(pose, 800)
    })
    expect(result.current.selectedCue?.neck?.yaw).toBe(0.5)
    act(() => {
      result.current.undo()
    })
    expect(result.current.selectedTime).toBe(500)
    expect(result.current.selectedCue?.neck?.yaw).toBe(0.5)
    act(() => {
      result.current.undo()
    })
    expect(result.current.selectedCue?.neck).toEqual(original)
    expect(result.current.canUndo).toBe(false)
    act(() => {
      result.current.redo()
    })
    unmount()
    expect(listSceneDrafts({ kind: 'sample', sampleId: 'scene' })[0].contents.draft.cues[1].neck?.yaw).toBe(0.5)
  })

  it('keeps the pose control identity while a first live change commits the pending time', () => {
    const { result } = renderHook(() => useSceneDocument(null))
    act(() => {
      result.current.changeSample('scene')
    })
    act(() => {
      result.current.select({ kind: 'key', track: 'neck', atMs: 500 })
    })
    const identity = result.current.selectionIdentity
    const original = result.current.selectedCue!.neck!
    act(() => {
      result.current.setTimeDraft('800')
      result.current.editValue('neck', 500, { ...original, yaw: 0.2 }, false)
    })
    expect(result.current.selectedTime).toBe(800)
    expect(result.current.selectionIdentity).toBe(identity)
    act(() => {
      result.current.editValue('neck', 800, { ...original, yaw: 0.5 }, true)
    })
    expect(result.current.selectedCue?.neck?.yaw).toBe(0.5)
    expect(result.current.selectionIdentity).toBe(identity)
    act(() => {
      result.current.select(group(800))
    })
    expect(result.current.selectionIdentity).not.toBe(identity)
  })

  it('reports failed local saves and retries them without losing changes', () => {
    const { result } = renderHook(() => useSceneDocument(null))
    vi.spyOn(Storage.prototype, 'setItem').mockImplementationOnce(() => {
      throw new Error('Storage full')
    })
    act(() => {
      result.current.setName('Needs save')
    })
    expect(result.current.name).toBe('Needs save')
    expect(result.current.isDirty).toBe(true)
    expect(result.current.draftStatus).toBe('unavailable')
    act(() => {
      expect(result.current.saveDraft()).toBe(true)
    })
    expect(result.current.draftStatus).toBe('saved')
    expect(result.current.isDirty).toBe(false)
    expect(listSceneDrafts(reading)[0].contents.name).toBe('Needs save')
  })

  it('keeps unsaved tool changes separate from the saved draft until the user saves', () => {
    const { result } = renderHook(() => useSceneDocument(null))
    act(() => {
      result.current.setName('Saved scene')
      result.current.finishNameEdit()
    })
    const saved = listSceneDrafts(reading)
    act(() => {
      const { revision } = result.current.readForTools()
      result.current.editForTools(revision, [{ kind: 'rename', name: 'Edited with a tool' }])
    })
    expect(result.current.name).toBe('Edited with a tool')
    expect(result.current.isDirty).toBe(true)
    expect(listSceneDrafts(reading)).toEqual(saved)
    act(() => {
      expect(result.current.saveDraft()).toBe(true)
    })
    expect(result.current.isDirty).toBe(false)
    expect(listSceneDrafts(reading).map(({ contents }) => contents.name)).toEqual(['Edited with a tool'])
  })

  it('starts a neutral scene and retains its intended project through staging', () => {
    stageNew(projectId)
    window.history.replaceState(null, '', '?scene=new')
    const received = readStudioScene()
    expect(received).toEqual({
      mode: 'new',
      name: '',
      draft: { durationMs: 1000, cues: [{ atMs: 0, expression: 'NEUTRAL' }] },
      projectId,
      edit: null,
    })
    if (!received || received === 'missing') throw new Error('Missing new scene')
    const { result } = renderHook(() => useSceneDocument(received))
    act(() => {
      result.current.setName('New scene')
      expect(result.current.sendScene(false)).toEqual({ ok: true })
    })
    expect(() => applySend(project('other-project', []))).toThrow(expect.objectContaining({ code: 'project-mismatch' }))
    expect(applySend(project(projectId, [])).scene.name).toBe('New scene')
  })
})
