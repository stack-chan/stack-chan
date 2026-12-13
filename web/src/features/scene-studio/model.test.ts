import { execFileSync } from 'node:child_process'
import { resolve } from 'node:path'
import { describe, expect, it } from 'vitest'
import { Emotion } from '../../../../firmware/host/modules/ui/state/face-state'
import {
  deleteKey,
  type Cue,
  type Draft,
  exportMod,
  handNames,
  type HandPairState,
  heartSample,
  indexTimeline,
  isGesture,
  moveCue,
  previewMod,
  poseLimits,
  resize,
  sample,
  SceneCueLimitError,
  sceneSample,
  setKey,
  timelineFor,
  type Track,
} from './model'

const freeHands: HandPairState = {
  left: { shape: 'fist', pose: { position: { x: -320, y: 480 }, rotation: { r: -2 * Math.PI } } },
  right: { shape: 'point', pose: { position: { x: 640, y: -240 }, rotation: { r: 2 * Math.PI } } },
}

const sparse: Draft = {
  durationMs: 6000,
  cues: [
    { atMs: 125, expression: 'NEUTRAL', hands: 'book' },
    { atMs: 2000, effect: 'thinking' },
    { atMs: 2500, expression: 'SAD', hands: 'open' },
    { atMs: 5999, expression: 'HAPPY', hands: 'none', effect: null },
  ],
}

function frameAt(draft: Draft, positionMs: number) {
  return indexTimeline(draft).at(positionMs).values
}

function runExport(draft: Draft, token: string, positions: number[]) {
  const script = resolve('scene-studio/check-export.mjs')
  const output = execFileSync(process.execPath, ['--experimental-transform-types', script], {
    encoding: 'utf8',
    input: JSON.stringify({ source: exportMod(draft), preview: previewMod(draft, token), positions }),
  })
  return JSON.parse(output)
}

