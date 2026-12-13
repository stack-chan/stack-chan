import * as Blockly from 'blockly'
import 'blockly/blocks'
import { javascriptGenerator, Order } from 'blockly/javascript'
import { useEffect, useRef } from 'react'

import { useI18n } from '@/app/i18n-provider'
import { emitNamedSceneTimelines, timelineFor } from '@/features/scene-studio/model'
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

export type BlocklyWorkspaceSnapshot = {
  workspace: Record<string, unknown>
  source: string
  generationError?: string
}

export type BlocklyWorkspaceController = {
  load: (workspace: Record<string, unknown>, scenes?: NamedScene[]) => void
  clear: () => void
  focusBlock: (blockId: string) => void
  snapshot: () => BlocklyWorkspaceSnapshot
  setTarget: (target: string) => void
  setScenes: (scenes: NamedScene[]) => void
}

const noScenes: NamedScene[] = []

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
  target,
  locale,
  onChange,
  onReady,
}: {
  initialWorkspace: Record<string, unknown>
  scenes?: NamedScene[]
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
    let active = true
    let workspace: Blockly.WorkspaceSvg | undefined
    let resizeObserver: ResizeObserver | undefined

    const initialize = async () => {
      await setLegacyLocale(locale)
      if (!active) return
      Blockly.setLocale(blocklyMessagesFor(locale))
      if (blocksRegisteredRef.current) {
        defineStackchanBlocks(Blockly)
      } else {
        registerStackchanBlocks(Blockly, javascriptGenerator, Order)
        blocksRegisteredRef.current = true
      }
      let activeTarget = targetRef.current
      let activeScenes = scenesRef.current
      const toolbox = toolboxForTarget(localizedToolbox(), activeTarget)
      workspace = Blockly.inject(host, {
        toolbox,
        renderer: 'zelos',
        grid: { spacing: 24, length: 2, colour: '#cbd5e1', snap: true },
        zoom: { controls: true, wheel: true, startScale: 0.9 },
        trashcan: true,
      })

      const snapshot = (): BlocklyWorkspaceSnapshot => {
        const state = Blockly.serialization.workspaces.save(workspace!) as Record<string, unknown>
        try {
          return { workspace: state, source: generateModSource(javascriptGenerator, workspace, compileWorkspaceScenes) }
        } catch (error) {
          return {
            workspace: state,
            source: '',
            generationError: String(error instanceof Error ? error.message : error),
          }
        }
      }
      const emit = (initial = false) => onChangeRef.current(snapshot(), initial ? { initial } : undefined)
      const applyScenes = (nextScenes: NamedScene[]) => {
        if (nextScenes === activeScenes) return false
        activeScenes = nextScenes
        setWorkspaceScenes(workspace, activeScenes)
        return true
      }
      const load = (state: Record<string, unknown>, nextScenes?: NamedScene[], initial = false) => {
        Blockly.Events.disable()
        try {
          workspace!.clear()
          if (nextScenes) applyScenes(nextScenes)
          Blockly.serialization.workspaces.load(state, workspace!)
        } finally {
          Blockly.Events.enable()
        }
        emit(initial)
      }
      const controller: BlocklyWorkspaceController = {
        load,
        clear: () => {
          workspace!.clear()
          emit()
        },
        focusBlock: (blockId) => {
          const block = workspace!.getBlockById(blockId)
          if (!block) return
          workspace!.centerOnBlock(block.id)
          block.select()
        },
        snapshot,
        setTarget: (nextTarget) => {
          if (nextTarget === activeTarget) return
          activeTarget = nextTarget
          workspace!.updateToolbox(toolboxForTarget(localizedToolbox(), nextTarget))
          emit()
        },
        setScenes: (nextScenes) => {
          if (applyScenes(nextScenes)) emit()
        },
      }

      setWorkspaceScenes(workspace, activeScenes)
      load(initialWorkspaceRef.current, undefined, true)
      workspace.addChangeListener((event) => {
        if (event.isUiEvent) return
        emit()
      })
      resizeObserver = new ResizeObserver(() => Blockly.svgResize(workspace!))
      resizeObserver.observe(host)
      controllerRef.current = controller
      onReadyRef.current(controller)
    }

    void initialize()
    return () => {
      active = false
      resizeObserver?.disconnect()
      controllerRef.current = null
      onReadyRef.current(null)
      workspace?.dispose()
    }
  }, [locale])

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
