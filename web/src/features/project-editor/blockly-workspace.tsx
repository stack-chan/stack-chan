import * as Blockly from 'blockly'
import 'blockly/blocks'
import { javascriptGenerator, Order } from 'blockly/javascript'
import { useEffect, useRef } from 'react'

import { registerBlockEditTools } from './block-edit-tools'
import { useI18n } from '@/app/i18n-provider'
import { emitNamedSceneTimelines } from '@/domain/scene/compiler'
import { timelineFor } from '@/domain/scene/timeline'
import { type Locale } from '@/lib/i18n/catalogs'
import { setLocale as setLegacyLocale, t as legacyT } from '../../../i18n.mjs'
import { blocklyMessagesFor } from '../../../editor/blockly-locale.mjs'
import {
  defineStackchanBlocks,
  generateModSource,
  localizedToolbox,
  registerStackchanBlocks,
  setWorkspaceScenes,
} from '../../../editor/blocks.mjs'
import { toolboxForTarget } from '../../../editor/capabilities.mjs'
import type { NamedScene } from './project-types'
import { findSceneUses, namedSceneBlock, type SceneUses } from './scene-usage'

export type BlocklyWorkspaceSnapshot = {
  workspace: Record<string, unknown>
  source: string
  sceneUses?: SceneUses
  generationError?: string
}

type LoadOptions = {
  scenes?: NamedScene[]
  initial?: boolean
  target?: string
}

export type BlocklyWorkspaceController = {
  load: (workspace: Record<string, unknown>, options?: LoadOptions) => void
  clear: () => void
  focusBlock: (blockId: string) => void
  insertSceneBlock: (sceneId: string) => void
  snapshot: () => BlocklyWorkspaceSnapshot
  setTarget: (target: string) => void
  setScenes: (scenes: NamedScene[]) => void
}

const noScenes: NamedScene[] = []

function sceneBlockPosition(workspace: Blockly.WorkspaceSvg) {
  const { left, top } = workspace.getMetricsManager().getViewMetrics(true)
  let y = Math.ceil((top + 24) / 24) * 24
  const bounds = workspace
    .getTopBoundedElements()
    .map((element) => element.getBoundingRectangle())
    .sort((a, b) => a.top - b.top)
  for (const rect of bounds) {
    if (y + 72 <= rect.top) break
    if (y < rect.bottom + 24) y = Math.ceil((rect.bottom + 24) / 24) * 24
  }
  return { x: Math.ceil((left + 24) / 24) * 24, y }
}

export function compileWorkspaceScenes(scenes: readonly NamedScene[]): string {
  const timelines = scenes.map(({ name, draft }) => {
    try {
      return timelineFor(draft)
    } catch (error) {
      throw new Error(
        legacyT('シーン「{name}」を生成できません。{error}', {
          name,
          error: error instanceof Error ? error.message : String(error),
        })
      )
    }
  })
  return emitNamedSceneTimelines(timelines)
}

