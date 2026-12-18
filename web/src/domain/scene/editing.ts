import { validateDraft, validValue, type Cue, type Draft, type Track, type Values } from './model'
import { timelineFor } from './timeline'

function sortedDraft(durationMs: number, cues: Cue[]): Draft {
  const draft = { durationMs, cues: cues.sort((a, b) => a.atMs - b.atMs) }
  timelineFor(draft)
  return draft
}

function removeKey(cues: Map<number, Cue>, track: Track, atMs: number): void {
  const cue = cues.get(atMs)
  if (!cue || !Object.hasOwn(cue, track) || !validValue(track, cue[track])) {
    throw new RangeError('There is no key on this track at that time.')
  }
  const remaining = { ...cue }
  delete remaining[track]
  if (Object.keys(remaining).length === 1) cues.delete(atMs)
  else cues.set(atMs, remaining)
}

export function setKey(
  draft: Draft,
  track: Track,
  fromMs: number | null,
  atMs: number,
  value: Values[Track],
  durationMs = draft.durationMs
): Draft {
  validateDraft(draft)
  if (!validValue(track, value)) throw new TypeError('A key contains an unsupported value.')
  const cues = new Map(draft.cues.map((cue) => [cue.atMs, cue]))
  if (fromMs !== null) removeKey(cues, track, fromMs)
  const target = cues.get(atMs)
  if (target && Object.hasOwn(target, track)) throw new RangeError('This track already has a key at that time.')
  cues.set(atMs, { ...target, atMs, [track]: value })
  return sortedDraft(durationMs, [...cues.values()])
}

export function deleteKey(draft: Draft, track: Track, atMs: number): Draft {
  validateDraft(draft)
  const cues = new Map(draft.cues.map((cue) => [cue.atMs, cue]))
  removeKey(cues, track, atMs)
  return sortedDraft(draft.durationMs, [...cues.values()])
}

export function resize(draft: Draft, durationMs: number): Draft {
  const resized = { ...draft, durationMs }
  timelineFor(resized)
  return resized
}

export function moveCue(draft: Draft, fromMs: number, toMs: number, durationMs = draft.durationMs): Draft {
  validateDraft(draft)
  const source = draft.cues.find((cue) => cue.atMs === fromMs)
  if (!source) throw new RangeError('There is no cue at that time.')
  if (toMs === fromMs) return durationMs === draft.durationMs ? draft : resize(draft, durationMs)
  if (draft.cues.some((cue) => cue.atMs === toMs)) throw new RangeError('There is already a cue at that time.')
  return sortedDraft(
    durationMs,
    draft.cues.map((cue) => (cue === source ? { ...cue, atMs: toMs } : cue))
  )
}
