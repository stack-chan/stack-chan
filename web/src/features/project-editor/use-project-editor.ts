import { useCallback, useEffect, useMemo, useRef, useState } from 'react'

import { useI18n } from '@/app/i18n-provider'
import { type OperationState } from '@/features/operations/operation-state'
import {
  type BlocklyWorkspaceController,
  type BlocklyWorkspaceSnapshot,
} from '@/features/project-editor/blockly-workspace'
import { type ProjectAnalysis, type ProjectAsset, type VisualProject } from '@/features/project-editor/project-types'
import { createProjectAutosave } from '@/features/project-editor/project-autosave'
import {
  createProjectRepository,
  isProjectSaveConflict,
  makeConflictCopies,
  type ProjectRevision,
  type ProjectState,
  validateProjectScenes,
} from '@/features/project-editor/project-repository'
import {
  applySend,
  clearTransfer,
  readSend,
  SceneTransferError,
  stageEdit,
  stageNew,
} from '@/features/scene-studio/scene-transfer'
import { useLogBuffer } from '@/hooks/use-log-buffer'
import { toAppError } from '@/lib/errors/app-error'
import { buildVisualProjectMod, type ModBuildResult } from '@/services/mod-builder/mod-build-service'
import { type SimulatorReady } from '@/services/simulator/simulator-engine.mjs'
import { DEVICE_OPERATION_STATUS, installModToDevice, removeModFromDevice } from '../../../editor/esptool-installer.mjs'
import { createEsptoolLoader } from '../../../editor/esptool-installer.mjs'
import {
  addFaceAssetToProject,
  applyFaceAssetToSource,
  FACE_ASSET_MEDIA_TYPE,
  parseFaceAsset,
} from '../../../editor/face-assets.mjs'
import {
  assetBytes,
  createVisualProject,
  MAX_ASSET_BYTES,
  MAX_ASSET_COUNT,
  MAX_PROJECT_JSON_BYTES,
  parseVisualProject,
  projectFileName,
  serializeVisualProject,
} from '../../../editor/project-format.mjs'
import { fetchExternalProject, projectUrlFromSearch } from '../../../editor/external-project.mjs'
import { duplicateVisualProject, updateProjectLibrary } from '../../../editor/project-library.mjs'
import { analyzeWorkspace } from '../../../editor/project-validator.mjs'
import { sampleById, VISUAL_SAMPLES } from '../../../editor/samples.mjs'
import { inspectDeploymentCompatibility, profileFor } from '../../../editor/capabilities.mjs'
import {
  clearFaceEditContext,
  clearStagedFaceTransfer,
  loadStagedFaceTransfer,
  saveFaceEditContext,
} from '../../../face-editor/face-editor-storage.mjs'
import { formatByteSize } from '../../../simulator/mod-storage.mjs'

const makeVisualProject = createVisualProject as unknown as (
  options: Partial<VisualProject> & { workspace: Record<string, unknown> }
) => VisualProject

type Confirmation = {
  title: string
  description: string
  confirmLabel: string
  resolve: (approved: boolean) => void
}

type RecoveryRecord = {
  version: 1
  capturedAt: string
  error: string
  raw: string
}

type SceneNotice =
  | { status: 'received' }
  | { status: 'receive-error'; detail?: string; code?: SceneTransferError['code'] }
  | { status: 'save-error' | 'edit-error'; detail?: string; storageUnavailable?: boolean }

type AssetEditSession = {
  pendingWrites: Map<string, symbol>
  faceSelectionRevision: number
}

function createAssetEditSession(): AssetEditSession {
  return { pendingWrites: new Map(), faceSelectionRevision: 0 }
}

function projectAssetPath(file: File) {
  return `assets/${file.name.replace(/[^\p{L}\p{N}._-]/gu, '_')}`
}

type SerialNavigator = Navigator & {
  serial?: {
    requestPort: () => Promise<unknown>
  }
}

function downloadBlob(blob: Blob, name: string) {
  const url = URL.createObjectURL(blob)
  const anchor = document.createElement('a')
  anchor.href = url
  anchor.download = name
  anchor.click()
  window.setTimeout(() => URL.revokeObjectURL(url), 60_000)
}

function sourceForProject(project: VisualProject, generatedSource: string) {
  const path = project.settings.faceAsset
  const selected = project.assets.find((asset) => asset.path === path)
  if (!selected) return generatedSource
  return applyFaceAssetToSource(generatedSource, parseFaceAsset(new TextDecoder().decode(assetBytes(selected))))
}

function projectFieldChanged(current: unknown, next: unknown) {
  if (Object.is(current, next)) return false
  if (typeof current !== 'object' || current === null || typeof next !== 'object' || next === null) return true
  return JSON.stringify(current) !== JSON.stringify(next)
}

function sceneStarterWorkspace(sceneId: string) {
  return {
    blocks: {
      languageVersion: 0,
      blocks: [
        {
          type: 'stackchan_on_start',
          id: 'scene-starter-on-start',
          x: 24,
          y: 24,
          inputs: {
            DO: {
              block: {
                type: 'stackchan_play_named_scene',
                id: 'scene-starter-play',
                fields: { SCENE_ID: sceneId },
              },
            },
          },
        },
      ],
    },
  }
}

