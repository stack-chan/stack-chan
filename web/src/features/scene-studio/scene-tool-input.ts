import {
  effects,
  expressions,
  handNames,
  handShapes,
  isGesture,
  maxCues,
  poseLimits,
  validValue,
  type Draft,
  type Track,
  type Values,
} from '@/domain/scene/model'
import { applySceneCommand, isTrack, type SceneCommand, type Selection } from '@/domain/scene/scene-commands'
import { normalizeSceneName } from '../../../editor/project-format.mjs'

const maxOperations = 100
const maxDurationMs = 600_000
const maxNameLength = 64
const maxRevisionLength = 128

type SetOperation = {
  [T in Track]: { kind: 'set'; track: T; atMs: number; value: Values[T] }
}[Track]

export type SceneEditOperation =
  | SetOperation
  | { kind: 'move'; track: Track; fromMs: number; toMs: number }
  | { kind: 'remove'; track: Track; atMs: number }
  | { kind: 'resize'; durationMs: number }
  | { kind: 'rename'; name: string }

const handSides = ['left', 'right'] as const
const poseFields = ['position', 'rotation'] as const
const xyFields = ['x', 'y'] as const
const neckFields = ['yaw', 'pitch'] as const

function objectSchema(properties: Record<string, unknown>, required = Object.keys(properties)) {
  return { type: 'object', properties, additionalProperties: false, required }
}

function numberSchema(type: 'integer' | 'number', [minimum, maximum]: readonly [number, number]) {
  return { type, minimum, maximum }
}

const timeSchema = numberSchema('integer', [0, maxDurationMs - 1])
const durationSchema = numberSchema('integer', [1, maxDurationMs])
const revisionSchema = { type: 'string', minLength: 1, maxLength: maxRevisionLength }
const nameSchema = {
  type: 'string',
  minLength: 1,
  maxLength: maxNameLength,
  pattern: '^(?!\\s)(?![\\s\\S]*\\s$)[^\\u0000-\\u001f\\u007f-\\u009f]+$',
  description: 'A trimmed scene name without control characters.',
}
const handSchema = objectSchema({
  shape: { enum: handShapes },
  pose: objectSchema({
    position: objectSchema({ x: numberSchema('number', poseLimits.x), y: numberSchema('number', poseLimits.y) }),
    rotation: objectSchema({ r: numberSchema('number', poseLimits.r) }),
  }),
})

const customHandsSchema = objectSchema({ left: handSchema, right: handSchema }, [])

const valueSchemas = {
  expression: { enum: expressions },
  hands: {
    oneOf: [{ enum: handNames }, customHandsSchema],
    description: 'A preset or gesture name, or complete custom poses. Omitted hands are hidden.',
  },
  neck: objectSchema({ yaw: numberSchema('number', poseLimits.yaw), pitch: numberSchema('number', poseLimits.pitch) }),
  effect: { enum: [...effects, null] },
} satisfies Record<Track, unknown>

const trackSchema = { enum: Object.keys(valueSchemas) }

const operationFields = {
  set: { track: trackSchema, atMs: timeSchema, value: {} },
  move: { track: trackSchema, fromMs: timeSchema, toMs: timeSchema },
  remove: { track: trackSchema, atMs: timeSchema },
  resize: { durationMs: durationSchema },
  rename: { name: nameSchema },
} satisfies Record<SceneEditOperation['kind'], Record<string, unknown>>

const operationDescriptions = {
  set: 'Set the full value of a key, adding the key if it is absent.',
  move: 'Move one lane key to an unoccupied time on the same lane.',
  remove: 'Remove one lane key. The scene must still contain a key.',
  resize: 'Change duration. Move or remove keys at or beyond the new end first.',
  rename: 'Set the scene name.',
} satisfies Record<SceneEditOperation['kind'], string>

function operationSchema(kind: SceneEditOperation['kind'], overrides: Record<string, unknown> = {}) {
  const properties = { kind: { const: kind }, ...operationFields[kind], ...overrides }
  return { ...objectSchema(properties), description: operationDescriptions[kind] }
}

