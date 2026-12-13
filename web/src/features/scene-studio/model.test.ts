import { execFileSync } from 'node:child_process'
import { resolve } from 'node:path'
import { describe, expect, it } from 'vitest'
import { Emotion } from '../../../../firmware/host/modules/ui/state/face-state'
import {
  deleteKey,
  type Cue,
  type Draft,
  exportMod,
  indexTimeline,
  moveCue,
  previewMod,
  resize,
  sample,
  setKey,
  timelineFor,
  type Track,
} from './model'

const sparse: Draft = {
  durationMs: 6000,
  cues: [
    { atMs: 125, expression: 'NEUTRAL', hands: 'book', prop: 'book' },
    { atMs: 2000, effect: 'thinking' },
    { atMs: 2500, expression: 'SAD', hands: 'open' },
    { atMs: 5999, expression: 'HAPPY', hands: 'none', prop: 'none', effect: null },
  ],
}

function frameAt(draft: Draft, positionMs: number) {
  return indexTimeline(draft).at(positionMs).values
}

describe('Scene Studio model', () => {
  it('holds each track independently across its own inclusive key boundaries', () => {
    expect(frameAt(sparse, 0)).toEqual({})
    expect(frameAt(sparse, 124.999)).toEqual({})
    expect(frameAt(sparse, 125)).toEqual({ expression: 'NEUTRAL', hands: 'book', prop: 'book' })
    expect(frameAt(sparse, 2499.999)).toEqual({
      expression: 'NEUTRAL',
      hands: 'book',
      prop: 'book',
      effect: 'thinking',
    })
    expect(frameAt(sparse, 2500)).toEqual({ expression: 'SAD', hands: 'open', prop: 'book', effect: 'thinking' })
    expect(frameAt(sparse, 6000)).toEqual({ expression: 'HAPPY', hands: 'none', prop: 'none', effect: null })
    expect(frameAt(sparse, 6001)).toEqual({})
    expect(frameAt(sparse, Number.NaN)).toEqual({})
  })

  it('moves, adds, updates, and deletes only the selected track', () => {
    const moved = setKey(sparse, 'expression', 125, 2000, 'SLEEPY')
    expect(moved.cues.slice(0, 2)).toEqual([
      { atMs: 125, hands: 'book', prop: 'book' },
      { atMs: 2000, expression: 'SLEEPY', effect: 'thinking' },
    ])
    const updated = setKey(moved, 'effect', 2000, 2000, 'idea')
    expect(frameAt(updated, 2000)).toEqual({ expression: 'SLEEPY', hands: 'book', prop: 'book', effect: 'idea' })
    const added = setKey(updated, 'hands', null, 1500, 'none')
    expect(frameAt(added, 1500)).toEqual({ hands: 'none', prop: 'book' })
    const removed = deleteKey(added, 'hands', 1500)
    expect(removed).toEqual(updated)
    expect(frameAt(removed, 1500)).toEqual({ hands: 'book', prop: 'book' })
    expect(frameAt(sparse, 1500)).toEqual({ expression: 'NEUTRAL', hands: 'book', prop: 'book' })
  })

  it('moves all keys together when a cue is moved', () => {
    const moved = moveCue(sparse, 125, 2400)
    expect(moved.cues.slice(0, 2)).toEqual([
      { atMs: 2000, effect: 'thinking' },
      { atMs: 2400, expression: 'NEUTRAL', hands: 'book', prop: 'book' },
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
    { prop: ['book'] },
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
    const script = resolve('scene-studio/check-export.mjs')
    const output = execFileSync(process.execPath, ['--experimental-transform-types', script], {
      encoding: 'utf8',
      input: JSON.stringify({
        source: exportMod(sparse),
        preview: previewMod(sparse, token),
        positions: [125, 2000, 2500, 5999, 6000],
      }),
    })
    const report = JSON.parse(output)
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
          object: timeline.cues[0].frame.object,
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
})
