import { type ReactNode, StrictMode } from 'react'
import { act, renderHook, waitFor } from '@testing-library/react'
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest'

import { I18nProvider } from '@/app/i18n-provider'
import { moveCue, sample } from '@/features/scene-studio/model'
import { readEdit, readNew, readSend, stageEdit, stageSend } from '@/features/scene-studio/scene-transfer'
import { readSceneDraft, saveSceneDraft } from '@/services/scene-draft-storage'
import { createVisualProject, serializeVisualProject } from '../../../editor/project-format.mjs'
import { type NamedScene, type VisualProject } from './project-types'
import { useProjectEditor } from './use-project-editor'

type State = { currentProject: VisualProject; projects: VisualProject[] }
const storage = vi.hoisted(() => ({
  kind: 'indexedDB',
  loadState: vi.fn<() => Promise<(State & { revision?: number }) | null>>(),
  loadRecovery: vi.fn(async () => null),
  saveState: vi.fn<(state: State, revision: number | null) => Promise<number>>(),
  saveRecovery: vi.fn(async () => {}),
}))
vi.mock('../../../editor/project-storage.mjs', () => ({ createProjectStorage: () => storage }))

const original: NamedScene = { id: 'reading', name: 'Reading', draft: sample }
const revised = moveCue(sample, 2000, 2500)
const workspace = { blocks: { languageVersion: 0, blocks: [{ type: 'stackchan_on_start', id: 'kept' }] } }
const createProject = createVisualProject as unknown as (options: Partial<VisualProject>) => VisualProject
const project = createProject({ id: 'saved-project', workspace, scenes: [original] })

function Wrapper({ children }: { children: ReactNode }) {
  return (
    <StrictMode>
      <I18nProvider>{children}</I18nProvider>
    </StrictMode>
  )
}

function openEditor() {
  return renderHook(() => useProjectEditor(), { wrapper: Wrapper })
}

function restore(project: VisualProject) {
  storage.loadState.mockResolvedValue({ currentProject: project, projects: [project] })
}

function fileWithProject(value: unknown) {
  return { size: 1000, text: async () => JSON.stringify(value) } as File
}

beforeEach(() => {
  localStorage.clear()
  sessionStorage.clear()
  history.replaceState(null, '', '/editor/')
  storage.kind = 'indexedDB'
  storage.loadState.mockReset().mockResolvedValue(null)
  storage.saveState.mockReset().mockImplementation(async (_state, revision) => (revision ?? 0) + 1)
  storage.saveRecovery.mockClear()
})

afterEach(() => {
  vi.unstubAllGlobals()
})