export const sceneEditInputSchema = objectSchema({
  expectedRevision: { ...revisionSchema, description: 'The revision returned by stackchan_scene_read.' },
  operations: {
    type: 'array',
    minItems: 1,
    maxItems: maxOperations,
    description: 'Operations run in order as one undoable edit. Each step must leave a valid timeline.',
    items: {
      oneOf: [
        ...Object.entries(valueSchemas).map(([track, value]) =>
          operationSchema('set', { track: { const: track }, value })
        ),
        operationSchema('move'),
        operationSchema('remove'),
        operationSchema('resize'),
        operationSchema('rename'),
      ],
    },
  },
})

export const sceneCatalogue = {
  tracks: {
    expression: { values: expressions },
    hands: {
      presets: handNames.filter((name) => !isGesture(name)),
      gestures: handNames.filter(isGesture),
      shapes: handShapes,
      custom: {
        valueSchema: customHandsSchema,
        sides: handSides,
        positionPixels: { x: poseLimits.x, y: poseLimits.y },
        rotationRadians: poseLimits.r,
        description: 'Custom hands replace the previous hands and props. Use an empty object to hide both hands.',
      },
    },
    neck: { yawRadians: poseLimits.yaw, pitchRadians: poseLimits.pitch },
    effect: { values: valueSchemas.effect.enum, description: 'Use null to clear the effect.' },
  },
  operations: operationDescriptions,
  limits: {
    maxOperations,
    minDurationMs: 1,
    maxDurationMs,
    maxNameLength,
    maxCues,
    timeDescription: 'Key times are whole milliseconds from zero to one millisecond before the current duration.',
    cueDescription: 'The cue limit includes generated gesture frames.',
  },
}

function fail(path: string, reason: string): never {
  throw new TypeError(path + ' ' + reason)
}

function dataField(input: object, key: PropertyKey, path: string): unknown {
  const descriptor = Object.getOwnPropertyDescriptor(input, key)
  if (!descriptor?.enumerable || !Object.hasOwn(descriptor, 'value')) {
    fail(path, 'must be an own data property.')
  }
  return descriptor.value
}

function record(input: unknown, allowed: readonly string[], path: string): Record<string, unknown> {
  if (!input || typeof input !== 'object' || Array.isArray(input)) fail(path, 'must be an object.')
  const prototype = Object.getPrototypeOf(input)
  if (prototype !== Object.prototype && prototype !== null) fail(path, 'must be a plain object.')
  const fields: Record<string, unknown> = Object.create(null)
  for (const key of Reflect.ownKeys(input)) {
    if (typeof key !== 'string' || !allowed.includes(key)) fail(path, 'contains an unknown field.')
    fields[key] = dataField(input, key, path + '.' + key)
  }
  return fields
}

function integer(value: unknown, minimum: number, maximum: number, path: string): number {
  if (typeof value !== 'number' || !Number.isInteger(value) || value < minimum || value > maximum) {
    fail(path, 'must be a whole number from ' + minimum + ' to ' + maximum + '.')
  }
  return value
}

function time(value: unknown, path: string): number {
  return integer(value, 0, maxDurationMs - 1, path)
}

function lane(value: unknown, path: string): Track {
  if (!isTrack(value)) fail(path, 'must be expression, hands, neck, or effect.')
  return value
}

function sceneName(value: unknown, path: string): string {
  if (typeof value === 'string' && value.length <= 2 * maxNameLength) {
    try {
      if (normalizeSceneName(value) === value) return value
    } catch {
      // Report the argument path along with the shared naming rule.
    }
  }
  return fail(path, 'must be a trimmed name of 1–64 characters without control characters.')
}

function hand(input: unknown, path: string) {
  const { shape, pose } = record(input, ['shape', 'pose'], path)
  const { position, rotation } = record(pose, poseFields, path + '.pose')
  const { x, y } = record(position, xyFields, path + '.pose.position')
  const { r } = record(rotation, ['r'], path + '.pose.rotation')
  return { shape, pose: { position: { x, y }, rotation: { r } } }
}

function toolValue(track: Track, input: unknown, path: string): Values[Track] {
  let value = input
  if (track === 'hands' && typeof input !== 'string') {
    const pair = record(input, handSides, path)
    value = {
      ...(Object.hasOwn(pair, 'left') && { left: hand(pair.left, path + '.left') }),
      ...(Object.hasOwn(pair, 'right') && { right: hand(pair.right, path + '.right') }),
    }
  } else if (track === 'neck') {
    const { yaw, pitch } = record(input, neckFields, path)
    value = { yaw, pitch }
  }
  if (!validValue(track, value)) fail(path, 'is not a supported value for the ' + track + ' lane.')
  return value as Values[Track]
}

