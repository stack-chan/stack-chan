import { deleteKey, moveCue, resize, setKey } from './editing'
import { type Draft, SceneCueLimitError, type Track, type Values } from './model'
import { indexTimeline } from './timeline'

export type KeySelection = { kind: 'key'; track: Track; atMs: number } | { kind: 'group'; atMs: number }
export type Selection = KeySelection | { kind: 'track'; track: Track }

export type KeyError = 'time' | 'collision' | 'value' | 'add' | 'delete' | 'limit'
export type DurationError = 'duration' | 'limit'

export type SceneCommand =
  | { kind: 'move'; source: KeySelection; atMs: number; durationMs?: number }
  | { kind: 'add' | 'edit'; track: Track; atMs: number; value: Values[Track] }
  | { kind: 'delete'; track: Track; atMs: number }
  | { kind: 'resize'; durationMs: number }

type CommandResult =
  | { ok: true; draft: Draft; selection?: Selection }
  | { ok: false; field: 'key'; error: KeyError }
  | { ok: false; field: 'duration'; error: DurationError }

const defaults: Values = {
  expression: 'NEUTRAL',
  hands: 'none',
  neck: { yaw: 0, pitch: 0 },
  effect: null,
}

export function valueForNewKey(draft: Draft, track: Track, atMs: number): Values[Track] {
  const value = indexTimeline(draft).at(atMs).values[track]
  return value === undefined ? defaults[track] : value
}

export function initialSelection(draft: Draft): Selection {
  const cue = draft.cues[0]
  return cue.expression === undefined
    ? { kind: 'group', atMs: cue.atMs }
    : { kind: 'key', track: 'expression', atMs: cue.atMs }
}

export function isTrack(value: unknown): value is Track {
  return typeof value === 'string' && Object.hasOwn(defaults, value)
}

const invalidDuration = { ok: false, field: 'duration', error: 'duration' } as const
const invalidTime = { ok: false, field: 'key', error: 'time' } as const
const collision = { ok: false, field: 'key', error: 'collision' } as const
const durationInRange = (ms: number) => Number.isInteger(ms) && ms >= 1 && ms <= 600000
const timeInRange = (ms: number, duration: number) => Number.isInteger(ms) && ms >= 0 && ms < duration

export function applySceneCommand(draft: Draft, command: SceneCommand): CommandResult {
  try {
    switch (command.kind) {
      case 'move': {
        const { source, atMs, durationMs = draft.durationMs } = command
        if (!durationInRange(durationMs)) return invalidDuration
        if (!timeInRange(atMs, durationMs)) {
          return durationMs < draft.durationMs && timeInRange(atMs, draft.durationMs) ? invalidDuration : invalidTime
        }
        const sourceCue = draft.cues.find((cue) => cue.atMs === source.atMs)
        const targetCue = draft.cues.find((cue) => cue.atMs === atMs)
        if (!sourceCue || (source.kind === 'key' && sourceCue[source.track] === undefined)) return invalidTime
        if (
          sourceCue !== targetCue &&
          targetCue &&
          (source.kind === 'group' || targetCue[source.track] !== undefined)
        ) {
          return collision
        }
        if (
          draft.cues.some(
            (cue) =>
              cue.atMs >= durationMs && (cue !== sourceCue || (source.kind === 'key' && Object.keys(cue).length > 2))
          )
        ) {
          return invalidDuration
        }
        const selection = { ...source, atMs }
        if (atMs === source.atMs) {
          return { ok: true, draft: durationMs === draft.durationMs ? draft : resize(draft, durationMs), selection }
        }
        return {
          ok: true,
          draft:
            source.kind === 'group'
              ? moveCue(draft, source.atMs, atMs, durationMs)
              : setKey(draft, source.track, source.atMs, atMs, sourceCue[source.track]!, durationMs),
          selection,
        }
      }
      case 'resize':
        return { ok: true, draft: command.durationMs === draft.durationMs ? draft : resize(draft, command.durationMs) }
      case 'add':
      case 'edit': {
        const { track, atMs, value } = command
        if (command.kind === 'edit' && Object.is(value, draft.cues.find((cue) => cue.atMs === atMs)?.[track])) {
          return { ok: true, draft }
        }
        return {
          ok: true,
          draft: setKey(draft, track, command.kind === 'add' ? null : atMs, atMs, value),
          selection: { kind: 'key', track, atMs },
        }
      }
      case 'delete': {
        const { track, atMs } = command
        return { ok: true, draft: deleteKey(draft, track, atMs), selection: { kind: 'track', track } }
      }
    }
  } catch (error) {
    if (command.kind === 'resize') {
      return { ok: false, field: 'duration', error: error instanceof SceneCueLimitError ? 'limit' : 'duration' }
    }
    const kind = { move: 'time', add: 'add', edit: 'value', delete: 'delete' } as const
    return { ok: false, field: 'key', error: error instanceof SceneCueLimitError ? 'limit' : kind[command.kind] }
  }
}
