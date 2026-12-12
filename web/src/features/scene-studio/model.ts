import type { HandPairState, HandState } from '../../../../firmware/host/modules/ui/components/hands/hand-sprites'
import { Emotion, EmotionNames, type EmotionName } from '../../../../firmware/host/modules/ui/state/face-state'

export type Keyframe = {
  atMs: number
  expression: EmotionName
  hands: 'book' | 'think' | 'point' | 'open' | 'none'
  prop: 'book' | 'none'
  effect: 'thinking' | 'idea' | null
}

export const durationMs = 6000
export const expressions = EmotionNames

export const sample: readonly Keyframe[] = [
  { atMs: 0, expression: 'NEUTRAL', hands: 'book', prop: 'book', effect: null },
  { atMs: 2000, expression: 'DOUBTFUL', hands: 'think', prop: 'none', effect: 'thinking' },
  { atMs: 4000, expression: 'HAPPY', hands: 'point', prop: 'none', effect: 'idea' },
]

function hand(shape: HandState['shape'], x: number, y: number, r: number): HandState {
  return { shape, pose: { position: { x, y }, rotation: { r } } }
}

const hands: Record<Keyframe['hands'], HandPairState | null> = {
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

function validateKeys(keys: readonly Keyframe[]): void {
  if (!Array.isArray(keys) || keys.length === 0 || keys.length > 256) {
    throw new RangeError('A scene must contain 1–256 keys.')
  }
  let previousMs = -1
  for (const key of keys) {
    if (!key || !Number.isInteger(key.atMs) || key.atMs <= previousMs || key.atMs >= durationMs) {
      throw new RangeError(`Key times must be increasing whole milliseconds from 0 to ${durationMs - 1}.`)
    }
    if (
      !expressions.includes(key.expression) ||
      typeof key.hands !== 'string' ||
      !Object.hasOwn(hands, key.hands) ||
      typeof key.prop !== 'string' ||
      !Object.hasOwn(props, key.prop) ||
      (key.effect !== null && key.effect !== 'thinking' && key.effect !== 'idea')
    ) {
      throw new TypeError('A key contains an unsupported value.')
    }
    previousMs = key.atMs
  }
}

export function frameAt(keys: readonly Keyframe[], positionMs: number): Keyframe | undefined {
  if (!Number.isFinite(positionMs) || positionMs < 0 || positionMs > durationMs) return
  for (let index = keys.length - 1; index >= 0; index--) {
    const key = keys[index]
    if (key.atMs <= positionMs) return key
  }
}

export function timelineFor(keys: readonly Keyframe[]) {
  validateKeys(keys)
  return {
    durationMs,
    cues: keys.map((key) => ({
      atMs: key.atMs,
      frame: {
        expression: Emotion[key.expression],
        hands: hands[key.hands],
        object: props[key.prop],
        effect: key.effect,
      },
    })),
  }
}

export function exportMod(keys: readonly Keyframe[]): string {
  const timeline = JSON.stringify(timelineFor(keys), null, 2)
  return `import { defineMod } from 'mod-kit'
import type { Timeline } from 'stackchan/scene'

const timeline: Timeline = ${timeline}

export default defineMod({
  setup(context) {
    const created = context.scene.create(timeline)
    if (created.ok === false) {
      context.log.error(\`[scene-studio] create: \${created.error.code}\`)
      return
    }
    void created.value.play().then((result) => {
      if (result.ok === false && !context.lifecycle.closed) {
        context.log.error(\`[scene-studio] play: \${result.error.code}\`)
      }
    })
  },
})
`
}
