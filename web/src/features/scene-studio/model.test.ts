import { execFileSync } from 'node:child_process'
import { resolve } from 'node:path'
import { describe, expect, it } from 'vitest'
import { Emotion } from '../../../../firmware/host/modules/ui/state/face-state'
import { durationMs, exportMod, frameAt, type Keyframe, sample, timelineFor } from './model'

const opening = sample[0]

describe('Scene Studio model', () => {
  it('evaluates steps at exact key times, holding the final pose for scrubbing', () => {
    const lateOpening = { ...opening, atMs: 400 }
    const keys = [lateOpening, ...sample.slice(1)]
    expect(frameAt(keys, 0)).toBeUndefined()
    expect(frameAt(keys, 399.999)).toBeUndefined()
    expect(frameAt(keys, 400)).toBe(lateOpening)
    expect(frameAt(keys, 1999.999)).toBe(lateOpening)
    expect(frameAt(keys, 2000)).toBe(sample[1])
    expect(frameAt(keys, durationMs)).toBe(sample[2])
    expect(frameAt(keys, durationMs + 1)).toBeUndefined()
    expect(frameAt(keys, Number.NaN)).toBeUndefined()
  })

  it.each(
    [
      [],
      [{ ...opening, atMs: -1 }],
      [{ ...opening, atMs: 0.5 }],
      [{ ...opening, atMs: Number.NaN }],
      [{ ...opening, atMs: durationMs }],
      [opening, opening],
      [sample[1], opening],
      Array.from({ length: 257 }, (_, atMs) => ({ ...opening, atMs })),
    ].map((keys) => [keys])
  )('rejects invalid key counts, times and ordering', (keys) => {
    expect(() => timelineFor(keys)).toThrow(RangeError)
  })

  it.each([
    { expression: 'EXCITED' },
    { hands: 'wave' },
    { hands: '__proto__' },
    { hands: ['book'] },
    { prop: 'uploaded-texture' },
    { prop: ['book'] },
    { effect: 'sparkle' },
    { effect: undefined },
  ])('rejects unsupported runtime values %j', (patch) => {
    const invalid = { ...opening, ...patch } as Keyframe
    expect(() => exportMod([invalid])).toThrow(TypeError)
  })

  it('maps a full hand pair, replaces it with one hand and clears the prop', () => {
    const [reading, thinking, idea] = timelineFor(sample).cues
    expect(reading.frame.hands).toMatchObject({ left: { shape: 'side-open' }, right: { shape: 'side-open' } })
    expect(reading.frame.object).toMatchObject({ width: expect.any(Number), height: expect.any(Number) })
    expect(reading.frame.object).not.toHaveProperty('texture')
    expect(thinking.frame.hands?.left).toBeUndefined()
    expect(thinking.frame.hands?.right?.shape).toBe('point')
    expect(thinking.frame.object).toBeNull()
    expect(idea.frame.expression).toBe(Emotion.HAPPY)
  })

  it('typechecks an edited MOD with the public API and plays it through the host Scene core', () => {
    const openAt = 125
    const moveAt = 2500
    const clearAt = durationMs - 1
    const keys: Keyframe[] = [
      { ...opening, atMs: openAt },
      { ...sample[1], atMs: moveAt, expression: 'SAD', hands: 'open', prop: 'book' },
      { ...sample[2], atMs: clearAt, hands: 'none', effect: null },
    ]
    const script = resolve('scene-studio/check-export.mjs')
    const output = execFileSync(process.execPath, ['--experimental-transform-types', script], {
      encoding: 'utf8',
      input: JSON.stringify({ source: exportMod(keys), positions: [openAt, moveAt, clearAt, durationMs] }),
    })
    const report = JSON.parse(output)
    const { cues } = timelineFor(keys)
    expect(report.timeline).toEqual({ durationMs, cues })
    expect(report.frames).toEqual([
      { atMs: 0, frame: { effectStartedMs: 0 } },
      { atMs: openAt, frame: { ...cues[0].frame, effectStartedMs: openAt } },
      {
        atMs: moveAt,
        frame: expect.objectContaining({
          expression: Emotion.SAD,
          hands: {
            left: expect.objectContaining({ shape: 'open' }),
            right: expect.objectContaining({ shape: 'open' }),
          },
          object: cues[0].frame.object,
          effect: 'thinking',
          effectStartedMs: moveAt,
        }),
      },
      {
        atMs: clearAt,
        frame: { expression: Emotion.HAPPY, hands: null, object: null, effect: null, effectStartedMs: clearAt },
      },
    ])
    expect(report.closes).toEqual(['finished'])
    expect(report.errors).toEqual([])
  }, 15000)
})