export function BlocklyWorkspace({
  initialWorkspace,
  scenes = noScenes,
  getProjectId,
  target,
  locale,
  onChange,
  onReady,
}: {
  initialWorkspace: Record<string, unknown>
  scenes?: NamedScene[]
  getProjectId: () => string | undefined
  target: string
  locale: Locale
  onChange: (snapshot: BlocklyWorkspaceSnapshot, options?: { initial: boolean }) => void
  onReady: (controller: BlocklyWorkspaceController | null) => void
}) {
  const { t } = useI18n()
  const hostRef = useRef<HTMLDivElement>(null)
  const onChangeRef = useRef(onChange)
  const onReadyRef = useRef(onReady)
  const targetRef = useRef(target)
  const scenesRef = useRef(scenes)
  const initialWorkspaceRef = useRef(initialWorkspace)
  const controllerRef = useRef<BlocklyWorkspaceController | null>(null)
  const blocksRegisteredRef = useRef(false)
  onChangeRef.current = onChange
  onReadyRef.current = onReady
  targetRef.current = target
  scenesRef.current = scenes
  initialWorkspaceRef.current = initialWorkspace

  useEffect(() => {
    const host = hostRef.current
    if (!host) return
    const lifetime = new AbortController()
    let workspace: Blockly.WorkspaceSvg | undefined
    let resizeObserver: ResizeObserver | undefined

    const initialize = async () => {
      await setLegacyLocale(locale)
      if (lifetime.signal.aborted) return
      Blockly.setLocale(blocklyMessagesFor(locale))
      if (blocksRegisteredRef.current) {
        defineStackchanBlocks(Blockly)
      } else {
        registerStackchanBlocks(Blockly, javascriptGenerator, Order)
        blocksRegisteredRef.current = true
      }
      let activeTarget = targetRef.current
      let activeScenes = scenesRef.current
      let workspaceVersion = 0
      let toolbox = toolboxForTarget(localizedToolbox(), activeTarget)
      workspace = Blockly.inject(host, {
        toolbox,
        renderer: 'zelos',
        grid: { spacing: 24, length: 2, colour: '#cbd5e1', snap: true },
        zoom: { controls: true, wheel: true, startScale: 0.9 },
        trashcan: true,
      })

      const snapshot = (): BlocklyWorkspaceSnapshot => {
        const state = Blockly.serialization.workspaces.save(workspace!) as Record<string, unknown>
        const sceneUses = findSceneUses(workspace!)
        try {
          return {
            workspace: state,
            sceneUses,
            source: generateModSource(javascriptGenerator, workspace, compileWorkspaceScenes),
          }
        } catch (error) {
          return {
            workspace: state,
            sceneUses,
            source: '',
            generationError: String(error instanceof Error ? error.message : error),
          }
        }
      }
      const emit = (initial = false) => onChangeRef.current(snapshot(), initial ? { initial } : undefined)
      const applyScenes = (nextScenes: NamedScene[]) => {
        if (nextScenes === activeScenes) return false
        workspaceVersion += 1
        activeScenes = nextScenes
        setWorkspaceScenes(workspace, activeScenes)
        return true
      }
      const applyTarget = (nextTarget: string) => {
        if (nextTarget === activeTarget) return false
        workspaceVersion += 1
        activeTarget = nextTarget
        toolbox = toolboxForTarget(localizedToolbox(), nextTarget)
        workspace!.updateToolbox(toolbox)
        return true
      }
      const load = (
        state: Record<string, unknown>,
        { scenes: nextScenes, initial = false, target: nextTarget }: LoadOptions = {}
      ) => {
        workspaceVersion += 1
        if (nextTarget !== undefined) applyTarget(nextTarget)
        Blockly.Events.disable()
        try {
          workspace!.clear()
          if (nextScenes) applyScenes(nextScenes)
          Blockly.serialization.workspaces.load(state, workspace!)
          // A replacement project can reuse block IDs. Discard history tied to the previous graph.
          if (initial) workspace!.clearUndo()
        } finally {
          Blockly.Events.enable()
        }
        emit(initial)
      }
      const focusSceneWorkspaceBlock = (blockId: string) => {
        const block = workspace!.getBlockById(blockId)
        if (!block) return
        workspace!.getToolbox()?.clearSelection()
        for (let parent = block.getSurroundParent(); parent; parent = parent.getSurroundParent()) {
          if (parent.isCollapsed()) parent.setCollapsed(false)
        }
        Blockly.renderManagement.finishQueuedRenders()
        workspace!.centerOnBlock(block.id, true)
        block.select()
        Blockly.getFocusManager().focusNode(block)
        host.scrollIntoView({ block: 'nearest', inline: 'nearest' })
      }
      const controller: BlocklyWorkspaceController = {
        load,
        clear: () => {
          workspace!.clear()
          emit()
        },
        focusBlock: focusSceneWorkspaceBlock,
        insertSceneBlock: (sceneId) => {
          if (!activeScenes.some(({ id }) => id === sceneId)) return
          const block = Blockly.serialization.blocks.append(
            { type: namedSceneBlock, fields: { SCENE_ID: sceneId }, ...sceneBlockPosition(workspace!) },
            workspace!,
            { recordUndo: true }
          )
          emit()
          focusSceneWorkspaceBlock(block.id)
        },
        snapshot,
        setTarget: (nextTarget) => {
          if (applyTarget(nextTarget)) emit(true)
        },
        setScenes: (nextScenes) => {
          if (applyScenes(nextScenes)) emit(true)
        },
      }

      setWorkspaceScenes(workspace, activeScenes)
      load(initialWorkspaceRef.current, { initial: true })
      workspace.addChangeListener((event) => {
        if (event.isUiEvent) return
        emit()
      })
      resizeObserver = new ResizeObserver(() => Blockly.svgResize(workspace!))
      resizeObserver.observe(host)
      controllerRef.current = controller
      onReadyRef.current(controller)
      void registerBlockEditTools(
        workspace,
        () => ({
          projectId: getProjectId(),
          target: activeTarget,
          toolbox,
          scenes: activeScenes,
          workspaceVersion,
        }),
        lifetime.signal
      )
    }

    void initialize()
    return () => {
      lifetime.abort()
      resizeObserver?.disconnect()
      controllerRef.current = null
      onReadyRef.current(null)
      workspace?.dispose()
    }
  }, [getProjectId, locale])

  useEffect(() => {
    controllerRef.current?.setTarget(target)
  }, [target])

  useEffect(() => {
    controllerRef.current?.setScenes(scenes)
  }, [scenes])

  return (
    <div
      ref={hostRef}
      role="application"
      className="relative isolate z-0 h-full min-h-[34rem] w-full overflow-hidden rounded-xl border bg-card"
      aria-label={t('Blocklyワークスペース')}
    />
  )
}