function parseOperation(input: unknown, index: number): SceneEditOperation {
  const path = 'operations[' + index + ']'
  if (!input || typeof input !== 'object') fail(path, 'must be an operation object.')
  const requested = dataField(input, 'kind', path + '.kind')
  if (typeof requested !== 'string' || !Object.hasOwn(operationFields, requested)) {
    fail(path + '.kind', 'must be set, move, remove, resize, or rename.')
  }
  const kind = requested as SceneEditOperation['kind']
  const operation = record(input, ['kind', ...Object.keys(operationFields[kind])], path)
  switch (kind) {
    case 'set': {
      const { track, atMs, value } = operation
      const checkedTrack = lane(track, path + '.track')
      return {
        kind,
        track: checkedTrack,
        atMs: time(atMs, path + '.atMs'),
        value: toolValue(checkedTrack, value, path + '.value'),
      } as SetOperation
    }
    case 'move': {
      const { track, fromMs, toMs } = operation
      return {
        kind,
        track: lane(track, path + '.track'),
        fromMs: time(fromMs, path + '.fromMs'),
        toMs: time(toMs, path + '.toMs'),
      }
    }
    case 'remove': {
      const { track, atMs } = operation
      return { kind, track: lane(track, path + '.track'), atMs: time(atMs, path + '.atMs') }
    }
    case 'resize': {
      const { durationMs } = operation
      return { kind, durationMs: integer(durationMs, 1, maxDurationMs, path + '.durationMs') }
    }
    case 'rename': {
      const { name } = operation
      return { kind, name: sceneName(name, path + '.name') }
    }
  }
}

export function parseSceneEditInput(input: unknown): { expectedRevision: string; operations: SceneEditOperation[] } {
  const { expectedRevision, operations } = record(input, ['expectedRevision', 'operations'], 'Input')
  if (typeof expectedRevision !== 'string' || !expectedRevision.length || expectedRevision.length > maxRevisionLength) {
    fail('expectedRevision', 'must be a nonempty revision from stackchan_scene_read.')
  }
  if (!Array.isArray(operations) || !operations.length || operations.length > maxOperations) {
    fail('operations', 'must contain 1–100 operations.')
  }
  if (Reflect.ownKeys(operations).length !== operations.length + 1) {
    fail('operations', 'must be a dense list of operations.')
  }
  const parsed = Array.from({ length: operations.length }, (_, index) => {
    const path = 'operations[' + index + ']'
    return parseOperation(dataField(operations, String(index), path), index)
  })
  return { expectedRevision, operations: parsed }
}

const errorMessages = {
  time: 'The source key is missing or the destination is outside the duration.',
  collision: 'The destination already contains a key on this lane.',
  value: 'The key value could not be updated.',
  add: 'The key time must be earlier than the duration.',
  delete: 'The lane key is missing or removing it would leave the scene empty.',
  limit: 'The scene exceeds the Host cue limit, including expanded gestures.',
  duration: 'The duration must contain every key. Move or remove out-of-range keys first.',
}

function toCommand(draft: Draft, operation: Exclude<SceneEditOperation, { kind: 'rename' }>): SceneCommand {
  switch (operation.kind) {
    case 'set': {
      const { track, atMs, value } = operation
      const cue = draft.cues.find((cue) => cue.atMs === atMs)
      return { kind: cue && Object.hasOwn(cue, track) ? 'edit' : 'add', track, atMs, value }
    }
    case 'move':
      return {
        kind: 'move',
        source: { kind: 'key', track: operation.track, atMs: operation.fromMs },
        atMs: operation.toMs,
      }
    case 'remove':
      return { kind: 'delete', track: operation.track, atMs: operation.atMs }
    case 'resize':
      return operation
  }
}

export function applySceneEdits(
  current: { name: string; draft: Draft },
  operations: readonly SceneEditOperation[]
): { name: string; draft: Draft; selection?: Selection } {
  let { name, draft } = current
  let selection: Selection | undefined
  for (const [index, operation] of operations.entries()) {
    if (operation.kind === 'rename') {
      name = operation.name
      continue
    }
    const result = applySceneCommand(draft, toCommand(draft, operation))
    if (!result.ok) throw new Error('operations[' + index + '] ' + errorMessages[result.error])
    draft = result.draft
    selection = result.selection ?? selection
  }
  return { name, draft, selection }
}
