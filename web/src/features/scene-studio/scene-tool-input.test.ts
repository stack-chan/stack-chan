import { describe, expect, it } from 'vitest'

import { effects, expressions, handNames, poseLimits } from '@/domain/scene/model'
import { timelineFor } from '@/domain/scene/timeline'

import { sample } from './model'
import { applySceneEdits, parseSceneEditInput, sceneCatalogue, sceneEditInputSchema } from './scene-tool-input'

const current = { name: 'Reading', draft: sample }

const customHand = {
  shape: 'point',
  pose: { position: { x: 220, y: 151 }, rotation: { r: -Math.PI / 2 } },
}

function parse(...operations: unknown[]) {
  return parseSceneEditInput({ expectedRevision: 'current-revision', operations }).operations
}

function edit(...operations: unknown[]) {
  return applySceneEdits(current, parse(...operations))
}

function set(track: string, atMs: unknown, value: unknown) {
  return { kind: 'set', track, atMs, value }
}

describe('Scene WebMCP edits', () => {
  it('applies a batch in order and preserves other lanes when a single key moves', () => {
    const result = edit(
      { kind: 'rename', name: 'A different ending' },
      { kind: 'resize', durationMs: 7000 },
      { kind: 'move', track: 'expression', fromMs: 2000, toMs: 2500 },
      set('expression', 2500, 'HAPPY'),
      set('effect', 2500, null),
      set('hands', 6500, { right: customHand }),
      set('neck', 6500, { yaw: 0, pitch: poseLimits.pitch[1] }),
      { kind: 'remove', track: 'effect', atMs: 2000 }
    )

    expect(result).toEqual({
      name: 'A different ending',
      draft: {
        durationMs: 7000,
        cues: [
          sample.cues[0],
          { atMs: 2000, hands: 'think' },
          { atMs: 2500, expression: 'HAPPY', effect: null },
          sample.cues[2],
          { atMs: 6500, hands: { right: customHand }, neck: { yaw: 0, pitch: poseLimits.pitch[1] } },
        ],
      },
      selection: { kind: 'track', track: 'effect' },
    })
    expect(timelineFor(result.draft).cues.at(-1)?.frame.hands).toEqual({ right: customHand })
    expect(current).toEqual({ name: 'Reading', draft: sample })
    expect(sample.cues[1]).toEqual({ atMs: 2000, expression: 'DOUBTFUL', hands: 'think', effect: 'thinking' })
  })

  it('accepts all current lane presets and explicit empty hands', () => {
    const sets = [
      ...expressions.map((value) => set('expression', 0, value)),
      ...handNames.map((value) => set('hands', 0, value)),
      ...[...effects, null].map((value) => set('effect', 0, value)),
      set('hands', 0, {}),
      set('hands', 0, { left: customHand, right: customHand }),
    ]
    for (const operation of sets) {
      const result = edit(operation)
      expect(result.draft.cues[0]).toHaveProperty(operation.track, operation.value)
      expect(() => timelineFor(result.draft)).not.toThrow()
    }
    expect(sceneCatalogue.tracks.expression.values).toEqual(expressions)
    expect([...sceneCatalogue.tracks.hands.presets, ...sceneCatalogue.tracks.hands.gestures]).toEqual(handNames)
    expect(sceneCatalogue.tracks.effect.values).toEqual([...effects, null])
    expect(sceneEditInputSchema.required).toEqual(['expectedRevision', 'operations'])
  })

  it('copies nested hand data out of the caller payload', () => {
    const hand = structuredClone(customHand)
    const operations = parse(set('hands', 0, { left: hand }))
    hand.pose.position.x = 15

    const { draft } = applySceneEdits(current, operations)
    expect(draft.cues[0].hands).toEqual({ left: customHand })
  })

  it('rejects a shrink that would discard a key and leaves all preceding edits unpublished', () => {
    const draft = structuredClone(sample)
    const original = { name: 'Reading', draft }
    const operations = parse(
      { kind: 'rename', name: 'In progress' },
      { kind: 'move', track: 'expression', fromMs: 2000, toMs: 2002 },
      { kind: 'resize', durationMs: 4000 }
    )

    expect(() => applySceneEdits(original, operations)).toThrow(/operations\[2\].*duration/i)
    expect(original).toEqual(current)
  })

  it('rejects occupied destinations, missing keys, and removal of the last key', () => {
    expect(() => edit({ kind: 'move', track: 'effect', fromMs: 2000, toMs: 4000 })).toThrow(/destination already/i)
    expect(() => edit({ kind: 'move', track: 'neck', fromMs: 2000, toMs: 2500 })).toThrow(/source key is missing/i)
    const solo = { name: '', draft: { durationMs: 1, cues: [{ atMs: 0, effect: null }] } }
    expect(() => applySceneEdits(solo, parse({ kind: 'remove', track: 'effect', atMs: 0 }))).toThrow(/empty/i)
  })

  it('uses the current duration as an exclusive upper bound after resizing', () => {
    expect(() => edit(set('effect', 6000, null))).toThrow(/earlier than the duration/i)
    expect(edit({ kind: 'resize', durationMs: 600_000 }, set('effect', 599_999, null)).draft.cues.at(-1)).toEqual({
      atMs: 599_999,
      effect: null,
    })
  })

  it('enforces the Host cue limit after expanding gestures', () => {
    const draft = {
      durationMs: 3000,
      cues: Array.from({ length: 250 }, (_, atMs) => ({ atMs, effect: null })),
    }

    expect(
      timelineFor(applySceneEdits({ name: '', draft }, parse(set('hands', 350, 'sing'))).draft).cues.length
    ).toBeGreaterThan(draft.cues.length + 1)
    expect(() =>
      applySceneEdits({ name: '', draft }, parse(set('hands', 350, 'sing'), set('hands', 1600, 'sing')))
    ).toThrow(/operations\[1\].*Host cue limit/)
    expect(draft.cues).toHaveLength(250)
  })
})

