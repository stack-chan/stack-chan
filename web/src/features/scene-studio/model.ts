import type { HandPairState, HandState } from '../../../../firmware/host/modules/ui/components/hands/hand-sprites'
import { Emotion, EmotionNames, type EmotionName } from '../../../../firmware/host/modules/ui/state/face-state'

export type Values = {
  expression: EmotionName
  hands: 'book' | 'think' | 'point' | 'open' | 'none'
  prop: 'book' | 'none'
  effect: 'thinking' | 'idea' | null
}

export type Track = keyof Values
export type Cue = { atMs: number } & Partial<Values>
export type Draft = { durationMs: number; cues: readonly Cue[] }

export const expressions = EmotionNames

export const sample: Draft = {
  durationMs: 6000,
  cues: [
    { atMs: 0, expression: 'NEUTRAL', hands: 'book', prop: 'book', effect: null },
    { atMs: 2000, expression: 'DOUBTFUL', hands: 'think', prop: 'none', effect: 'thinking' },
    { atMs: 4000, expression: 'HAPPY', hands: 'point', prop: 'none', effect: 'idea' },
  ],
}

function hand(shape: HandState['shape'], x: number, y: number, r: number): HandState {
  return { shape, pose: { position: { x, y }, rotation: { r } } }
}

const hands: Record<Values['hands'], HandPairState | null> = {
  book: {
    left: hand('side-open', 96, 193, Math.PI / 4),
    right: hand('side-open', 224, 193, -Math.PI / 4),
  },
  think: { right: hand('point', 206, 168, -Math.PI / 4) },
  point: { right: hand('point', 275, 119, 0) },
  open: {
    left: hand('open', 70, 152, Math.PI / 4),
    right: hand('open', 250, 152, -Math.PI / 4),
  },
  none: null,
}

// A solid-color prop is available to any Host API 9 MOD without a texture resource.
const props = { book: { x: 114, y: 168, width: 92, height: 48, color: 0xc27b43 }, none: null } as const

function validValue(track: string, value: unknown): boolean {
  switch (track) {
    case 'expression':
      return expressions.some((expression) => expression === value)
    case 'hands':
      return typeof value === 'string' && Object.hasOwn(hands, value)
    case 'prop':
      return typeof value === 'string' && Object.hasOwn(props, value)
    case 'effect':
      return value === null || value === 'thinking' || value === 'idea'
    default:
      return false
  }
}

function validateDraft({ durationMs, cues }: Draft): void {
  if (!Number.isInteger(durationMs) || durationMs < 1 || durationMs > 600000) {
    throw new RangeError('Duration must be a whole number from 1 to 600,000 ms.')
  }
  if (!Array.isArray(cues) || cues.length === 0 || cues.length > 256) {
    throw new RangeError('A scene must contain keys at 1–256 distinct times.')
  }
  let previousMs = -1
  for (const cue of cues) {
    if (!cue || typeof cue !== 'object' || Array.isArray(cue) || !Object.hasOwn(cue, 'atMs')) {
      throw new TypeError('A cue must contain a time and at least one track value.')
    }
    if (!Number.isInteger(cue.atMs) || cue.atMs <= previousMs || cue.atMs >= durationMs) {
      throw new RangeError(`Key times must be increasing whole milliseconds from 0 to ${durationMs - 1}.`)
    }
    if (Object.keys(cue).length === 1) throw new TypeError('A cue must contain at least one track value.')
    for (const [track, value] of Object.entries(cue)) {
      if (track !== 'atMs' && !validValue(track, value)) throw new TypeError('A key contains an unsupported value.')
    }
    previousMs = cue.atMs
  }
}