function keepSavedSceneProject(imported: VisualProject, library: VisualProject[]) {
  const existing = library.find(({ id }) => id === imported.id)
  if (existing && (existing.scenes?.length || imported.scenes?.length) && projectFieldChanged(existing, imported)) {
    return makeVisualProject({ ...imported, id: undefined })
  }
  return imported
}

function projectsForRecovery(current: VisualProject, edited: Map<string, VisualProject>) {
  return new Map(edited).set(current.id, current)
}

export function useProjectEditor() {
  const { locale, t } = useI18n()
  const [repository] = useState(createProjectRepository)
  const revisionRef = useRef<ProjectRevision>(null)
  const projectRef = useRef<VisualProject | null>(null)
  const projectsRef = useRef<VisualProject[]>([])
  const editedProjectsRef = useRef(new Map<string, VisualProject>())
  const projectChangeRef = useRef(0)
  const recoveryPendingRef = useRef(false)
  const workspaceRef = useRef<BlocklyWorkspaceController | null>(null)
  const confirmationRef = useRef<Confirmation | null>(null)
  const buildGenerationRef = useRef(0)
  const [assetEditSessionRef] = useState(() => ({ current: createAssetEditSession() }))
  const [project, setProject] = useState<VisualProject | null>(null)
  const [projects, setProjects] = useState<VisualProject[]>([])
  const [snapshot, setSnapshot] = useState<BlocklyWorkspaceSnapshot | null>(null)
  const [source, setSource] = useState('')
  const [analysis, setAnalysis] = useState<ProjectAnalysis>({
    requirements: [],
    diagnostics: [],
    canBuild: false,
  })
  const [buildOperation, setBuildOperation] = useState<OperationState<ModBuildResult>>({
    status: 'idle',
  })
  const [deviceOperation, setDeviceOperation] = useState<OperationState>({
    status: 'idle',
  })
  const [archive, setArchive] = useState<Uint8Array | null>(null)
  const [recovery, setRecovery] = useState<RecoveryRecord | null>(null)
  const [saveConflict, setSaveConflict] = useState(false)
  const [conflictRecoveryPending, setConflictRecoveryPending] = useState(false)
  const [conflictRecoveryError, setConflictRecoveryError] = useState<string | null>(null)
  const [conflictLibraryFull, setConflictLibraryFull] = useState(false)
  const [sceneNotice, setSceneNotice] = useState<SceneNotice | null>(null)
  const [confirmation, setConfirmation] = useState<Confirmation | null>(null)
  const [simulatorOpen, setSimulatorOpen] = useState(false)
  const { entries: logs, append: appendLog, clear: clearLogs } = useLogBuffer()
  const saveProjectState = useCallback(
    async (state: ProjectState) => {
      revisionRef.current = await repository.save(state, revisionRef.current)
      for (const saved of state.projects) {
        if (editedProjectsRef.current.get(saved.id) === saved) editedProjectsRef.current.delete(saved.id)
      }
    },
    [repository]
  )
  const [autosave] = useState(() =>
    createProjectAutosave(
      saveProjectState,
      (error) => {
        if (isProjectSaveConflict(error)) setSaveConflict(true)
        else appendLog(`プロジェクトを自動保存できませんでした: ${String(error)}`, 'error', 'system')
      },
      isProjectSaveConflict
    )
  )

  useEffect(() => {
    const flush = () => {
      void autosave.flush()
    }
    const beforeUnload = (event: BeforeUnloadEvent) => {
      const temporarySave = !repository.durable && revisionRef.current !== null
      if (!autosave.pending && !temporarySave) return
      flush()
      event.preventDefault()
      event.returnValue = ''
    }
    const visibilityChange = () => {
      if (document.visibilityState === 'hidden') flush()
    }
    window.addEventListener('beforeunload', beforeUnload)
    window.addEventListener('pagehide', flush)
    document.addEventListener('visibilitychange', visibilityChange)
    return () => {
      window.removeEventListener('beforeunload', beforeUnload)
      window.removeEventListener('pagehide', flush)
      document.removeEventListener('visibilitychange', visibilityChange)
      flush()
    }
  }, [autosave, repository])

  const invalidateBuild = useCallback(() => {
    buildGenerationRef.current += 1
    setArchive(null)
    setBuildOperation({ status: 'idle' })
  }, [])

  const persistProject = useCallback(
    (next: VisualProject) => {
      projectChangeRef.current += 1
      if (projectsRef.current.find(({ id }) => id === next.id) !== next) {
        editedProjectsRef.current.set(next.id, next)
      }
      projectRef.current = next
      const library = updateProjectLibrary(projectsRef.current, next) as VisualProject[]
      projectsRef.current = library
      setProject(next)
      setProjects(library)
      autosave.submit({ currentProject: next, projects: library })
    },
    [autosave]
  )

  const recalculate = useCallback(
    (
      nextProject: VisualProject,
      nextSnapshot: BlocklyWorkspaceSnapshot,
      { invalidateBuild: shouldInvalidateBuild = true }: { invalidateBuild?: boolean } = {}
    ) => {
      setSnapshot(nextSnapshot)
      let nextSource = nextSnapshot.source
      let generationError = nextSnapshot.generationError
      try {
        nextSource = sourceForProject(nextProject, nextSnapshot.source)
      } catch (error) {
        generationError = String(error instanceof Error ? error.message : error)
        nextSource = ''
      }
      setSource(nextSource)
      const workspaceAnalysis = analyzeWorkspace(nextSnapshot.workspace, {
        target: nextProject.target,
      }) as ProjectAnalysis
      if (generationError) {
        workspaceAnalysis.canBuild = false
        workspaceAnalysis.diagnostics = [
          {
            severity: 'error',
            code: 'VP_GENERATION',
            message: generationError,
          },
          ...workspaceAnalysis.diagnostics,
        ]
      }
      setAnalysis(workspaceAnalysis)
      if (shouldInvalidateBuild) invalidateBuild()
    },
    [invalidateBuild]
  )

  useEffect(() => {
    let active = true
    const load = async () => {
      const url = new URL(location.href)
      const receivingScene = url.searchParams.get('scene') === 'send'
      let current: VisualProject | null = null
      let library: VisualProject[] = []
      let revision: ProjectRevision = null
      let recoveryRecord: RecoveryRecord | null = null
      let restoreError: unknown
      let persistLoadedProject = false
      try {
        const stored = await repository.load()
        if (stored) {
          current = stored.currentProject
          library = stored.projects
          revision = stored.revision
        }
      } catch (error) {
        restoreError = error
        appendLog(`保存したプロジェクトを復元できませんでした: ${String(error)}`, 'error', 'system')
      }
      try {
        recoveryRecord = await repository.loadRecovery()
      } catch (error) {
        appendLog(`復旧データを読み込めませんでした: ${String(error)}`, 'error', 'system')
      }
      if (!current) {
        try {
          current = repository.loadLegacyProject()
        } catch (error) {
          restoreError ??= error
          appendLog(`旧形式の保存データを復元できませんでした: ${String(error)}`, 'warning', 'system')
        }
      }
      if (!active) return
      revisionRef.current = revision
      if (receivingScene && repository.durable && restoreError) {
        setSceneNotice({ status: 'receive-error', detail: String(restoreError) })
        return
      }

      if (current) library = updateProjectLibrary(library, current) as VisualProject[]
      try {
        const linkedProjectUrl = receivingScene ? null : projectUrlFromSearch(location.search, location.href)
        if (linkedProjectUrl) {
          const linked = (await fetchExternalProject(linkedProjectUrl)) as VisualProject
          validateProjectScenes(linked)
          if (!active) return
          current = keepSavedSceneProject(linked, library)
          persistLoadedProject = true
          history.replaceState(null, '', location.pathname)
          appendLog(`Galleryから「${current.name}」を読み込みました`, 'info', 'system')
        }
      } catch (error) {
        appendLog(`Galleryのプロジェクトを読み込めませんでした: ${String(error)}`, 'error', 'system')
      }

      const fresh = !current
      current ??= makeVisualProject({ workspace: sampleById('hello').workspace })

      if (receivingScene && !repository.durable) {
        setSceneNotice({ status: 'save-error', storageUnavailable: true })
      } else if (receivingScene) {
        let saving = false
        try {
          const transfer = readSend()
          const destination = transfer?.edit?.projectId ?? transfer?.projectId
          const target = library.find(({ id }) => id === destination) ?? current
          const applied = applySend(target)
          const next = makeVisualProject({
            ...target,
            scenes: applied.scenes,
            workspace: fresh && applied.isNew ? sceneStarterWorkspace(applied.scene.id) : target.workspace,
            updatedAt: new Date().toISOString(),
          })
          const nextLibrary = updateProjectLibrary(library, next) as VisualProject[]
          saving = true
          await saveProjectState({ currentProject: next, projects: nextLibrary })
          if (!active) return
          current = next
          library = nextLibrary
          try {
            clearTransfer(applied.scene)
            url.searchParams.delete('scene')
            history.replaceState(history.state, '', url)
          } catch (error) {
            appendLog(String(error), 'warning', 'system')
          }
          setSceneNotice({ status: 'received' })
        } catch (error) {
          if (active) {
            if (error instanceof SceneTransferError) {
              setSceneNotice({ status: 'receive-error', code: error.code })
            } else {
              setSceneNotice({ status: saving ? 'save-error' : 'receive-error', detail: String(error) })
            }
          }
        }
      }

      try {
        if (active && !receivingScene && new URLSearchParams(location.search).get('face-asset') === 'staging') {
          const transfer = loadStagedFaceTransfer()
          if (!transfer) throw new Error('顔エディタからの受け渡しデータがありません')
          if (transfer.edit && transfer.edit.projectId !== current.id) {
            throw new Error('編集元と現在のMODプロジェクトが一致しません')
          }
          const next = addFaceAssetToProject(
            current,
            transfer.asset,
            transfer.edit ? { replacePath: transfer.edit.assetPath } : undefined
          )
          if (!repository.durable) throw new Error('Project storage is unavailable')
          const nextLibrary = updateProjectLibrary(library, next) as VisualProject[]
          await saveProjectState({ currentProject: next, projects: nextLibrary })
          if (!active) return
          current = next
          library = nextLibrary
          persistLoadedProject = false
          clearStagedFaceTransfer()
          clearFaceEditContext()
          history.replaceState(null, '', location.pathname)
        }
      } catch (error) {
        appendLog(`顔アセットを反映できませんでした: ${String(error)}`, 'error', 'system')
      }
      if (!active) return
      projectRef.current = current
      library = updateProjectLibrary(library, current) as VisualProject[]
      projectsRef.current = library
      setProject(current)
      setProjects(library)
      setRecovery(recoveryRecord)
      if (persistLoadedProject) {
        editedProjectsRef.current.set(current.id, current)
        autosave.submit({ currentProject: current, projects: library })
      }
    }
    void load()
    return () => {
      active = false
    }
  }, [appendLog, autosave, repository, saveProjectState])

  useEffect(
    () => () => {
      buildGenerationRef.current += 1
      assetEditSessionRef.current = createAssetEditSession()
      confirmationRef.current?.resolve(false)
    },
    []
  )

  const onSimulatorTrace = useCallback(
    (message: string) => appendLog(message, message.startsWith('[err]') ? 'error' : 'trace', 'simulator'),
    [appendLog]
  )

  const onSimulatorReady = useCallback(({ runCount }: SimulatorReady) => {
    setBuildOperation((current) =>
      current.status === 'success'
        ? {
            ...current,
            message:
              runCount > 1
                ? `シミュレーターでMODを再実行しました（${runCount}回目）`
                : 'シミュレーターでMODを実行しています',
          }
        : current
    )
  }, [])

  const onSimulatorError = useCallback(
    (error: unknown) => {
      appendLog(String(error instanceof Error ? error.message : error), 'error', 'simulator')
    },
    [appendLog]
  )

  const onWorkspaceChange = useCallback(
    (nextSnapshot: BlocklyWorkspaceSnapshot, { initial = false } = {}) => {
      const current = projectRef.current
      if (!current) return
      if (initial || !projectFieldChanged(current.workspace, nextSnapshot.workspace)) {
        recalculate(current, nextSnapshot)
        return
      }
      const next = {
        ...current,
        workspace: nextSnapshot.workspace,
        updatedAt: new Date().toISOString(),
      }
      recalculate(next, nextSnapshot, { invalidateBuild: true })
      persistProject(next)
    },
    [persistProject, recalculate]
  )

  const getProjectId = useCallback(() => projectRef.current?.id, [])

  const onWorkspaceReady = useCallback((controller: BlocklyWorkspaceController | null) => {
    workspaceRef.current = controller
  }, [])

  const updateProject = useCallback(
    (changes: Partial<VisualProject>) => {
      const current = projectRef.current
      if (!current) return
      const changedEntries = (
        Object.entries(changes) as Array<[keyof VisualProject, VisualProject[keyof VisualProject]]>
      ).filter(([key, value]) => projectFieldChanged(current[key], value))
      if (changedEntries.length === 0) return current
      const appliedChanges = Object.fromEntries(changedEntries) as Partial<VisualProject>
      const next = makeVisualProject({
        ...current,
        ...appliedChanges,
        updatedAt: new Date().toISOString(),
      }) as VisualProject
      persistProject(next)
      const shouldInvalidateBuild = changedEntries.some(
        ([key]) => key === 'name' || key === 'target' || key === 'assets' || key === 'settings'
      )
      if (shouldInvalidateBuild) {
        const currentSnapshot = workspaceRef.current?.snapshot() ?? snapshot
        if (currentSnapshot) recalculate(next, currentSnapshot, { invalidateBuild: true })
        else invalidateBuild()
      }
      return next
    },
    [invalidateBuild, persistProject, recalculate, snapshot]
  )

  const loadProject = useCallback(
    (next: VisualProject) => {
      if (saveConflict || recoveryPendingRef.current) return
      try {
        validateProjectScenes(next)
      } catch (error) {
        appendLog(String(error), 'error', 'system')
        return
      }
      invalidateBuild()
      setSceneNotice((notice) => (notice?.status === 'received' ? null : notice))
      assetEditSessionRef.current = createAssetEditSession()
      projectRef.current = next
      persistProject(next)
      workspaceRef.current?.load(next.workspace, { scenes: next.scenes ?? [], initial: true, target: next.target })
    },
    [appendLog, invalidateBuild, persistProject, saveConflict]
  )

  const resolveSaveConflict = useCallback(
    async (action: 'reload' | 'copy') => {
      const current = projectRef.current
      if (!saveConflict || !current || recoveryPendingRef.current) return
      const changes = projectChangeRef.current
      const copy = action === 'copy'
      const recoveryError = t(copy ? 'コピーを保存できませんでした' : '最新のプロジェクトを読み込めませんでした')
      recoveryPendingRef.current = true
      setConflictRecoveryPending(true)
      setConflictRecoveryError(null)
      setConflictLibraryFull(false)
      try {
        await autosave.flush()
        const latest = await repository.load()
        if (!latest) throw new Error('Saved project state is unavailable')
        if (projectChangeRef.current !== changes) {
          setConflictRecoveryError(recoveryError)
          return
        }
        const library = latest.projects.some(({ id }) => id === latest.currentProject.id)
          ? latest.projects
          : [latest.currentProject, ...latest.projects]
        let resolved: ProjectState = {
          currentProject: library.find(({ id }) => id === current.id) ?? latest.currentProject,
          projects: library,
        }
        let revision = latest.revision
        if (copy) {
          const copies = makeConflictCopies(current, editedProjectsRef.current.values(), library)
          if (!copies) {
            setConflictLibraryFull(true)
            return
          }
          resolved = copies
          revision = await repository.save(copies, latest.revision)
          if (projectChangeRef.current !== changes) {
            setConflictRecoveryError(recoveryError)
            return
          }
        }
        validateProjectScenes(resolved.currentProject)
        autosave.discardPending()
        editedProjectsRef.current.clear()
        revisionRef.current = revision
        assetEditSessionRef.current = createAssetEditSession()
        projectRef.current = resolved.currentProject
        projectsRef.current = resolved.projects
        setProject(resolved.currentProject)
        setProjects(resolved.projects)
        setSaveConflict(false)
        invalidateBuild()
        workspaceRef.current?.load(resolved.currentProject.workspace, {
          scenes: resolved.currentProject.scenes ?? [],
          initial: true,
          target: resolved.currentProject.target,
        })
      } catch (error) {
        setConflictRecoveryError(recoveryError)
        appendLog(String(error), 'error', 'system')
      } finally {
        recoveryPendingRef.current = false
        setConflictRecoveryPending(false)
      }
    },
    [appendLog, autosave, invalidateBuild, repository, saveConflict, t]
  )

  const newProject = useCallback(() => {
    const next = makeVisualProject({ workspace: sampleById('hello').workspace })
    loadProject(next)
  }, [loadProject])

  const duplicateProject = useCallback(() => {
    const current = projectRef.current
    if (current) loadProject(duplicateVisualProject(current) as VisualProject)
  }, [loadProject])

  const importProject = useCallback(
    async (file: File) => {
      let raw = ''
      try {
        if (file.size > MAX_PROJECT_JSON_BYTES) {
          throw new Error(`プロジェクトは${formatByteSize(MAX_PROJECT_JSON_BYTES)}以下にしてください`)
        }
        raw = await file.text()
        const imported = parseVisualProject(raw) as VisualProject
        validateProjectScenes(imported)
        loadProject(keepSavedSceneProject(imported, projectsRef.current))
      } catch (error) {
        const recoveryRecord: RecoveryRecord = {
          version: 1,
          capturedAt: new Date().toISOString(),
          error: String(error instanceof Error ? error.message : error),
          raw,
        }
        setRecovery(recoveryRecord)
        void repository.saveRecovery(recoveryRecord).catch((storageError) => {
          appendLog(`復旧データを保存できませんでした: ${String(storageError)}`, 'error', 'system')
        })
        appendLog(String(error instanceof Error ? error.message : error), 'error', 'system')
      }
    },
    [appendLog, loadProject, repository]
  )

  const exportProject = useCallback(() => {
    const current = projectRef.current
    if (!current) return
    try {
      validateProjectScenes(current)
      downloadBlob(new Blob([serializeVisualProject(current)], { type: 'application/json' }), projectFileName(current))
    } catch (error) {
      appendLog(String(error), 'error', 'system')
    }
  }, [appendLog])

  const exportConflictProject = useCallback(
    (id: string) => {
      const current = projectRef.current
      const unsaved = current?.id === id ? current : editedProjectsRef.current.get(id)
      if (!unsaved) return
      try {
        validateProjectScenes(unsaved)
        const copy = duplicateVisualProject(unsaved) as VisualProject
        downloadBlob(new Blob([serializeVisualProject(copy)], { type: 'application/json' }), projectFileName(copy))
      } catch (error) {
        appendLog(String(error), 'error', 'system')
      }
    },
    [appendLog]
  )

  const exportRecovery = useCallback(() => {
    if (!recovery) return
    downloadBlob(
      new Blob([`${JSON.stringify(recovery, null, 2)}\n`], { type: 'application/json' }),
      `stackchan-project-recovery-${recovery.capturedAt.replace(/[:.]/g, '-')}.json`
    )
  }, [recovery])

  const openSceneStudio = useCallback(
    async (sceneId?: string) => {
      const current = projectRef.current
      const scene = current?.scenes?.find(({ id }) => id === sceneId)
      if (!current || (sceneId !== undefined && !scene)) return
      try {
        if (!repository.durable) {
          setSceneNotice({ status: 'edit-error', storageUnavailable: true })
          return
        }
        if (!autosave.pending && revisionRef.current === null) {
          autosave.submit({ currentProject: current, projects: projectsRef.current })
        }
        await autosave.flush()
        if (autosave.pending) {
          setSceneNotice({ status: 'edit-error' })
          return
        }
        const latest = projectRef.current
        const latestScene = latest?.scenes?.find(({ id }) => id === sceneId)
        if (latest?.id !== current.id || projectFieldChanged(scene, latestScene)) return
        const stored = await repository.load()
        const saved =
          stored?.currentProject.id === latest.id
            ? stored.currentProject
            : stored?.projects.find(({ id }) => id === latest.id)
        if (
          !saved ||
          projectFieldChanged(
            scene,
            saved.scenes?.find(({ id }) => id === sceneId)
          )
        ) {
          setSceneNotice({ status: 'edit-error' })
          return
        }
        if (autosave.pending || projectRef.current?.id !== latest.id) return
        if (latestScene) {
          stageEdit(latest.id, latestScene)
          location.href = '../scene-studio/?scene=edit'
        } else {
          stageNew(latest.id)
          location.href = '../scene-studio/?scene=new'
        }
      } catch (error) {
        setSceneNotice({ status: 'edit-error', detail: String(error) })
      }
    },
    [autosave, repository]
  )

  const addAssets = useCallback(
    async (files: File[]) => {
      const initial = projectRef.current
      if (!initial) return
      const session = assetEditSessionRef.current
      const faceSelectionRevision = session.faceSelectionRevision
      const batch = Symbol()
      const selected = files.flatMap((file) => {
        if (file.size <= MAX_ASSET_BYTES) return [{ file, path: projectAssetPath(file) }]
        appendLog(`${file.name}は${formatByteSize(MAX_ASSET_BYTES)}以下にしてください`, 'error', 'system')
        return []
      })
      const paths = new Set(selected.map(({ path }) => path))
      if (new Set([...initial.assets.map(({ path }) => path), ...paths]).size > MAX_ASSET_COUNT) {
        appendLog(`アセットは${MAX_ASSET_COUNT}個まで追加できます`, 'error', 'system')
        return
      }
      for (const path of paths) session.pendingWrites.set(path, batch)
      const mayWrite = (path: string) =>
        assetEditSessionRef.current === session && session.pendingWrites.get(path) === batch

      const additions = new Map<string, ProjectAsset>()
      let reading: { file: File; path: string } | undefined
      try {
        for (const entry of selected) {
          if (!mayWrite(entry.path)) continue
          reading = entry
          const { file, path } = entry
          let bytes: Uint8Array
          try {
            bytes = new Uint8Array(await file.arrayBuffer())
          } catch (error) {
            if (!mayWrite(path)) continue
            throw error
          }
          if (!mayWrite(path)) continue
          let mediaType = file.type || 'application/octet-stream'
          let encoding: ProjectAsset['encoding'] = 'base64'
          let data = ''
          if (mediaType === FACE_ASSET_MEDIA_TYPE || file.name.toLowerCase().endsWith('.stackchan-face.json')) {
            const face = parseFaceAsset(new TextDecoder().decode(bytes))
            mediaType = FACE_ASSET_MEDIA_TYPE
            encoding = 'utf8'
            data = `${JSON.stringify(face, null, 2)}\n`
          } else {
            let binary = ''
            for (let offset = 0; offset < bytes.length; offset += 0x8000) {
              binary += String.fromCharCode(...bytes.subarray(offset, offset + 0x8000))
            }
            data = btoa(binary)
          }
          additions.set(path, { path, mediaType, encoding, data })
        }

        const latest = projectRef.current
        if (assetEditSessionRef.current !== session || !latest || latest.id !== initial.id) return
        const matching = [...additions.values()].filter(({ path }) => mayWrite(path))
        if (matching.length === 0) return
        const assets = new Map(latest.assets.map((asset) => [asset.path, asset]))
        for (const asset of matching) assets.set(asset.path, asset)
        if (assets.size > MAX_ASSET_COUNT) {
          appendLog(`アセットは${MAX_ASSET_COUNT}個まで追加できます`, 'error', 'system')
          return
        }

        const firstFace = matching.find(({ mediaType }) => mediaType === FACE_ASSET_MEDIA_TYPE)
        const maySelectFace =
          session.faceSelectionRevision === faceSelectionRevision &&
          latest.settings.faceAsset === initial.settings.faceAsset
        const faceAsset = maySelectFace ? (firstFace?.path ?? latest.settings.faceAsset) : latest.settings.faceAsset
        updateProject({
          assets: [...assets.values()],
          settings: { ...latest.settings, faceAsset },
        })
      } catch (error) {
        if (reading && mayWrite(reading.path)) {
          appendLog(`${reading.file.name}をアセットとして読み込めませんでした: ${String(error)}`, 'error', 'system')
        }
      } finally {
        for (const path of paths) {
          if (session.pendingWrites.get(path) === batch) session.pendingWrites.delete(path)
        }
      }
    },
    [appendLog, updateProject]
  )

  const build = useCallback(async () => {
    const current = projectRef.current
    if (!current || !source) return
    if (!analysis.canBuild) {
      setBuildOperation({
        status: 'error',
        error: toAppError('ビルド前診断のエラーを修正してください', 'mod.validation'),
      })
      return
    }
    const buildGeneration = ++buildGenerationRef.current
    setBuildOperation({ status: 'pending', message: 'MODをビルドしています' })
    setArchive(null)
    try {
      const result = await buildVisualProjectMod({
        project: current,
        source,
        onLog: (message) => {
          if (buildGeneration === buildGenerationRef.current) appendLog(message, 'info', 'build')
        },
      })
      if (buildGeneration !== buildGenerationRef.current) return
      const compatibility = inspectDeploymentCompatibility(current.target, {
        xsVersion: result.xsVersion,
      })
      if (!compatibility.compatible) {
        throw new Error(compatibility.diagnostics.map((item) => item.message).join('\n'))
      }
      setArchive(result.archive)
      setBuildOperation({
        status: 'success',
        result,
        message: `ビルド成功: ${formatByteSize(result.archive.length)} / XS ${result.xsVersion?.join('.')} (${(
          result.elapsedMs / 1000
        ).toFixed(1)}秒)`,
      })
    } catch (error) {
      if (buildGeneration !== buildGenerationRef.current) return
      appendLog(String(error instanceof Error ? error.message : error), 'error', 'build')
      setBuildOperation({ status: 'error', error: toAppError(error, 'mod.build') })
    }
  }, [analysis.canBuild, appendLog, source])

  const downloadArchive = useCallback(() => {
    const current = projectRef.current
    if (!archive || !current) return
    downloadBlob(new Blob([archive as BlobPart]), `${current.name}.xsa`)
  }, [archive])

  const runInSimulator = useCallback(() => {
    if (archive && projectRef.current) setSimulatorOpen(true)
  }, [archive])

  const closeSimulator = useCallback(() => {
    setSimulatorOpen(false)
  }, [])

  const askForConfirmation = useCallback(
    (next: Omit<Confirmation, 'resolve'>) =>
      new Promise<boolean>((resolve) => {
        const value = { ...next, resolve }
        confirmationRef.current = value
        setConfirmation(value)
      }),
    []
  )

  const resolveConfirmation = useCallback((approved: boolean) => {
    const pending = confirmationRef.current
    confirmationRef.current = null
    setConfirmation(null)
    pending?.resolve(approved)
  }, [])

  const installToDevice = useCallback(async () => {
    const current = projectRef.current
    const serial = (navigator as SerialNavigator).serial
    if (!archive || !current) return
    if (!serial || !profileFor(current.target).deviceInstall) {
      setDeviceOperation({
        status: 'error',
        error: toAppError(
          'この対象機種またはブラウザーではWebSerial実機書き込みを利用できません',
          'device.unsupported'
        ),
      })
      return
    }
    setDeviceOperation({ status: 'pending', message: 'USBデバイスを選択しています', progress: 0 })
    try {
      const port = await serial.requestPort()
      const result = await installModToDevice(createEsptoolLoader, port, archive, {
        onLog: (message: string) => appendLog(message, 'info', 'device'),
        onProgress: (progress: number) =>
          setDeviceOperation({ status: 'pending', message: '実機へMODを書き込んでいます', progress }),
        onPrompt: (message: string) => setDeviceOperation({ status: 'pending', message }),
        onPreflight: async ({
          chip,
          firmware,
        }: {
          chip: string
          firmware: { version: string; projectName: string }
        }) => {
          const compatibility = inspectDeploymentCompatibility(current.target, {
            chip,
            xsVersion: buildOperation.status === 'success' ? buildOperation.result.xsVersion : undefined,
            firmwareVersion: firmware.version,
            requireFirmware: true,
            requireArchive: true,
          })
          if (!compatibility.compatible) {
            throw new Error(compatibility.diagnostics.map((item) => item.message).join('\n'))
          }
          return askForConfirmation({
            title: '実機へMODを書き込みますか？',
            description: `${chip} / ${firmware.projectName} ${firmware.version} のxsパーティションを更新します。`,
            confirmLabel: '書き込む',
          })
        },
      })
      if (result.status === DEVICE_OPERATION_STATUS.CANCELLED) {
        setDeviceOperation({ status: 'cancelled', message: '実機への書き込みをキャンセルしました' })
      } else {
        setDeviceOperation({
          status: 'success',
          result,
          message: `実機への書き込みと検証が終了しました (${String(result.chip ?? 'device')})`,
        })
      }
    } catch (error) {
      if (error instanceof DOMException && error.name === 'NotFoundError') {
        const message = 'USBデバイスの選択をキャンセルしました'
        appendLog(message, 'warning', 'device')
        setDeviceOperation({ status: 'cancelled', message })
        return
      }
      appendLog(String(error instanceof Error ? error.message : error), 'error', 'device')
      setDeviceOperation({ status: 'error', error: toAppError(error, 'device.install') })
    }
  }, [appendLog, archive, askForConfirmation, buildOperation])

  const removeFromDevice = useCallback(async () => {
    const current = projectRef.current
    const serial = (navigator as SerialNavigator).serial
    if (!current || !serial || !profileFor(current.target).deviceInstall) {
      setDeviceOperation({
        status: 'error',
        error: toAppError('この対象機種では実機のMODを削除できません', 'device.unsupported'),
      })
      return
    }
    setDeviceOperation({ status: 'pending', message: 'USBデバイスを選択しています' })
    try {
      const port = await serial.requestPort()
      const result = await removeModFromDevice(createEsptoolLoader, port, {
        onLog: (message: string) => appendLog(message, 'info', 'device'),
        onPrompt: (message: string) => setDeviceOperation({ status: 'pending', message }),
        onPreflight: async ({
          chip,
          partition,
          firmware,
        }: {
          chip: string
          partition: { offset: number }
          firmware: { version: string }
        }) => {
          const compatibility = inspectDeploymentCompatibility(current.target, {
            chip,
            firmwareVersion: firmware.version,
            requireFirmware: true,
          })
          if (!compatibility.compatible) {
            throw new Error(compatibility.diagnostics.map((item) => item.message).join('\n'))
          }
          return askForConfirmation({
            title: '実機のMODを削除しますか？',
            description: `${chip} / ${firmware.version} のxsパーティション（0x${partition.offset.toString(
              16
            )}）を消去します。`,
            confirmLabel: '削除する',
          })
        },
      })
      if (result.status === DEVICE_OPERATION_STATUS.CANCELLED) {
        setDeviceOperation({ status: 'cancelled', message: '実機のMOD削除をキャンセルしました' })
      } else {
        setDeviceOperation({ status: 'success', result, message: '実機のMODを削除しました' })
      }
    } catch (error) {
      if (error instanceof DOMException && error.name === 'NotFoundError') {
        const message = 'USBデバイスの選択をキャンセルしました'
        appendLog(message, 'warning', 'device')
        setDeviceOperation({ status: 'cancelled', message })
        return
      }
      appendLog(String(error instanceof Error ? error.message : error), 'error', 'device')
      setDeviceOperation({ status: 'error', error: toAppError(error, 'device.remove') })
    }
  }, [appendLog, askForConfirmation])

  const faceAssets = useMemo(
    () => project?.assets.filter((asset) => asset.mediaType === FACE_ASSET_MEDIA_TYPE) ?? [],
    [project]
  )

  return {
    locale,
    t,
    project,
    projects,
    snapshot,
    source,
    analysis,
    buildOperation,
    deviceOperation,
    archive,
    recovery,
    saveConflict,
    conflictRecoveryPending,
    conflictRecoveryError,
    conflictExportProjects:
      conflictLibraryFull && project
        ? Array.from(projectsForRecovery(project, editedProjectsRef.current).values(), ({ id, name }) => ({ id, name }))
        : [],
    reloadLatestProject: () => resolveSaveConflict('reload'),
    saveProjectCopy: () => resolveSaveConflict('copy'),
    exportConflictProject,
    sceneNotice,
    createScene: () => openSceneStudio(),
    editScene: (sceneId: string) => openSceneStudio(sceneId),
    insertSceneBlock: (sceneId: string) => {
      if (projectRef.current?.scenes?.some(({ id }) => id === sceneId)) workspaceRef.current?.insertSceneBlock(sceneId)
    },
    focusSceneBlock: (blockId: string) => workspaceRef.current?.focusBlock(blockId),
    logs,
    clearLogs,
    confirmation,
    simulatorOpen,
    onSimulatorTrace,
    onSimulatorReady,
    onSimulatorError,
    samples: VISUAL_SAMPLES,
    faceAssets,
    onWorkspaceChange,
    onWorkspaceReady,
    getProjectId,
    setName: (name: string) => updateProject({ name } as Partial<VisualProject>),
    setTarget: (target: string) => {
      updateProject({ target } as Partial<VisualProject>)
      workspaceRef.current?.setTarget(target)
    },
    setEmbedAssets: (embedAssets: boolean) => {
      const current = projectRef.current
      if (current) {
        updateProject({
          settings: { ...current.settings, embedAssets },
        } as Partial<VisualProject>)
      }
    },
    selectFace: (faceAsset: string | null) => {
      const current = projectRef.current
      if (current) {
        assetEditSessionRef.current.faceSelectionRevision += 1
        updateProject({
          settings: { ...current.settings, faceAsset },
        } as Partial<VisualProject>)
      }
    },
    removeAsset: (path: string) => {
      const current = projectRef.current
      if (!current) return
      assetEditSessionRef.current.pendingWrites.delete(path)
      if (current.settings.faceAsset === path) assetEditSessionRef.current.faceSelectionRevision += 1
      updateProject({
        assets: current.assets.filter((asset) => asset.path !== path),
        settings: {
          ...current.settings,
          faceAsset: current.settings.faceAsset === path ? null : current.settings.faceAsset,
        },
      } as Partial<VisualProject>)
    },
    editSelectedFace: async () => {
      const current = projectRef.current
      const asset = current?.assets.find((candidate) => candidate.path === current.settings.faceAsset)
      if (!current || !asset || asset.mediaType !== FACE_ASSET_MEDIA_TYPE || !repository.durable) return
      await autosave.flush()
      if (autosave.pending) return
      const latest = projectRef.current
      const selected = latest?.assets.find((candidate) => candidate.path === latest.settings.faceAsset)
      if (
        !latest ||
        latest.id !== current.id ||
        !selected ||
        selected.path !== asset.path ||
        selected.data !== asset.data ||
        selected.encoding !== asset.encoding ||
        selected.mediaType !== FACE_ASSET_MEDIA_TYPE
      )
        return
      saveFaceEditContext(parseFaceAsset(new TextDecoder().decode(assetBytes(selected))), {
        projectId: latest.id,
        assetPath: selected.path,
      })
      location.href = '../face-editor/?face-edit=project'
    },
    newProject,
    duplicateProject,
    loadProject,
    importProject,
    exportProject,
    exportRecovery,
    addAssets,
    loadSample: (sampleId: string) => {
      const sample = sampleById(sampleId)
      if (!sample) return
      workspaceRef.current?.load(sample.workspace, { scenes: projectRef.current?.scenes ?? [] })
    },
    clearWorkspace: () => workspaceRef.current?.clear(),
    focusDiagnostic: (blockId?: string | null) => {
      if (blockId) workspaceRef.current?.focusBlock(blockId)
    },
    build,
    downloadArchive,
    runInSimulator,
    closeSimulator,
    installToDevice,
    removeFromDevice,
    resolveConfirmation,
  }
}