describe('Scene WebMCP input', () => {
  it.each([
    ['unknown operation', { kind: 'replace', atMs: 0 }],
    ['unknown lane', set('prop', 0, 'book')],
    ['extra variant field', { kind: 'remove', track: 'hands', atMs: 0, value: 'none' }],
    ['negative time', set('expression', -1, 'HAPPY')],
    ['fractional time', set('expression', 1.1, 'HAPPY')],
    ['nonfinite time', set('expression', Infinity, 'HAPPY')],
    ['string time', set('expression', '1', 'HAPPY')],
    ['oversized time', set('expression', 600_000, 'HAPPY')],
    ['invalid duration', { kind: 'resize', durationMs: 0 }],
    ['unsupported expression', set('expression', 0, 'JOY')],
    ['unsupported effect', set('effect', 0, 'SMOKE')],
    ['unsupported hand', set('hands', 0, 'toString')],
    ['unexpected props', set('hands', 0, { right: customHand, prop: 'book' })],
    ['explicit undefined hand', set('hands', 0, { right: undefined })],
    ['unknown shape', set('hands', 0, { right: { ...customHand, shape: 'grip' } })],
    ['missing hand position', set('hands', 0, { right: { shape: 'point', pose: { rotation: { r: 0 } } } })],
    [
      'out-of-range hand coordinate',
      set('hands', 0, { right: { ...customHand, pose: { ...customHand.pose, position: { x: 641, y: 0 } } } }),
    ],
    [
      'unknown hand coordinate',
      set('hands', 0, { right: { ...customHand, pose: { ...customHand.pose, position: { x: 0, y: 0, z: 0 } } } }),
    ],
    ['nonfinite neck pose', set('neck', 0, { yaw: NaN, pitch: 0 })],
    ['partial neck pose', set('neck', 0, { pitch: 0 })],
    ['unknown neck field', set('neck', 0, { yaw: 0, pitch: 0, duration: 200 })],
    ['empty name', { kind: 'rename', name: '' }],
    ['untrimmed name', { kind: 'rename', name: ' A' }],
    ['control character in name', { kind: 'rename', name: 'A\u0000B' }],
    ['long name', { kind: 'rename', name: 'A'.repeat(65) }],
  ])('rejects %s before running an edit', (_, operation) => {
    expect(() => parse(operation)).toThrow(/operations\[0\]/)
  })

  it('accepts a 64-character name containing supplementary Unicode characters', () => {
    const name = '📖'.repeat(64)
    expect(edit({ kind: 'rename', name }).name).toBe(name)
  })

  it('rejects polluted, inherited, hidden, and accessor properties', () => {
    const polluted = JSON.parse('{"yaw":0,"pitch":0,"__proto__":{"yaw":2}}')
    const inherited = Object.create({ yaw: 0, pitch: 0 })
    const hidden = Object.defineProperty({ yaw: 0, pitch: 0 }, 'secret', { value: true })
    let getterCalls = 0
    const getter = Object.defineProperty({ yaw: 0 }, 'pitch', {
      enumerable: true,
      get() {
        getterCalls += 1
        return 0
      },
    })

    for (const value of [polluted, inherited, hidden, getter, { yaw: 0, pitch: 0, [Symbol('hidden')]: true }]) {
      expect(() => parse(set('neck', 0, value))).toThrow(/operations\[0\]\.value/)
    }
    expect(getterCalls).toBe(0)
  })

  it('rejects unknown top-level fields, unbounded batches, and sparse lists', () => {
    const operation = set('effect', 0, null)
    expect(() => parseSceneEditInput({ expectedRevision: '', operations: [operation] })).toThrow(/expectedRevision/)
    expect(() => parseSceneEditInput({ expectedRevision: 'ok', operations: [operation], draft: sample })).toThrow(
      /unknown field/
    )
    expect(() => parse()).toThrow(/1–100/)
    expect(() => parse(...Array.from({ length: 101 }, () => operation))).toThrow(/1–100/)
    expect(() => parseSceneEditInput({ expectedRevision: 'ok', operations: Array(1) })).toThrow(/dense/)
  })
})
