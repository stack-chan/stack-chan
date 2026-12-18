import type { Draft } from '@/domain/scene/model'

export { emitNamedSceneTimelines, exportMod, previewMod } from '@/domain/scene/compiler'
export { deleteKey, moveCue, resize, setKey } from '@/domain/scene/editing'
export {
  effects,
  expressions,
  handNames,
  handShapes,
  handsForPreset,
  isGesture,
  poseLimits,
  SceneCueLimitError,
} from '@/domain/scene/model'
export type { Cue, Draft, HandPairState, HandPreset, HandState, NeckPose, Track, Values } from '@/domain/scene/model'
export { indexTimeline, timelineFor } from '@/domain/scene/timeline'
export type { IndexedTimeline, ScenePreviewFrame } from '@/domain/scene/timeline'

export const sample: Draft = {
  durationMs: 6000,
  cues: [
    { atMs: 0, expression: 'NEUTRAL', hands: 'book', effect: null },
    { atMs: 2000, expression: 'DOUBTFUL', hands: 'think', effect: 'thinking' },
    { atMs: 4000, expression: 'HAPPY', hands: 'point', effect: 'idea' },
  ],
}

// The authored tracks from the legacy Scene example.
export const sceneSample: Draft = {
  durationMs: 1600,
  cues: [
    { atMs: 0, expression: 'DOUBTFUL', hands: 'scene-think' },
    { atMs: 500, expression: 'HAPPY', hands: 'scene-open', neck: { yaw: 0.15, pitch: -0.35 }, effect: 'idea' },
    { atMs: 1300, hands: 'none', effect: null },
  ],
}

export const heartSample: Draft = {
  durationMs: 1200,
  cues: [
    { atMs: 0, expression: 'HAPPY', effect: 'heart' },
    { atMs: 600, expression: 'NEUTRAL', effect: null },
  ],
}