describe('Scene Studio model', () => {
  it('holds each track independently across its own inclusive key boundaries', () => {
    expect(frameAt(sparse, 0)).toEqual({})
    expect(frameAt(sparse, 124.999)).toEqual({})
    expect(frameAt(sparse, 125)).toEqual({ expression: 'NEUTRAL', hands: 'book' })
    expect(frameAt(sparse, 2499.999)).toEqual({
      expression: 'NEUTRAL',
      hands: 'book',
      effect: 'thinking',
    })
    expect(frameAt(sparse, 2500)).toEqual({ expression: 'SAD', hands: 'open', effect: 'thinking' })
    expect(frameAt(sparse, 6000)).toEqual({ expression: 'HAPPY', hands: 'none', effect: null })
    expect(frameAt(sparse, 6001)).toEqual({})
    expect(frameAt(sparse, Number.NaN)).toEqual({})
  })

  it('moves, adds, updates, and deletes only the selected track', () => {
    const moved = setKey(sparse, 'expression', 125, 2000, 'SLEEPY')
    expect(moved.cues.slice(0, 2)).toEqual([
      { atMs: 125, hands: 'book' },
      { atMs: 2000, expression: 'SLEEPY', effect: 'thinking' },
    ])
    const updated = setKey(moved, 'effect', 2000, 2000, 'idea')
    expect(frameAt(updated, 2000)).toEqual({ expression: 'SLEEPY', hands: 'book', effect: 'idea' })
    const added = setKey(updated, 'hands', null, 1500, 'none')
    expect(frameAt(added, 1500)).toEqual({ hands: 'none' })
    const removed = deleteKey(added, 'hands', 1500)
    expect(removed).toEqual(updated)
    expect(frameAt(removed, 1500)).toEqual({ hands: 'book' })
    expect(frameAt(sparse, 1500)).toEqual({ expression: 'NEUTRAL', hands: 'book' })
  })

  it('moves all keys together when a cue is moved', () => {
    const moved = moveCue(sparse, 125, 2400)
    expect(moved.cues.slice(0, 2)).toEqual([
      { atMs: 2000, effect: 'thinking' },
      { atMs: 2400, expression: 'NEUTRAL', hands: 'book' },
    ])
    expect(frameAt(moved, 2300)).toEqual({ effect: 'thinking' })
  })

  it('rejects collisions, missing keys and operations that would remove the last key', () => {
    expect(() => setKey(sparse, 'expression', 125, 2500, 'SLEEPY')).toThrow(RangeError)
    expect(() => setKey(sparse, 'effect', null, 2000, null)).toThrow(RangeError)
    expect(() => setKey(sparse, 'effect', 125, 2000, null)).toThrow(RangeError)
    expect(() => setKey(sparse, 'hands', null, 1000, 'HAPPY')).toThrow(TypeError)
    expect(() => deleteKey(sparse, 'effect', 125)).toThrow(RangeError)
    expect(() => deleteKey(sparse, 'atMs' as Track, 125)).toThrow(RangeError)
    expect(() => deleteKey({ durationMs: 1, cues: [{ atMs: 0, effect: null }] }, 'effect', 0)).toThrow(RangeError)
    expect(() => moveCue(sparse, 125, 2000)).toThrow(RangeError)
    expect(() => moveCue(sparse, 2001, 3000)).toThrow(RangeError)
    expect(() => moveCue(sparse, 125, 6000)).toThrow(RangeError)
  })

  it('counts simultaneous track keys as one cue toward the host limit', () => {
    const full: Draft = { durationMs: 257, cues: Array.from({ length: 256 }, (_, atMs) => ({ atMs, effect: null })) }
    expect(setKey(full, 'hands', null, 255, 'open').cues.at(-1)).toEqual({ atMs: 255, hands: 'open', effect: null })
    expect(() => setKey(full, 'hands', null, 256, 'open')).toThrow(RangeError)
  })

  it('resizes duration only when all keys remain strictly before the endpoint', () => {
    expect(resize(sparse, 600000)).toEqual({ ...sparse, durationMs: 600000 })
    expect(() => resize(sparse, 5999)).toThrow(RangeError)
    expect(() => resize(sparse, 600001)).toThrow(RangeError)
    expect(() => resize(sparse, 6500.5)).toThrow(RangeError)
    expect(() => resize(sparse, 0)).toThrow(RangeError)
    expect(resize({ durationMs: 2, cues: [{ atMs: 0, effect: null }] }, 1).durationMs).toBe(1)
  })

  it.each(
    [
      [],
      [{ atMs: -1, effect: null }],
      [{ atMs: 0.5, effect: null }],
      [{ atMs: Number.NaN, effect: null }],
      [{ atMs: 6000, effect: null }],
      [
        { atMs: 0, effect: null },
        { atMs: 0, hands: 'none' },
      ],
      [sparse.cues[1], sparse.cues[0]],
      Array.from({ length: 257 }, (_, atMs) => ({ atMs, effect: null })),
    ].map((cues) => [cues as Cue[]])
  )('rejects invalid times or distinct cue counts %#', (cues) => {
    expect(() => timelineFor({ durationMs: 6000, cues })).toThrow(RangeError)
  })

  it.each([
    {},
    { durationMs: 99 },
    { expression: 'EXCITED' },
    { hands: 'wave' },
    { hands: '__proto__' },
    { hands: ['book'] },
    { prop: 'uploaded-texture' },
    { hands: null },
    { hands: { right: { shape: 'wave', pose: { position: { x: 0, y: 0 }, rotation: { r: 0 } } } } },
    { hands: { right: { shape: 'open', pose: { position: { x: 641, y: 0 }, rotation: { r: 0 } } } } },
    { hands: { left: { shape: 'open', pose: { position: { x: 100, y: -241 }, rotation: { r: 0 } } } } },
    { hands: { left: { shape: 'open', pose: { position: { x: 100, y: 0 }, rotation: { r: 7 } } } } },
    { hands: { left: { shape: 'open', pose: { position: { x: 100, y: 0 }, rotation: { r: Infinity } } } } },
    { hands: { right: { shape: 'open', pose: { position: { x: 100, y: 0 } } } } },
    { hands: { left: null } },
    { neck: null },
    { neck: { yaw: 0 } },
    { neck: { yaw: 181, pitch: 0 } },
    { neck: { yaw: 0, pitch: -2 } },
    { neck: { yaw: NaN, pitch: 0 } },
    { neck: { yaw: 0, pitch: Infinity } },
    { effect: 'sparkle' },
    { effect: undefined },
  ])('rejects unsupported runtime values %j', (patch) => {
    const cue = { atMs: 0, ...patch } as Cue
    expect(() => exportMod({ durationMs: 1, cues: [cue] })).toThrow(TypeError)
  })

  it('sends only authored channels and represents a clear as a firmware null', () => {
    const [reading, , idea] = timelineFor(sample).cues
    expect(reading.frame.hands).toMatchObject({ left: { shape: 'side-open' }, right: { shape: 'side-open' } })
    expect(reading.frame.object).toMatchObject({ width: expect.any(Number), height: expect.any(Number) })
    expect(reading.frame.object).not.toHaveProperty('texture')
    expect(idea.frame.hands?.left).toBeUndefined()
    expect(idea.frame.hands?.right?.shape).toBe('point')
    expect(timelineFor(sparse).cues[1].frame).toEqual({ effect: 'thinking' })
    expect(timelineFor(sparse).cues[3].frame).toEqual({
      expression: Emotion.HAPPY,
      hands: null,
      object: null,
      effect: null,
    })
  })

  it('covers all host hand shapes and retains the legacy Scene and heart samples', () => {
    const allHands = timelineFor({
      durationMs: handNames.length,
      cues: handNames.map((hands, atMs) => ({ atMs, hands })),
    }).cues
    const shapes = allHands.flatMap(({ frame }) =>
      [frame.hands?.left?.shape, frame.hands?.right?.shape].filter((shape) => shape !== undefined)
    )
    expect(new Set(shapes)).toEqual(new Set(['fist', 'point', 'peace', 'open', 'side-open']))
    expect(timelineFor(sceneSample)).toEqual({
      durationMs: 1600,
      cues: [
        {
          atMs: 0,
          frame: {
            expression: Emotion.DOUBTFUL,
            hands: { right: { shape: 'point', pose: { position: { x: 236, y: 160 }, rotation: { r: -0.75 } } } },
            object: null,
          },
        },
        {
          atMs: 500,
          frame: {
            expression: Emotion.HAPPY,
            hands: { right: { shape: 'open', pose: { position: { x: 246, y: 150 }, rotation: { r: 0 } } } },
            object: { x: 237, y: 117, width: 18, height: 20, color: 0xff7600 },
            neck: { yaw: 0.15, pitch: -0.35 },
            effect: 'idea',
          },
        },
        { atMs: 1300, frame: { hands: null, object: null, effect: null } },
      ],
    })
    expect(timelineFor(heartSample)).toEqual({
      durationMs: 1200,
      cues: [
        { atMs: 0, frame: { expression: Emotion.HAPPY, effect: 'heart' } },
        { atMs: 600, frame: { expression: Emotion.NEUTRAL, effect: null } },
      ],
    })
  })

  it('plays one original mug animation cycle and holds the last layered frame', () => {
    const draft: Draft = { durationMs: 600000, cues: [{ atMs: 50, hands: 'drink-mug' }] }
    const timeline = timelineFor(draft)
    expect(timeline.cues.map((cue) => cue.atMs)).toEqual([50, 610, 1010, 1170, 1330, 2050, 2210])
    expect(timeline.cues[0].frame).toEqual({
      hands: null,
      object: {
        x: 123,
        y: 136,
        width: 93,
        height: 97,
        layers: [
          { texture: 'hand-props-color-outline.png', sourceX: 325, sourceY: 0, color: 0x227f82 },
          { texture: 'hand-props-color-fill.png', sourceX: 325, sourceY: 0, color: 0x53c6ae },
          { texture: 'hand-props-color-accent.png', sourceX: 325, sourceY: 0, color: 0xcff9e7 },
          { texture: 'hand-props-outer-mask.png', sourceX: 325, sourceY: 0, color: 'primary' },
          { texture: 'hand-props-inner-mask.png', sourceX: 325, sourceY: 0, color: 'secondary' },
        ],
      },
    })
    const indexed = indexTimeline(draft)
    expect(indexed.at(49).values).toEqual({})
    expect(indexed.at(609).frame.object).toEqual(timeline.cues[0].frame.object)
    expect(indexed.at(610).frame.object).toEqual(timeline.cues[1].frame.object)
    expect(indexed.at(600000).frame.object).toEqual(timeline.cues.at(-1)?.frame.object)
    expect(indexed.at(600000).values).toEqual({ hands: 'drink-mug' })
  })

  it('replaces the hands and prop together, merges other tracks, and trims superseded gesture steps', () => {
    const draft: Draft = {
      durationMs: 3000,
      cues: [
        { atMs: 0, hands: 'drink-mug' },
        { atMs: 560, effect: 'heart', neck: { yaw: 0.15, pitch: -0.35 } },
        { atMs: 960, hands: 'read-book' },
        { atMs: 1200, hands: 'peace' },
        { atMs: 2200, hands: 'book' },
      ],
    }
    const cues = timelineFor(draft).cues
    expect(cues.map((cue) => cue.atMs)).toEqual([0, 560, 960, 1200, 2200])
    expect(cues[1].frame).toMatchObject({
      effect: 'heart',
      neck: { yaw: 0.15, pitch: -0.35 },
      object: { layers: [{ sourceX: 418 }, {}, {}, {}, {}] },
    })
    expect(cues[2].frame.object).toMatchObject({ x: 80, y: 170, layers: [{ sourceX: 92 }, {}, {}, {}, {}] })
    expect(cues[3].frame).toMatchObject({ hands: { right: { shape: 'peace' } }, object: null })
    expect(cues[4].frame).toMatchObject({
      hands: { left: { shape: 'side-open' }, right: { shape: 'side-open' } },
      object: { color: 0xc27b43 },
    })
    const indexed = indexTimeline(draft)
    expect(indexed.at(1000)).toMatchObject({
      values: { hands: 'read-book', effect: 'heart', neck: { yaw: 0.15, pitch: -0.35 } },
      frame: { hands: null, effectStartedMs: 560, neck: { yaw: 0.15, pitch: -0.35 } },
    })
    const removed = deleteKey(draft, 'hands', 960)
    expect(indexTimeline(removed).at(960).frame.object).toMatchObject({ x: 123, y: 136 })
    expect(indexTimeline(removed).at(1200).frame.hands?.right?.shape).toBe('peace')
  })

  it('keeps a free pose until the next hands key and clears both channels when neither hand is visible', () => {
    const draft = setKey(sample, 'hands', null, 600, freeHands)
    const cleared = setKey(draft, 'hands', null, 1500, {})
    const indexed = indexTimeline(cleared)
    expect(indexed.at(600).frame).toMatchObject({ hands: freeHands, object: null })
    expect(indexed.at(1499).frame.hands).toEqual(freeHands)
    expect(indexed.at(1500).frame).toMatchObject({ hands: null, object: null })
    expect(indexed.at(2000).frame.hands?.right?.shape).toBe('point')
  })

  it('uses radians for neck keys and preserves authored bounds when scrubbing', () => {
    const pose = { yaw: poseLimits.yaw[1], pitch: poseLimits.pitch[0] }
    const draft = setKey(sample, 'neck', null, 700, pose)
    const next = setKey(draft, 'neck', null, 3500, { yaw: 0, pitch: 0 })
    const indexed = indexTimeline(next)
    expect(indexed.at(699).frame.neck).toBeUndefined()
    expect(indexed.at(700).frame.neck).toEqual(pose)
    expect(indexed.at(3499).frame.neck).toEqual(pose)
    expect(indexed.at(3500).frame.neck).toEqual({ yaw: 0, pitch: 0 })
    expect(indexed.at(0).frame.neck).toBeUndefined()
  })

  it('enforces the scene cue limit on generated frames and on edits that reveal them', () => {
    const close: Cue = { atMs: 50, hands: 'none' }
    const capped: Draft = {
      durationMs: 4000,
      cues: [
        { atMs: 0, hands: 'drink-mug' },
        close,
        ...Array.from({ length: 254 }, (_, index) => ({ atMs: 3000 + index, effect: null })),
      ],
    }
    expect(timelineFor(capped).cues).toHaveLength(256)
    expect(timelineFor(moveCue(capped, close.atMs, 560)).cues).toHaveLength(256)
    expect(() => moveCue(capped, close.atMs, 561)).toThrow(SceneCueLimitError)
    expect(() => setKey(capped, 'hands', close.atMs, 561, 'none')).toThrow(SceneCueLimitError)
    expect(() => deleteKey(capped, 'hands', close.atMs)).toThrow(SceneCueLimitError)
    const clipped: Draft = {
      durationMs: 560,
      cues: [
        { atMs: 0, hands: 'drink-mug' },
        ...Array.from({ length: 255 }, (_, index) => ({ atMs: index + 1, effect: null })),
      ],
    }
    expect(timelineFor(clipped).cues).toHaveLength(256)
    expect(() => resize(clipped, 561)).toThrow(SceneCueLimitError)
  })

  it('keeps the last authored effect time across other tracks and rescrubs the same value', () => {
    const repeated = setKey(sparse, 'effect', null, 3000, 'thinking')
    const timeline = indexTimeline(repeated)
    const earlier = timeline.at(2500)
    expect(timeline.at(2999)).toBe(earlier)
    expect(earlier.frame).toMatchObject({ effect: 'thinking', effectStartedMs: 2000 })
    expect(timeline.at(3000).frame).toMatchObject({ effect: 'thinking', effectStartedMs: 3000 })
    expect(timeline.at(6000).frame).toMatchObject({ effect: null, effectStartedMs: 5999 })
    expect(timeline.at(0).frame).toEqual({ effectStartedMs: 0 })
  })

  it.each(['', 'tag!bad', 'test\n', '日本語'])('rejects unsafe preview tokens %j', (token) => {
    expect(() => previewMod(sample, token)).toThrow(TypeError)
  })

  it('runs the same sparse timeline through the public TypeScript MOD and preview JavaScript MOD', () => {
    const token = 'timeline-1'
    const report = runExport(sparse, token, [125, 2000, 2500, 5999, 6000])
    const timeline = timelineFor(sparse)
    expect(report.exported.timeline).toEqual(timeline)
    expect(report.exported.frames).toEqual([
      { atMs: 0, frame: { effectStartedMs: 0 } },
      { atMs: 125, frame: { ...timeline.cues[0].frame, effectStartedMs: 0 } },
      { atMs: 2000, frame: { ...timeline.cues[0].frame, effect: 'thinking', effectStartedMs: 2000 } },
      {
        atMs: 2500,
        frame: {
          expression: Emotion.SAD,
          hands: timeline.cues[2].frame.hands,
          object: null,
          effect: 'thinking',
          effectStartedMs: 2000,
        },
      },
      { atMs: 5999, frame: { ...timeline.cues[3].frame, effectStartedMs: 5999 } },
    ])
    expect(report.exported.closes).toEqual(['finished'])
    expect(report.exported.errors).toEqual([])
    expect(report.exported.markers).toEqual([])
    const indexed = indexTimeline(sparse)
    for (const { atMs, frame } of report.exported.frames) {
      expect(indexed.at(atMs).frame).toEqual(frame)
    }
    expect(report.preview).toEqual({
      ...report.exported,
      markers: [
        { message: `[scene-studio:${token}] started\n`, presentations: 1, closes: 0 },
        { message: `[scene-studio:${token}] finished\n`, presentations: 5, closes: 1 },
      ],
    })
    expect(report.startFailure.markers).toEqual([
      { message: `[scene-studio:${token}] error output-failed\n`, presentations: 0, closes: 1 },
    ])
    expect(report.playFailure.markers).toEqual([
      { message: `[scene-studio:${token}] started\n`, presentations: 1, closes: 0 },
      { message: `[scene-studio:${token}] error output-failed\n`, presentations: 1, closes: 1 },
    ])
  }, 15000)

  it('plays every original gesture through the checked TypeScript export and untyped preview', () => {
    const gestures = handNames.filter(isGesture)
    expect(gestures).toEqual([
      'sing',
      'read-book',
      'play-guitar',
      'drink-mug',
      'play-bongos',
      'scratch-record',
      'type-keyboard',
      'pilot-joysticks',
      'turn-wheel',
      'take-photo',
      'whisk-bowl',
      'paint-brush',
      'water-plant',
      'use-magnifier',
    ])
    const draft: Draft = {
      durationMs: gestures.length * 4000 + 1000,
      cues: [
        ...gestures.map((hands, index) => ({ atMs: index * 4000, hands })),
        { atMs: gestures.length * 4000, hands: freeHands, neck: { yaw: -Math.PI, pitch: Math.PI / 2 } },
      ],
    }
    const timeline = timelineFor(draft)
    const positions = timeline.cues.slice(1).map((cue) => cue.atMs)
    const report = runExport(draft, 'all-gestures', [...positions, draft.durationMs])
    expect(report.exported.timeline).toEqual(timeline)
    expect(report.exported.closes).toEqual(['finished'])
    expect(report.exported.errors).toEqual([])
    expect(report.preview.timeline).toEqual(timeline)
    expect(report.preview.frames).toEqual(report.exported.frames)
    expect(report.preview.closes).toEqual(['finished'])
    const indexed = indexTimeline(draft)
    expect(report.preview.frames.map(({ atMs }: { atMs: number }) => atMs)).toEqual([0, ...positions])
    for (const { atMs, frame } of report.preview.frames) {
      expect(indexed.at(atMs).frame).toEqual(frame)
    }
  }, 15000)
})
