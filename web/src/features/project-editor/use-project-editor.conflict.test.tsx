import { type ReactNode } from 'react'
import { act, renderHook, waitFor } from '@testing-library/react'
import { beforeEach, describe, expect, it } from 'vitest'
import { I18nProvider } from '@/app/i18n-provider'
import { moveCue, sample } from '@/features/scene-studio/model'
import { createVisualProject } from '../../../editor/project-format.mjs'
import { createProjectStorage } from '../../../editor/project-storage.mjs'
import { type NamedScene, type VisualProject } from './project-types'
import { useProjectEditor } from './use-project-editor'

const createProject = createVisualProject as unknown as (options: Partial<VisualProject>) => VisualProject
const original: NamedScene = { id: 'reading', name: 'Original scene', draft: sample }
const revised: NamedScene = { ...original, name: 'Updated scene', draft: moveCue(sample, 2000, 2500) }
const workspace = { blocks: { languageVersion: 0, blocks: [] } }

function Wrapper({ children }: { children: ReactNode }) {
  return <I18nProvider>{children}</I18nProvider>
}

beforeEach(() => {
  localStorage.clear()
  sessionStorage.clear()
  history.replaceState(null, '', '/editor/')
})

async function concurrentEdits(additionalProjects = 0) {
  const storage = createProjectStorage()
  const project = createProject({ name: 'Initial project', workspace, scenes: [original] })
  const others = Array.from({ length: additionalProjects }, (_value, index) =>
    createProject({ name: `Saved project ${index + 1}`, workspace, scenes: [original] })
  )
  const initial = await storage.saveState({ currentProject: project, projects: [project, ...others] }, null)
  const { result } = renderHook(useProjectEditor, { wrapper: Wrapper })
  await waitFor(() => expect(result.current.project?.id).toBe(project.id))
  const latest = { ...project, scenes: [revised] }
  const revision = await storage.saveState({ currentProject: latest, projects: [latest, ...others] }, initial)
  act(() => result.current.setName('Local rename'))
  await waitFor(() => expect(result.current.saveConflict).toBe(true))
  expect(result.current.project?.name).toBe('Local rename')
  expect((await storage.loadState())?.currentProject).toEqual(latest)
  return { latest, revision, others, result, storage }
}

describe('project save conflict', () => {
  it('saves unsaved changes as a separate project while keeping the newest saved Scene', async () => {
    const { latest, revision, result, storage } = await concurrentEdits(1)
    act(() => result.current.setName('Latest local rename'))
    await act(async () => result.current.saveProjectCopy())

    const saved = await storage.loadState()
    expect(result.current.saveConflict).toBe(false)
    expect(saved?.revision).toBe(revision + 1)
    expect(saved?.projects.find(({ id }: VisualProject) => id === latest.id)).toEqual(latest)
    expect(saved?.currentProject).toMatchObject({
      name: expect.stringContaining('Latest local rename'),
      scenes: [original],
    })
    expect(saved?.currentProject.id).not.toBe(latest.id)
    expect(saved?.projects).toHaveLength(3)
  })

  it('discards only the pending changes when asked to load the latest version', async () => {
    const { latest, revision, result, storage } = await concurrentEdits()
    await act(async () => result.current.reloadLatestProject())
    expect(result.current.project).toEqual(latest)
    expect(result.current.saveConflict).toBe(false)
    expect((await storage.loadState())?.revision).toBe(revision)

    act(() => result.current.setName('Updated after reload'))
    await waitFor(async () => {
      const stored = await storage.loadState()
      expect(stored?.currentProject).toMatchObject({ name: 'Updated after reload', scenes: [revised] })
    })
  })

  it('offers a file copy instead of evicting a saved project from a full library', async () => {
    const { latest, revision, others, result, storage } = await concurrentEdits(7)
    await act(async () => result.current.saveProjectCopy())
    expect(result.current.saveConflict).toBe(true)
    expect(result.current.conflictExportProjects).toMatchObject([{ id: latest.id, name: 'Local rename' }])
    const saved = await storage.loadState()
    expect(saved?.revision).toBe(revision)
    expect(saved?.projects).toEqual([latest, ...others])
  })
})
