import { EMOTICON_KEYS, type EmoticonKey } from '../../../../firmware/host/modules/ui/components/effects/emoticon-keys'
import type { HandPairState, HandState } from '../../../../firmware/host/modules/ui/components/hands/hand-sprites'
import { EmotionNames, type EmotionName } from '../../../../firmware/host/modules/ui/state/face-state'

import { type Gesture, gestures, isGesture } from './hand-prop-sprites'

export { isGesture }
export type { HandPairState, HandState }

export type NeckPose = Readonly<{ yaw: number; pitch: number }>

export type HandPreset = keyof typeof hands | Gesture

export type Values = {
  expression: EmotionName
  hands: HandPreset | HandPairState
  neck: NeckPose
  effect: EmoticonKey | null
}

export type Track = keyof Values
export type Cue = { atMs: number } & Partial<Values>
export type Draft = { durationMs: number; cues: readonly Cue[] }

export const maxCues = 256

export class SceneCueLimitError extends RangeError {}

export const expressions = EmotionNames
export const effects = EMOTICON_KEYS
export const handShapes = [
  'fist',
  'point',
  'peace',
  'open',
  'side-open',
] as const satisfies readonly HandState['shape'][]

// Match the Host Scene runtime's coordinate and rotation bounds.
export const poseLimits = {
  x: [-320, 640],
  y: [-240, 480],
  r: [-2 * Math.PI, 2 * Math.PI],
  yaw: [-Math.PI, Math.PI],
  pitch: [-Math.PI / 2, Math.PI / 2],
} as const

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

export const handNames: readonly HandPreset[] = [...(Object.keys(hands) as (keyof typeof hands)[]), ...gestures]

export function handsForPreset(name: HandPreset): HandPairState | null {
  return isGesture(name) ? null : hands[name]
}

function hasFields(value: unknown, keys: readonly string[]): value is Record<string, unknown> {
  if (!value || typeof value !== 'object') return false
  const prototype = Object.getPrototypeOf(value)
  return (prototype === Object.prototype || prototype === null) && Object.keys(value).every((key) => keys.includes(key))
}

function inRange(value: unknown, [min, max]: readonly [number, number]): boolean {
  return typeof value === 'number' && value >= min && value <= max
}

function validHand(value: unknown): boolean {
  if (value === undefined) return true
  if (!hasFields(value, ['shape', 'pose']) || !handShapes.some((shape) => shape === value.shape)) return false
  const { pose } = value
  if (!hasFields(pose, ['position', 'rotation'])) return false
  const { position, rotation } = pose
  return (
    hasFields(position, ['x', 'y']) &&
    inRange(position.x, poseLimits.x) &&
    inRange(position.y, poseLimits.y) &&
    hasFields(rotation, ['r']) &&
    inRange(rotation.r, poseLimits.r)
  )
}

export function copyHands(value: HandPairState): HandPairState | null {
  const { left, right } = value
  return left || right
    ? {
        ...(left && { left: hand(left.shape, left.pose.position.x, left.pose.position.y, left.pose.rotation.r) }),
        ...(right && { right: hand(right.shape, right.pose.position.x, right.pose.position.y, right.pose.rotation.r) }),
      }
    : null
}

export function validValue(track: string, value: unknown): boolean {
  switch (track) {
    case 'expression':
      return expressions.some((expression) => expression === value)
    case 'hands':
      return typeof value === 'string'
        ? Object.hasOwn(hands, value) || isGesture(value)
        : hasFields(value, ['left', 'right']) && validHand(value.left) && validHand(value.right)
    case 'neck':
      return (
        hasFields(value, ['yaw', 'pitch']) &&
        inRange(value.yaw, poseLimits.yaw) &&
        inRange(value.pitch, poseLimits.pitch)
      )
    case 'effect':
      return value === null || effects.some((effect) => effect === value)
    default:
      return false
  }
}

export function validateDraft({ durationMs, cues }: Draft): void {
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