function sortedDraft(durationMs: number, cues: Cue[]): Draft {
  const draft = { durationMs, cues: cues.sort((a, b) => a.atMs - b.atMs) }
  validateDraft(draft)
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

export function setKey(draft: Draft, track: Track, fromMs: number | null, atMs: number, value: Values[Track]): Draft {
  validateDraft(draft)
  if (!validValue(track, value)) throw new TypeError('A key contains an unsupported value.')
  const cues = new Map(draft.cues.map((cue) => [cue.atMs, cue]))
  if (fromMs !== null) removeKey(cues, track, fromMs)
  const target = cues.get(atMs)
  if (target && Object.hasOwn(target, track)) throw new RangeError('This track already has a key at that time.')
  cues.set(atMs, { ...target, atMs, [track]: value })
  return sortedDraft(draft.durationMs, [...cues.values()])
}

export function deleteKey(draft: Draft, track: Track, atMs: number): Draft {
  validateDraft(draft)
  const cues = new Map(draft.cues.map((cue) => [cue.atMs, cue]))
  removeKey(cues, track, atMs)
  return sortedDraft(draft.durationMs, [...cues.values()])
}

export function resize(draft: Draft, durationMs: number): Draft {
  const resized = { ...draft, durationMs }
  validateDraft(resized)
  return resized
}

export function moveCue(draft: Draft, fromMs: number, toMs: number): Draft {
  validateDraft(draft)
  const source = draft.cues.find((cue) => cue.atMs === fromMs)
  if (!source) throw new RangeError('There is no cue at that time.')
  if (toMs === fromMs) return draft
  if (draft.cues.some((cue) => cue.atMs === toMs)) throw new RangeError('There is already a cue at that time.')
  return sortedDraft(
    draft.durationMs,
    draft.cues.map((cue) => (cue === source ? { ...cue, atMs: toMs } : cue))
  )
}

export function timelineFor(draft: Draft) {
  validateDraft(draft)
  return {
    durationMs: draft.durationMs,
    cues: draft.cues.map(({ atMs, expression, hands: handName, prop, effect }) => ({
      atMs,
      frame: {
        ...(expression === undefined ? {} : { expression: Emotion[expression] }),
        ...(handName === undefined ? {} : { hands: hands[handName] }),
        ...(prop === undefined ? {} : { object: props[prop] }),
        ...(effect === undefined ? {} : { effect }),
      },
    })),
  }
}

export type ScenePreviewFrame = ReturnType<typeof timelineFor>['cues'][number]['frame'] & {
  effectStartedMs: number
}

const emptyFrame = { values: {}, frame: { effectStartedMs: 0 } } satisfies {
  values: Partial<Values>
  frame: ScenePreviewFrame
}

export function indexTimeline(draft: Draft) {
  const timeline = timelineFor(draft)
  let values: Partial<Values> = emptyFrame.values
  let frame: ScenePreviewFrame = emptyFrame.frame
  const frames = timeline.cues.map(({ atMs, frame: cue }, index) => {
    const { atMs: _time, ...patch } = draft.cues[index]
    values = { ...values, ...patch }
    frame = { ...frame, ...cue, effectStartedMs: cue.effect === undefined ? frame.effectStartedMs : atMs }
    return { values, frame }
  })
  return {
    at(positionMs: number): { values: Partial<Values>; frame: ScenePreviewFrame } {
      if (!Number.isFinite(positionMs) || positionMs < 0 || positionMs > draft.durationMs) return emptyFrame
      let start = 0
      let end = timeline.cues.length
      while (start < end) {
        const middle = Math.floor((start + end) / 2)
        if (timeline.cues[middle].atMs <= positionMs) start = middle + 1
        else end = middle
      }
      return frames[start - 1] ?? emptyFrame
    },
  }
}

function modSource(draft: Draft, token?: string): string {
  const timeline = JSON.stringify(timelineFor(draft), null, 2)
  const typed = token === undefined
  const typeImport = typed ? "\nimport type { Timeline } from 'stackchan/scene'" : ''
  const typeAnnotation = typed ? ': Timeline' : ''
  const reportError = typed
    ? `const reportError = (code: string) => {
      if (!context.lifecycle.closed) context.log.error('[scene-studio] ' + code)
    }`
    : `const prefix = ${JSON.stringify(`[scene-studio:${token}] `)}
    const reportError = (code) => trace(prefix + 'error ' + code + '\\n')`
  const start = typed ? '' : "\n      trace(prefix + 'started\\n')"
  const finish = typed ? '' : "\n      trace(prefix + 'finished\\n')"
  return `import { defineMod } from 'mod-kit'${typeImport}

const timeline${typeAnnotation} = ${timeline}

export default defineMod({
  setup(context) {
    ${reportError}
    const play = async () => {
      const created = context.scene.create(timeline)
      if (created.ok === false) return reportError(created.error.code)
      const scene = created.value
      const started = await scene.start()
      if (started.ok === false) return reportError(started.error.code)${start}
      const result = await scene.play()
      if (result.ok === false) return reportError(result.error.code)${finish}
    }
    void play().catch(() => reportError('output-failed'))
  },
})
`
}

export function exportMod(draft: Draft): string {
  return modSource(draft)
}

export function previewMod(draft: Draft, token: string): string {
  if (typeof token !== 'string' || token.length === 0 || /[^A-Za-z0-9-]/.test(token)) {
    throw new TypeError('A preview token must use ASCII letters, digits or hyphens.')
  }
  return modSource(draft, token)
}