describe('project Scene round trip', () => {
  it('wires a named scene on a fresh project and acknowledges it only after durable save', async () => {
    stageSend('Reading', sample, null)
    history.replaceState(null, '', '/editor/?scene=send&other=1#editor')
    let complete!: () => void
    storage.saveState.mockImplementationOnce(
      () =>
        new Promise<number>((resolve) => {
          complete = () => resolve(1)
        })
    )

    const { result } = openEditor()
    await waitFor(() => expect(storage.saveState).toHaveBeenCalledOnce())
    expect(result.current.project).toBeNull()
    expect(readSend()?.name).toBe('Reading')
    expect(location.search).toBe('?scene=send&other=1')

    await act(async () => complete())
    await waitFor(() => expect(result.current.sceneNotice?.status).toBe('received'))
    const scene = result.current.project?.scenes?.[0]
    expect(scene?.name).toBe('Reading')
    expect(result.current.project?.workspace).toMatchObject({
      blocks: {
        blocks: [
          {
            type: 'stackchan_on_start',
            inputs: { DO: { block: { type: 'stackchan_play_named_scene', fields: { SCENE_ID: scene?.id } } } },
          },
        ],
      },
    })
    expect(storage.saveState.mock.lastCall?.[0].projects).toEqual([result.current.project])
    expect(readSend()).toBeNull()
    expect(location.search + location.hash).toBe('?other=1#editor')
  })

  it('keeps the staged edit after a failed write and replaces the same scene on retry', async () => {
    restore(project)
    stageSend('Revised', revised, { projectId: project.id, scene: original })
    history.replaceState(null, '', '/editor/?scene=send')
    storage.saveState.mockRejectedValueOnce(new Error('storage temporarily unavailable'))

    const failed = openEditor()
    await waitFor(() => expect(failed.result.current.sceneNotice?.status).toBe('save-error'))
    expect(failed.result.current.project?.scenes).toEqual([original])
    expect(readSend()?.name).toBe('Revised')
    expect(location.search).toBe('?scene=send')
    failed.unmount()

    const { result } = openEditor()
    await waitFor(() => expect(result.current.sceneNotice?.status).toBe('received'))
    expect(result.current.project?.workspace).toEqual(workspace)
    expect(result.current.project?.scenes).toEqual([{ ...original, name: 'Revised', draft: revised }])
    expect(readSend()).toBeNull()
  })

  it('preserves the project and staged edit when the original scene has concurrently changed', async () => {
    const latest = { ...project, scenes: [{ ...original, name: 'Changed by another tab' }] }
    restore(latest)
    stageSend('Revised', revised, { projectId: project.id, scene: original })
    history.replaceState(null, '', '/editor/?scene=send')
    const { result } = openEditor()
    await waitFor(() => expect(result.current.sceneNotice?.status).toBe('receive-error'))
    expect(result.current.sceneNotice).toMatchObject({ code: 'scene-changed' })
    expect(result.current.project).toEqual(latest)
    expect(storage.saveState).not.toHaveBeenCalled()
    expect(readSend()?.draft).toEqual(revised)
  })

  it('does not accept or autosave a blank replacement when restored storage fails', async () => {
    storage.loadState.mockRejectedValue(new Error('storage unavailable'))
    stageSend('Reading', sample, null)
    history.replaceState(null, '', '/editor/?scene=send')
    const { result } = openEditor()

    await waitFor(() => expect(result.current.sceneNotice?.status).toBe('receive-error'))
    expect(result.current.project).toBeNull()
    expect(storage.saveState).not.toHaveBeenCalled()
    expect(readSend()?.name).toBe('Reading')
  })

  it('keeps both versions of a saved project and rejects an invalid Scene during import', async () => {
    restore(project)
    const { result } = openEditor()
    await waitFor(() => expect(result.current.project?.id).toBe(project.id))

    const imported = { ...project, scenes: [{ ...original, name: 'Imported revision', draft: revised }] }
    await act(async () => result.current.importProject(fileWithProject(imported)))
    expect(result.current.project?.id).not.toBe(project.id)
    expect(result.current.project?.scenes).toEqual(imported.scenes)
    expect(result.current.projects.find(({ id }) => id === project.id)?.scenes).toEqual([original])

    const invalid = {
      ...project,
      scenes: [{ ...original, draft: { ...sample, cues: [{ ...sample.cues[0], atMs: -1 }] } }],
    }
    await act(async () => result.current.importProject(fileWithProject(invalid)))
    expect(result.current.recovery?.raw).toBe(JSON.stringify(invalid))
    expect(result.current.project?.scenes).toEqual(imported.scenes)
  })

  it('keeps the saved Scene project when reopening its original Gallery preset', async () => {
    restore(project)
    const preset = { ...project, scenes: undefined }
    vi.stubGlobal(
      'fetch',
      vi.fn(async () => new Response(serializeVisualProject(preset)))
    )
    history.replaceState(null, '', '/editor/?project=%2Fgallery%2Fpreset.stackchan-blocks.json')
    const { result } = openEditor()

    await waitFor(() => expect(result.current.project).not.toBeNull())
    expect(result.current.project?.id).not.toBe(project.id)
    expect(result.current.project?.scenes).toBeUndefined()
    expect(result.current.projects.find(({ id }) => id === project.id)?.scenes).toEqual([original])
  })

  it('opens the exact saved scene and keeps its ID after unrelated unsaved work is flushed', async () => {
    restore(project)
    const { result } = openEditor()
    await waitFor(() => expect(result.current.project?.id).toBe(project.id))
    vi.stubGlobal('location', { href: 'http://localhost/editor/' })
    act(() => result.current.setName('Renamed project'))
    await act(async () => result.current.editScene(original.id))
    expect(storage.saveState.mock.lastCall?.[0].currentProject.name).toBe('Renamed project')
    expect(readEdit()).toEqual({ projectId: project.id, scene: original })
    expect(location.href).toBe('../scene-studio/?scene=edit')
  })

  it.each(['memory', 'sessionStorage'])('keeps a scene in a project using temporary %s', async (kind) => {
    storage.kind = kind
    restore(project)
    const { result } = openEditor()
    await waitFor(() => expect(result.current.project?.id).toBe(project.id))
    vi.stubGlobal('location', { href: 'http://localhost/editor/' })

    await act(async () => result.current.editScene(original.id))
    expect(result.current.sceneNotice).toMatchObject({ status: 'edit-error', storageUnavailable: true })
    expect(readEdit()).toBeNull()
    expect(location.href).toBe('http://localhost/editor/')

    localStorage.setItem('stackchan-visual-project-v1', serializeVisualProject(project))
    await act(async () => result.current.editScene(original.id))
    expect(readEdit()).toBeNull()
    expect(location.href).toBe('http://localhost/editor/')
  })

  it.each(['memory', 'sessionStorage'])(
    'keeps the persistent Studio draft and staged send when only temporary %s is available',
    async (kind) => {
      storage.kind = kind
      restore(project)
      const source = saveSceneDraft(
        { kind: 'project', projectId: project.id, sceneId: original.id },
        { name: original.name, draft: original.draft },
        {
          name: 'Revised',
          draft: revised,
          selection: { kind: 'track', track: 'expression' },
          cursorMs: 0,
          timeDraft: null,
          durationDraft: null,
        },
        null
      )
      stageSend('Revised', revised, { projectId: project.id, scene: original }, { source })
      history.replaceState(null, '', '/editor/?scene=send')
      const { result } = openEditor()

      await waitFor(() =>
        expect(result.current.sceneNotice).toMatchObject({ status: 'save-error', storageUnavailable: true })
      )
      expect(storage.saveState).not.toHaveBeenCalled()
      expect(result.current.project?.scenes).toEqual([original])
      expect(readSceneDraft(source)).toEqual(source)
      expect(readSend()?.draft).toEqual(revised)
      expect(location.search).toBe('?scene=send')
    }
  )

  it('stages scene creation for the project that opened Scene Studio', async () => {
    restore(project)
    const { result } = openEditor()
    await waitFor(() => expect(result.current.project?.id).toBe(project.id))
    vi.stubGlobal('location', { href: 'http://localhost/editor/' })

    await act(async () => result.current.createScene())
    expect(readNew()).toBe(project.id)
    expect(location.href).toBe('../scene-studio/?scene=new')
  })

  it('returns a new scene to its saved destination when another tab selected another project', async () => {
    const other = createProject({ id: 'other-project', workspace })
    storage.loadState.mockResolvedValue({ currentProject: other, projects: [other, project], revision: 7 })
    stageSend('New scene', sample, null, { projectId: project.id })
    history.replaceState(null, '', '/editor/?scene=send')
    const { result } = openEditor()

    await waitFor(() => expect(result.current.sceneNotice?.status).toBe('received'))
    expect(result.current.project?.id).toBe(project.id)
    expect(result.current.project?.scenes?.map(({ name }) => name)).toEqual(['Reading', 'New scene'])
    expect(result.current.projects.find(({ id }) => id === other.id)).toEqual(other)
  })
})
