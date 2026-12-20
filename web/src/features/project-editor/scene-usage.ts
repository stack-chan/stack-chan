import type * as Blockly from 'blockly'
import { Procedures } from 'blockly'
import { EVENT_BLOCKS } from '../../../editor/project-validator.mjs'

export const namedSceneBlock = 'stackchan_play_named_scene'

export type SceneUse = { blockId: string; events: string[] }
export type SceneUses = ReadonlyMap<string, readonly SceneUse[]>

export function findSceneUses(workspace: Blockly.Workspace): SceneUses {
  const uses = new Map<string, SceneUse[]>()
  const byBlock = new Map<string, SceneUse>()
  for (const block of workspace.getBlocksByType(namedSceneBlock, false)) {
    const sceneId: unknown = block.getFieldValue('SCENE_ID')
    if (typeof sceneId !== 'string' || !sceneId) continue
    const use = { blockId: block.id, events: [] }
    let group = uses.get(sceneId)
    if (!group) uses.set(sceneId, (group = []))
    group.push(use)
    byBlock.set(block.id, use)
  }

  for (const event of workspace.getTopBlocks(true)) {
    if (!EVENT_BLOCKS.has(event.type) || !event.isEnabled()) continue
    const body = event.getInputTargetBlock('DO')
    if (!body) continue
    const label = event.inputList
      .flatMap(({ fieldRow }) => fieldRow.map((field) => field.getText()))
      .filter(Boolean)
      .join(' ')
    const visited = new Set<string>()
    const pending = [body]
    for (let block = pending.pop(); block; block = pending.pop()) {
      if (visited.has(block.id)) continue
      visited.add(block.id)
      // Blockly skips a disabled block's inputs but still generates its following statements.
      const next = block.getNextBlock()
      if (next) pending.push(next)
      if (!block.isEnabled()) continue
      byBlock.get(block.id)?.events.push(label)
      pending.push(...block.getChildren(false).filter((child) => child !== next))
      if (block.type === 'procedures_callnoreturn' || block.type === 'procedures_callreturn') {
        const definition = Procedures.getDefinition(block.getFieldValue('NAME'), workspace)
        if (definition) pending.push(definition)
      }
    }
  }

  return uses
}
