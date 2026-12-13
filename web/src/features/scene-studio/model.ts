import { EMOTICON_KEYS, type EmoticonKey } from '../../../../firmware/host/modules/ui/components/effects/emoticon-keys'
import type { HandPairState, HandState } from '../../../../firmware/host/modules/ui/components/hands/hand-sprites'
import { Emotion, EmotionNames, type EmotionName } from '../../../../firmware/host/modules/ui/state/face-state'

import { framesForGesture, type Gesture, type GestureObject, gestures, isGesture } from './hand-prop-sprites'

export { isGesture }

export type Values = {
  expression: EmotionName
  hands: keyof typeof hands
  prop: keyof typeof props | Gesture
  effect: EmoticonKey | null
}

export type Track = keyof Values
export type Cue = { atMs: number } & Partial<Values>
export type Draft = { durationMs: number; cues: readonly Cue[] }

const maxCues = 256

export class SceneCueLimitError extends RangeError {}

export const expressions = EmotionNames
export const effects = EMOTICON_KEYS

export const sample: Draft = {
  durationMs: 6000,
  cues: [
    { atMs: 0, expression: 'NEUTRAL', hands: 'book', prop: 'book', effect: null },
    { atMs: 2000, expression: 'DOUBTFUL', hands: 'think', prop: 'none', effect: 'thinking' },
    { atMs: 4000, expression: 'HAPPY', hands: 'point', prop: 'none', effect: 'idea' },
  ],
}

// The visual tracks from the legacy Scene example, without the physical neck.
export const sceneSample: Draft = {
  durationMs: 1600,
  cues: [
    { atMs: 0, expression: 'DOUBTFUL', hands: 'scene-think' },
    { atMs: 500, expression: 'HAPPY', hands: 'scene-open', prop: 'scene-idea', effect: 'idea' },
    { atMs: 1300, hands: 'none', prop: 'none', effect: null },
  ],
}

export const heartSample: Draft = {
  durationMs: 1200,
  cues: [
    { atMs: 0, expression: 'HAPPY', effect: 'heart' },
    { atMs: 600, expression: 'NEUTRAL', effect: null },
  ],
}

function hand(shape: HandState['shape'], x: number, y: number, r: number): HandState {
  return { shape, pose: { position: { x, y }, rotation: { r } } }
}

const hands = {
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
  fist: { right: hand('fist', 249, 152, 0) },
  peace: { right: hand('peace', 249, 152, 0) },
  'side-open': { right: hand('side-open', 249, 152, 0) },
  'scene-think': { right: hand('point', 236, 160, -0.75) },
  'scene-open': { right: hand('open', 246, 150, 0) },
} satisfies Record<string, HandPairState | null>

// Solid-color props do not require a texture resource.
const props = {
  book: { x: 114, y: 168, width: 92, height: 48, color: 0xc27b43 },
  none: null,
  'scene-idea': { x: 237, y: 117, width: 18, height: 20, color: 0xff7600 },
} as const

export const handNames = Object.keys(hands) as Values['hands'][]
export const propNames = [...(Object.keys(props) as (keyof typeof props)[]), ...gestures]

type SceneFrame = {
  expression?: Emotion
  hands?: HandPairState | null
  object?: (typeof props)[keyof typeof props] | GestureObject
  effect?: Values['effect']
}

function validValue(track: string, value: unknown): boolean {
  switch (track) {
    case 'expression':
      return expressions.some((expression) => expression === value)
    case 'hands':
      return typeof value === 'string' && Object.hasOwn(hands, value)
    case 'prop':
      return typeof value === 'string' && (Object.hasOwn(props, value) || isGesture(value))
    case 'effect':
      return value === null || effects.some((effect) => effect === value)
    default:
      return false
  }
}

