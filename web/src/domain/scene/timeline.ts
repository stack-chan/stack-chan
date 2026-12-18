import { Emotion } from '../../../../firmware/host/modules/ui/state/face-state'

import { framesForGesture, isGesture, type GestureObject } from './hand-prop-sprites'
import {
  copyHands,
  handsForPreset,
  maxCues,
  SceneCueLimitError,
  validateDraft,
  type Draft,
  type HandPairState,
  type NeckPose,
  type Values,
} from './model'

// Solid-color props do not require a texture resource.
const book = { x: 114, y: 168, width: 92, height: 48, color: 0xc27b43 } as const
const idea = { x: 237, y: 117, width: 18, height: 20, color: 0xff7600 } as const

type SceneFrame = {
  expression?: Emotion
  hands?: HandPairState | null
  object?: typeof book | typeof idea | GestureObject | null
  neck?: NeckPose
  effect?: Values['effect']
}

export function timelineFor(draft: Draft) {
  validateDraft(draft)
  const handKeys = draft.cues.filter((cue) => cue.hands !== undefined)
  const frames = new Map<number, SceneFrame>()
  let nextHandIndex = 0

  for (const { atMs, expression, hands: handValue, neck, effect } of draft.cues) {
    const frame = frames.get(atMs) ?? {}
    if (expression !== undefined) frame.expression = Emotion[expression]
    if (neck !== undefined) frame.neck = { yaw: neck.yaw, pitch: neck.pitch }
    if (effect !== undefined) frame.effect = effect

    if (handValue !== undefined) {
      const nextHandMs = handKeys[++nextHandIndex]?.atMs ?? draft.durationMs
      if (isGesture(handValue)) {
        // Atlas frames include their own hands. The last frame holds until the next hand key.
        frame.hands = null
        for (const { offsetMs, object } of framesForGesture(handValue)) {
          const stepMs = atMs + offsetMs
          if (stepMs >= nextHandMs) break
          if (offsetMs === 0) frame.object = object
          else frames.set(stepMs, { object })
        }
      } else {
        frame.hands = typeof handValue === 'string' ? handsForPreset(handValue) : copyHands(handValue)
        frame.object = handValue === 'book' ? book : handValue === 'scene-open' ? idea : null
      }
    }
    frames.set(atMs, frame)
  }
  if (frames.size > maxCues) {
    throw new SceneCueLimitError('The scene exceeds the Host limit of 256 cues after expanding gestures.')
  }
  return {
    durationMs: draft.durationMs,
    cues: [...frames].sort(([a], [b]) => a - b).map(([atMs, frame]) => ({ atMs, frame })),
  }
}

export type CompiledTimeline = ReturnType<typeof timelineFor>
export type ScenePreviewFrame = SceneFrame & {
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

export type IndexedTimeline = ReturnType<typeof indexTimeline>
