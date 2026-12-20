import { type VisualProject } from '@/features/project-editor/project-types'
import { validateScenes } from '@/features/scene-studio/scene-transfer'
import { parseVisualProject } from '../../../editor/project-format.mjs'
import { duplicateVisualProject, MAX_RECENT_PROJECTS, updateProjectLibrary } from '../../../editor/project-library.mjs'
import { createProjectStorage } from '../../../editor/project-storage.mjs'

const LEGACY_PROJECT_KEY = 'stackchan-visual-project-v1'

export type ProjectState = { currentProject: VisualProject; projects: VisualProject[] }
export type ProjectRevision = number | null

export function validateProjectScenes(project: VisualProject) {
  if (project.scenes !== undefined) validateScenes(project.scenes)
}

export function isProjectSaveConflict(error: unknown) {
  return error instanceof Error && 'code' in error && error.code === 'project-save-conflict'
}

export function createProjectRepository() {
  const storage = createProjectStorage()
  return {
    durable: storage.kind === 'indexedDB' || storage.kind === 'localStorage',
    async load(): Promise<(ProjectState & { revision: number }) | null> {
      const state = await storage.loadState()
      if (!state) return null
      const saved = state as ProjectState & { revision: number }
      validateProjectScenes(saved.currentProject)
      return { ...saved, revision: saved.revision ?? 0 }
    },
    loadLegacyProject() {
      const raw = localStorage.getItem(LEGACY_PROJECT_KEY)
      const saved = raw ? (parseVisualProject(raw) as VisualProject) : null
      if (saved) validateProjectScenes(saved)
      return saved
    },
    async save(state: ProjectState, revision: ProjectRevision): Promise<number> {
      validateProjectScenes(state.currentProject)
      return storage.saveState(state, revision)
    },
    loadRecovery: storage.loadRecovery,
    saveRecovery: storage.saveRecovery,
  }
}

export function makeConflictCopies(
  current: VisualProject,
  edited: Iterable<VisualProject>,
  latestLibrary: VisualProject[]
): ProjectState | null {
  const originals = new Map(Array.from(edited, (project) => [project.id, project]))
  originals.set(current.id, current)
  if (latestLibrary.length + originals.size > MAX_RECENT_PROJECTS) return null

  let projects = latestLibrary
  let currentProject = current
  for (const project of originals.values()) {
    validateProjectScenes(project)
    const copy = duplicateVisualProject(project) as VisualProject
    if (project.id === current.id) currentProject = copy
    projects = updateProjectLibrary(projects, copy) as VisualProject[]
  }
  return { currentProject, projects }
}