function validateDraft({ durationMs, cues }: Draft): void {
  if (!Number.isInteger(durationMs) || durationMs < 1 || durationMs > 600000) {
    throw new RangeError('Duration must be a whole number from 1 to 600,000 ms.')
  }
  if (Array.isArray(cues) && cues.length > maxCues) {
    throw new SceneCueLimitError('The scene exceeds the Host limit of 256 cues.')
  }
  if (!Array.isArray(cues) || cues.length === 0) {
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
  timelineFor(resized)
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
  const propKeys = draft.cues.filter((cue) => cue.prop !== undefined)
  const frames = new Map<number, SceneFrame>()
  let nextPropIndex = 0
  let gestureActive = false
  let underlyingHands: Values['hands'] | undefined

  for (const { atMs, expression, hands: handName, prop, effect } of draft.cues) {
    const frame = frames.get(atMs) ?? {}
    if (expression !== undefined) frame.expression = Emotion[expression]
    if (effect !== undefined) frame.effect = effect
    if (handName !== undefined) underlyingHands = handName

    const wasGesture: boolean = gestureActive
    if (prop !== undefined) {
      const nextPropMs = propKeys[++nextPropIndex]?.atMs ?? draft.durationMs
      const isNewGesture = isGesture(prop)
      gestureActive = isNewGesture
      if (isNewGesture) {
        // Emit one cycle. Its last frame holds until the next prop key or scene end.
        for (const { offsetMs, object } of framesForGesture(prop)) {
          const stepMs = atMs + offsetMs
          if (stepMs >= nextPropMs) break
          if (offsetMs === 0) frame.object = object
          else frames.set(stepMs, { object })
        }
      } else {
        frame.object = props[prop]
      }
    }
    // Atlas frames include their own hands. Preserve the authored pose for when the gesture clears.
    if (handName !== undefined || wasGesture !== gestureActive) {
      frame.hands = gestureActive || underlyingHands === undefined ? null : hands[underlyingHands]
    }
    frames.set(atMs, frame)
  }
  if (frames.size > maxCues) {
    throw new SceneCueLimitError('The scene exceeds the Host limit of 256 cues after expanding prop animations.')
  }
  return {
    durationMs: draft.durationMs,
    cues: [...frames].sort(([a], [b]) => a - b).map(([atMs, frame]) => ({ atMs, frame })),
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
  let authoredIndex = 0
  const frames = timeline.cues.map(({ atMs, frame: cue }) => {
    const authoredCue = draft.cues[authoredIndex]
    if (authoredCue?.atMs === atMs) {
      const { atMs: _time, ...patch } = authoredCue
      values = { ...values, ...patch }
      authoredIndex++
    }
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
  const timeline = timelineFor(draft)
  const typed = token === undefined
  // Keep reused atlas frames out of the cue literals to bound repeated bytecode and data.
  const sprites = new Map<GestureObject, number>()
  const cues = timeline.cues.map(({ atMs, frame }) => {
    const fields = Object.entries(frame).map(([key, value]) => {
      if (key === 'object' && frame.object && 'layers' in frame.object) {
        const index = sprites.get(frame.object) ?? sprites.size
        sprites.set(frame.object, index)
        return `object: spriteFrames[${index}]`
      }
      return `${key}: ${JSON.stringify(value)}`
    })
    return `    { atMs: ${atMs}, frame: { ${fields.join(', ')} } }`
  })
  const typeImport = typed
    ? `\nimport type { ${sprites.size ? 'SceneObject, ' : ''}Timeline } from 'stackchan/scene'`
    : ''
  const spriteSource = sprites.size
    ? `// Prop animations require the five hand-props-*.png resources and a Host with Scene object layers.
const spriteFrames${typed ? ': readonly SceneObject[]' : ''} = ${JSON.stringify([...sprites.keys()], null, 2)}

`
    : ''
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

${spriteSource}const timeline${typeAnnotation} = {
  durationMs: ${timeline.durationMs},
  cues: [
${cues.join(',\n')},
  ],
}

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
