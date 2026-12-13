import { beforeEach, describe, expect, it } from 'vitest'

import { createVisualProject, parseVisualProject, serializeVisualProject } from '../../../editor/project-format.mjs'
import type { NamedScene, VisualProject } from '../project-editor/project-types'
import { type Draft, moveCue, sample } from './model'
import {
  applySend,
  clearTransfer,
  readEdit,
  readSend,
  SceneTransferError,
  stageEdit,
  stageSend,
  validateScenes,
} from './scene-transfer'

const original: NamedScene = { id: 'greeting', name: '挨拶', draft: sample }
const revised = moveCue(sample, 2000, 2500)
const makeVisualProject = createVisualProject as unknown as (
  options: Pick<VisualProject, 'id' | 'workspace' | 'scenes'>
) => VisualProject

function project(...scenes: NamedScene[]): VisualProject {
  return makeVisualProject({ id: 'project-1', workspace: {}, scenes })
}

beforeEach(() => sessionStorage.clear())

describe('Studio and Block Editor scene transfer', () => {
  it('adds a named scene once, persists the authored draft, and clears after saving', () => {
    expect(() => applySend(project())).toThrow(SceneTransferError)
    expect(() => applySend(project())).toThrow(expect.objectContaining({ code: 'missing-transfer' }))
    stageSend('  読書  ', revised, null)
    const pending = applySend(project())
    expect(pending).toEqual({
      scene: { id: expect.any(String), name: '読書', draft: revised },
      scenes: [pending.scene],
      isNew: true,
    })

    const saved = parseVisualProject(serializeVisualProject({ ...project(), scenes: pending.scenes })) as VisualProject
    expect(applySend(saved)).toEqual({ ...pending, isNew: false })
    clearTransfer(pending.scene)
    expect(readSend()).toBeNull()
  })

  it('edits and renames the existing ID and recognizes a save interrupted before cleanup', () => {
    stageEdit('project-1', original)
    const edit = readEdit()
    expect(edit).toEqual({ projectId: 'project-1', scene: original })
    expect(readSend()).toBeNull()
    stageSend('読書', revised, edit)
    const existing = [{ draft: original.draft, name: original.name, id: original.id }]
    const updated = applySend(project(...existing))
    expect(updated.scene).toEqual({ id: original.id, name: '読書', draft: revised })
    expect(updated.isNew).toBe(false)
    expect(applySend(project(...updated.scenes))).toEqual(updated)
  })

  it('keeps pending work on name, project, or revision conflicts', () => {
    stageEdit('project-1', original)
    const edit = readEdit()
    stageSend('読書', revised, edit)
    expect(() => applySend({ ...project(original), id: 'project-2' })).toThrow(
      expect.objectContaining({ code: 'project-mismatch' })
    )
    expect(() => applySend(project({ ...original, name: '他で更新' }))).toThrow(
      expect.objectContaining({ code: 'scene-changed' })
    )
    expect(() => applySend(project())).toThrow(expect.objectContaining({ code: 'scene-changed' }))
    expect(() => applySend(project(original, { ...original, id: 'second', name: '読書' }))).toThrow(
      expect.objectContaining({ code: 'duplicate-name', sceneName: '読書' })
    )
    expect(readSend()).toEqual({ name: '読書', draft: revised, edit })
  })

  it('distinguishes a colliding ID and an invalid payload', () => {
    stageSend('読書', revised, null)
    const { scene } = applySend(project())
    expect(() => applySend(project({ ...original, id: scene.id }))).toThrow(
      expect.objectContaining({ code: 'id-conflict' })
    )
    const key = sessionStorage.key(0)
    if (key === null) throw new Error('No staged transfer exists.')
    sessionStorage.setItem(key, '{bad JSON')
    expect(() => applySend(project())).toThrow(expect.objectContaining({ code: 'invalid-data' }))
  })

  it('leaves a newer send staged when an earlier asynchronous save completes', () => {
    stageSend('最初', sample, null)
    const first = applySend(project())
    stageSend('次', revised, null)
    clearTransfer(first.scene)
    expect(readSend()?.name).toBe('次')
  })

  it('rejects unknown imported keys and values, invalid time bounds, and excess expanded cues', () => {
    const invalid = [
      { atMs: 0, decoration: 'heart' },
      { atMs: 0, expression: 'NOT_AN_EXPRESSION' },
      { atMs: 0, hands: { right: { shape: 'open', pose: { position: { x: 641, y: 0 }, rotation: { r: 0 } } } } },
      { atMs: 0, neck: { yaw: 0, pitch: 0, roll: 0 } },
      { atMs: 500, effect: null },
    ]
    for (const cue of invalid) {
      expect(() => validateScenes([{ ...original, draft: { durationMs: 500, cues: [cue] } }])).toThrow('is invalid')
    }
    const expanded: Draft = {
      durationMs: 4000,
      cues: [
        { atMs: 0, hands: 'drink-mug' },
        ...Array.from({ length: 250 }, (_, index) => ({ atMs: 3000 + index, effect: null })),
      ],
    }
    expect(() => stageSend('読書', expanded, null)).toThrow('after expanding gestures')
    expect(readSend()).toBeNull()
  })
})
