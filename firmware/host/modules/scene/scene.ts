import { EMOTICON_KEYS, type EmoticonKey } from 'effects/emoticon-keys'
import type { Emotion } from 'face-state'
import { type AsyncResult, err, ok, type Result } from 'stackchan-result'
import type { HandPairState } from '../ui/components/hands/hand-sprites.js'

export type NeckPose = Readonly<{ yaw: number; pitch: number }>

export type SceneObjectLayer = Readonly<{
  texture: string
  sourceX: number
  sourceY: number
  color: number | 'primary' | 'secondary'
}>

export type SceneObject = Readonly<{
  x: number
  y: number
  width: number
  height: number
}> &
  (
    | Readonly<{ color: number; texture?: string; layers?: never }>
    | Readonly<{ layers: readonly SceneObjectLayer[]; texture?: never; color?: never }>
  )

/** 値は次の指定まで保持され、nullで対応する表示を元に戻す */
export type Frame = Readonly<{
  neck?: NeckPose
  expression?: Emotion | null
  effect?: EmoticonKey | null
  hands?: HandPairState | null
  object?: SceneObject | null
}>

export type SceneCue = Readonly<{ atMs: number; frame: Frame }>
export type Timeline = Readonly<{ durationMs: number; cues: readonly SceneCue[] }>

export type SceneError =
  | { readonly code: 'invalid-timeline' | 'invalid-position' | 'busy' | 'closed' | 'canceled' }
  | { readonly code: 'output-failed'; readonly cause: unknown }

export type SceneStatus = 'idle' | 'playing' | 'paused' | 'finished' | 'failed'
export interface Scene {
  readonly status: SceneStatus
  readonly positionMs: number
  readonly lastError: SceneError | undefined
  /** 現在のフレームの適用まで待つ。単一フレームの表示は stop() まで保持する。 */
  start(): AsyncResult<void, SceneError>
  /** 再生の終了と出力の解放まで待つ。途中で stop() すると canceled を返す。 */
  play(): AsyncResult<void, SceneError>
  seekTo(positionMs: number): AsyncResult<void, SceneError>
  pause(): AsyncResult<void, SceneError>
  stop(): AsyncResult<void, SceneError>
}

export type SceneFactory = Readonly<{
  create(source: Timeline | Frame): Result<Scene, SceneError>
}>

export type ScenePresentation = Frame & Readonly<{ effectStartedMs: number }>
export type SceneChannels = Readonly<{
  neck: boolean
  expression: boolean
  effect: boolean
  hands: boolean
  object: boolean
}>
export class SceneOutputBusy extends Error {}
export class SceneOutputClosed extends Error {}

export interface SceneOutput {
  captureNeckOwnership?(): () => void
  /**
   * Returning a cancel handle confirms the first pose so start() can succeed
   * during playback. Reject a failed first write synchronously. Cancel stops
   * future writes immediately. done reports release even after cancellation.
   */
  playNeckSequence?(steps: Float32Array, durationMs: number, done: (error?: unknown) => void): (() => void) | undefined
  acquire(channels: SceneChannels): SceneOutputLease | Promise<SceneOutputLease>
}
export interface SceneOutputLease {
  assertCurrent?(): void
  present(
    frame: ScenePresentation,
    positionMs: number,
    assertOpen: () => void,
    isPlaybackExpired: () => boolean,
  ): void | Promise<void>
  close(reason: 'finished' | 'interrupted'): void | Promise<void>
}

export interface SceneClock {
  now(): number
  schedule(delayMs: number, callback: () => void): () => void
}

type CompiledTimeline = Readonly<{
  durationMs: number
  cues: readonly Readonly<{ atMs: number; presentation: ScenePresentation }>[]
  channels: SceneChannels
}>

const EMPTY: ScenePresentation = Object.freeze({ effectStartedMs: 0 })
const UPDATE_MS = 40
const MAX_CUES = 256
const MAX_DURATION_MS = 0x7fffffff
const PROPS = ['neck', 'expression', 'effect', 'hands', 'object'] as const
const HANDS = ['fist', 'point', 'peace', 'open', 'side-open'] as const

function validTime(value: number): boolean {
  return Number.isInteger(value) && value >= 0 && value <= MAX_DURATION_MS
}

function validNumber(value: number, min: number, max: number): boolean {
  return Number.isFinite(value) && value >= min && value <= max
}

function isRecord(value: unknown): boolean {
  return value !== null && typeof value === 'object' && !Array.isArray(value)
}

function validColor(value: number): boolean {
  return Number.isInteger(value) && validNumber(value, 0, 0xffffff)
}

function validAppearance(object: SceneObject): boolean {
  if (object.layers === undefined)
    return (
      validColor(object.color) &&
      (object.texture === undefined || (typeof object.texture === 'string' && object.texture.length > 0))
    )
  if (
    !Array.isArray(object.layers) ||
    object.layers.length === 0 ||
    object.layers.length > 8 ||
    object.color !== undefined ||
    object.texture !== undefined
  )
    return false
  for (const layer of object.layers) {
    if (
      !isRecord(layer) ||
      typeof layer.texture !== 'string' ||
      !layer.texture.length ||
      !Number.isSafeInteger(layer.sourceX) ||
      layer.sourceX < 0 ||
      !Number.isSafeInteger(layer.sourceY) ||
      layer.sourceY < 0 ||
      !(layer.color === 'primary' || layer.color === 'secondary' || validColor(layer.color))
    )
      return false
  }
  return true
}

function compile(source: Timeline | Frame): CompiledTimeline | undefined {
  const timeline = 'cues' in source ? source : { durationMs: 0, cues: [{ atMs: 0, frame: source }] }
  if (
    !validTime(timeline.durationMs) ||
    !Array.isArray(timeline.cues) ||
    !timeline.cues.length ||
    timeline.cues.length > MAX_CUES
  )
    return
  let last = -1
  const channels = { neck: false, expression: false, effect: false, hands: false, object: false }
  let presentation: ScenePresentation = EMPTY
  const cues: Array<{ atMs: number; presentation: ScenePresentation }> = []
  for (const { atMs, frame } of timeline.cues) {
    if (!validTime(atMs) || atMs <= last || atMs > timeline.durationMs || !isRecord(frame)) return
    last = atMs
    const neck = frame.neck
    let validatedNeck: NeckPose | undefined
    if (neck !== undefined) {
      if (!isRecord(neck)) return
      const { yaw, pitch } = neck
      if (!validNumber(yaw, -Math.PI, Math.PI) || !validNumber(pitch, -Math.PI / 2, Math.PI / 2)) return
      validatedNeck = { yaw, pitch }
    }
    if (frame.expression != null && (!Number.isInteger(frame.expression) || !validNumber(frame.expression, 0, 7)))
      return
    if (frame.effect != null && !EMOTICON_KEYS.includes(frame.effect)) return
    if (frame.hands != null) {
      if (!isRecord(frame.hands)) return
      for (const hand of [frame.hands.left, frame.hands.right]) {
        if (
          hand !== undefined &&
          (!isRecord(hand) ||
            !HANDS.includes(hand.shape) ||
            !validNumber(hand.pose.position.x, -320, 640) ||
            !validNumber(hand.pose.position.y, -240, 480) ||
            !validNumber(hand.pose.rotation.r, -2 * Math.PI, 2 * Math.PI))
        )
          return
      }
    }
    const object = frame.object
    if (
      object != null &&
      (!isRecord(object) ||
        !validNumber(object.x, -320, 640) ||
        !validNumber(object.y, -240, 480) ||
        !Number.isInteger(object.width) ||
        !validNumber(object.width, 1, 320) ||
        !Number.isInteger(object.height) ||
        !validNumber(object.height, 1, 240) ||
        !validAppearance(object))
    )
      return

    // Only authored values replace previous track values, not omitted ones. Copy the authoring data once.
    const left = frame.hands?.left
    const right = frame.hands?.right
    const hands = frame.hands
      ? {
          left: left && {
            shape: left.shape,
            pose: { position: { ...left.pose.position }, rotation: { ...left.pose.rotation } },
          },
          right: right && {
            shape: right.shape,
            pose: { position: { ...right.pose.position }, rotation: { ...right.pose.rotation } },
          },
        }
      : frame.hands
    const next = {
      neck: validatedNeck,
      hands,
      object: object?.layers
        ? { ...object, layers: object.layers.map((layer: SceneObjectLayer) => ({ ...layer })) }
        : object
          ? { ...object }
          : object,
      expression: frame.expression,
      effect: frame.effect,
    }
    for (const name of PROPS) if (next[name] !== undefined) channels[name] = true
    presentation = {
      neck: next.neck ?? presentation.neck,
      expression: next.expression === undefined ? presentation.expression : next.expression,
      hands: next.hands === undefined ? presentation.hands : next.hands,
      object: next.object === undefined ? presentation.object : next.object,
      effect: next.effect === undefined ? presentation.effect : next.effect,
      effectStartedMs: next.effect === undefined ? presentation.effectStartedMs : atMs,
    }
    cues.push({ atMs, presentation })
  }
  if (!PROPS.some((name) => channels[name])) return
  return { durationMs: timeline.durationMs, cues, channels }
}

function neckSequence({ channels, cues, durationMs }: CompiledTimeline): Float32Array | undefined {
  if (!channels.neck || channels.expression || channels.effect || channels.hands || channels.object) return
  if (durationMs > 10000 || cues.length < 2 || cues.length > 16 || cues[0].atMs !== 0) return
  const steps = new Float32Array(cues.length * 3)
  for (let i = 0; i < cues.length; i++) {
    const { atMs, presentation } = cues[i]
    const next = cues[i + 1]?.atMs ?? durationMs
    if (!presentation.neck || next - atMs < 150) return
    steps[i * 3] = atMs
    steps[i * 3 + 1] = presentation.neck.yaw
    steps[i * 3 + 2] = presentation.neck.pitch
  }
  return steps
}

function cueIndex(cues: CompiledTimeline['cues'], positionMs: number): number {
  let lo = 0
  let hi = cues.length
  while (lo < hi) {
    const mid = (lo + hi) >>> 1
    if (cues[mid].atMs <= positionMs) lo = mid + 1
    else hi = mid
  }
  return lo - 1
}

export function createSceneRuntime(
  output: SceneOutput,
  clock: SceneClock,
): SceneFactory & {
  close(): AsyncResult<void, SceneError>
} {
  let active: ScenePlayer | undefined
  let closed = false
  let closing: AsyncResult<void, SceneError> | undefined
  return {
    create(source) {
      if (closed) return err({ code: 'closed' })
      let compiled: CompiledTimeline | undefined
      try {
        compiled = compile(source)
      } catch {
        return err({ code: 'invalid-timeline' })
      }
      if (!compiled) return err({ code: 'invalid-timeline' })
      return ok(
        new ScenePlayer(compiled, output, clock, {
          claim(scene) {
            if (closed) return 'closed'
            if (active && active !== scene) return 'busy'
            active = scene
          },
          release(scene) {
            if (active === scene) active = undefined
          },
          isClosed: () => closed,
        }),
      )
    },
    close() {
      closed = true
      closing ??= active?.shutdown() ?? Promise.resolve(ok(undefined))
      return closing
    },
  }
}

type Owner = {
  claim(scene: ScenePlayer): 'busy' | 'closed' | undefined
  release(scene: ScenePlayer): void
  isClosed(): boolean
}

function outputError(cause: unknown): SceneError {
  if (cause instanceof SceneOutputBusy) return { code: 'busy' }
  if (cause instanceof SceneOutputClosed) return { code: 'closed' }
  return { code: 'output-failed', cause }
}

type Completion = {
  result: AsyncResult<void, SceneError>
  resolve(result: Result<void, SceneError>): void
}

function createCompletion(): Completion {
  let resolve!: Completion['resolve']
  const result: AsyncResult<void, SceneError> = new Promise((done) => {
    resolve = done
  })
  return { result, resolve }
}

type NeckSequence = {
  cancel?: () => void
  released?: boolean
  failure?: unknown
  notify?: () => void
}

class ScenePlayer implements Scene {
  #completion: Completion | undefined
  #positionMs = 0
  #status: SceneStatus = 'idle'
  #lastError: SceneError | undefined
  #lease: SceneOutputLease | undefined
  #shutdownFailure: SceneError | undefined
  #onFinished: (() => void) | undefined
  #cancel: (() => void) | undefined
  #version = 0
  #startMs = 0
  #lastCue = -2
  #pending = 0
  #steps?: Float32Array
  #sequence?: NeckSequence
  #checkHandoff?: () => void
  #queue: Promise<unknown> = Promise.resolve()

  constructor(
    private readonly timeline: CompiledTimeline,
    private readonly output: SceneOutput,
    private readonly clock: SceneClock,
    private readonly owner: Owner,
  ) {
    if (output.playNeckSequence) this.#steps = neckSequence(timeline)
  }

  get status(): SceneStatus {
    return this.#status
  }
  get positionMs(): number {
    return this.#status === 'playing' ? this.#currentPosition() : this.#positionMs
  }
  get lastError(): SceneError | undefined {
    return this.#lastError
  }

  start(onFinished?: () => void): AsyncResult<void, SceneError> {
    return this.#command(async () => {
      const result = await this.#start()
      if (result.ok && this.#status === 'playing' && onFinished) this.#onFinished = onFinished
      return result
    })
  }

  #beginSequence(): AsyncResult<void, SceneError> | undefined {
    if (!this.#steps || !this.output.playNeckSequence || this.#pending || this.#lease) return
    if (this.#status !== 'idle' && this.#status !== 'finished') return
    const code = this.owner.claim(this)
    if (code) return Promise.resolve(err({ code }))
    const completion = createCompletion()
    const sequence: NeckSequence = {}
    const done = (cause?: unknown) => {
      if (this.#sequence !== sequence) {
        if (sequence.released) return
        sequence.failure = cause
        sequence.released = true
        sequence.notify?.()
        return
      }
      this.#sequence = undefined
      this.owner.release(this)
      if (cause != null) {
        this.#positionMs = this.#status === 'playing' ? this.#currentPosition() : 0
        const error = outputError(cause)
        this.#lastError = error
        this.#status = error.code === 'output-failed' ? 'failed' : 'idle'
        this.#settle(err(error))
      } else {
        this.#positionMs = this.timeline.durationMs
        this.#status = 'finished'
        this.#settle(ok(undefined))
      }
    }
    this.#completion = completion
    this.#sequence = sequence
    this.#startMs = this.clock.now()
    try {
      const cancel = this.output.playNeckSequence(this.#steps, this.timeline.durationMs, done)
      if (this.#completion !== completion) return completion.result
      sequence.cancel = cancel
      if (!cancel) {
        this.#sequence = undefined
        this.#completion = undefined
        this.owner.release(this)
        return
      }
      this.#lastError = undefined
      this.#positionMs = 0
      this.#status = 'playing'
    } catch (cause) {
      done(cause)
    }
    return completion.result
  }

  #interruptSequence(resumeFrames = false): NeckSequence | undefined {
    const sequence = this.#sequence
    if (!sequence?.cancel) return
    if (resumeFrames) this.#checkHandoff = this.output.captureNeckOwnership?.()
    this.#positionMs = this.#currentPosition()
    this.#sequence = undefined
    sequence.cancel()
    return sequence
  }

  play(): AsyncResult<void, SceneError> {
    const sequence = this.#beginSequence()
    if (sequence) return sequence
    if (this.#sequence && this.#completion && !this.#pending) return this.#completion.result
    return this.#playScheduled()
  }

  async #playScheduled(): AsyncResult<void, SceneError> {
    let completion: AsyncResult<void, SceneError> | undefined
    const started = await this.#command(async () => {
      const result = await this.#start()
      if (!result.ok) return result
      if (this.#status === 'finished') {
        await this.#finish()
      } else {
        this.#completion ??= createCompletion()
        completion = this.#completion.result
      }
      return result
    })
    // Do not wait inside the command queue: ticks, pause and stop also need it.
    return completion ?? started
  }

  async #start(): AsyncResult<void, SceneError> {
    if (this.#status === 'playing') return ok(undefined)
    const error = await this.#open()
    if (error) return err(error)
    this.#unschedule()
    if (this.#status === 'finished' && this.timeline.durationMs > 0) this.#positionMs = 0
    await this.#present(this.#positionMs, true)
    this.#startMs = this.clock.now() - this.#positionMs
    this.#status = this.#positionMs >= this.timeline.durationMs ? 'finished' : 'playing'
    this.#schedule()
    return ok(undefined)
  }

  seekTo(positionMs: number, onFinished?: () => void): AsyncResult<void, SceneError> {
    const valid = validTime(positionMs) && positionMs <= this.timeline.durationMs
    const interrupted = valid ? this.#interruptSequence(true) : undefined
    return this.#command(async () => {
      if (this.#status === 'playing' && onFinished) this.#onFinished = onFinished
      if (!valid) return err({ code: 'invalid-position' })
      const error = await this.#open()
      if (error) {
        if (interrupted) {
          this.#checkHandoff = undefined
          this.#status = 'idle'
          this.#settle(err(error))
        }
        return err(error)
      }
      const resume = this.#status === 'playing'
      this.#unschedule()
      await this.#present(positionMs, true)
      this.#startMs = this.clock.now() - positionMs
      if (positionMs === this.timeline.durationMs && (resume || this.#completion)) {
        await this.#finish()
      } else {
        this.#status = positionMs === this.timeline.durationMs ? 'finished' : resume ? 'playing' : 'paused'
        this.#schedule()
      }
      return ok(undefined)
    }, interrupted)
  }

  pause(): AsyncResult<void, SceneError> {
    const interrupted = this.#interruptSequence(true)
    return this.#command(async () => {
      if (this.#status !== 'playing') return ok(undefined)
      this.#unschedule()
      if (!this.#lease) {
        const error = await this.#open()
        if (error) {
          this.#checkHandoff = undefined
          this.#status = 'idle'
          this.#settle(err(error))
          return err(error)
        }
      }
      if (interrupted) this.#startMs = this.clock.now() - this.#positionMs
      const positionMs = this.#currentPosition()
      if (!this.#isPlaybackExpired()) await this.#present(positionMs, true, this.#isPlaybackExpired)
      if (this.#isPlaybackExpired()) {
        this.#lease?.assertCurrent?.()
        this.#positionMs = this.timeline.durationMs
        await this.#finish()
      } else {
        this.#status = 'paused'
        this.#schedule()
      }
      return ok(undefined)
    }, interrupted)
  }

  stop(): AsyncResult<void, SceneError> {
    const interrupted = this.#interruptSequence()
    return this.#command(async () => {
      await this.#release()
      this.#lastError = undefined
      this.#status = 'idle'
      this.#positionMs = 0
      this.#settle(err({ code: this.owner.isClosed() ? 'closed' : 'canceled' }))
      return ok(undefined)
    }, interrupted)
  }

  async shutdown(): AsyncResult<void, SceneError> {
    const result = await this.stop()
    return this.#shutdownFailure ? err(this.#shutdownFailure) : result
  }

  #command(run: () => AsyncResult<void, SceneError>, interrupted?: NeckSequence): AsyncResult<void, SceneError> {
    this.#pending++
    const next = this.#queue.then(async () => {
      try {
        if (interrupted) {
          // Only a pending torque restore needs a wait. Keep the scene claimed
          // until the previous motion owner has actually released the neck.
          if (!interrupted.released)
            await new Promise<void>((resolve) => {
              interrupted.notify = resolve
            })
          const failure = interrupted.failure
          if (failure != null && !(failure instanceof SceneOutputClosed && this.owner.isClosed())) throw failure
        }
        return await run()
      } catch (cause) {
        let error = outputError(cause)
        try {
          await this.#release()
        } catch (releaseError) {
          if (error.code !== 'output-failed') error = { code: 'output-failed', cause: releaseError }
        }
        if (error.code === 'output-failed' && this.owner.isClosed()) this.#shutdownFailure ??= error
        this.#lastError = error
        this.#status = error.code === 'output-failed' ? 'failed' : 'idle'
        this.#settle(err(error))
        return err(error)
      } finally {
        this.#pending--
      }
    })
    this.#queue = next
    return next
  }

  async #open(): Promise<SceneError | undefined> {
    if (this.owner.isClosed()) return { code: 'closed' }
    if (this.#lease) return
    const code = this.owner.claim(this)
    if (code) return { code }
    try {
      this.#lease = await this.output.acquire(this.timeline.channels)
    } catch (error) {
      if (!(error instanceof SceneOutputBusy)) throw error
      this.owner.release(this)
      return { code: 'busy' }
    }
    this.#lastError = undefined
    if (this.owner.isClosed()) {
      await this.#release()
      return { code: 'closed' }
    }
  }

  async #finish(): Promise<void> {
    await this.#release('finished')
    this.#status = 'finished'
    this.#settle(ok(undefined))
  }

  #settle(result: Result<void, SceneError>): void {
    const completion = this.#completion
    const onFinished = this.#onFinished
    this.#completion = undefined
    this.#onFinished = undefined
    completion?.resolve(result)
    if (result.ok) onFinished?.()
  }

  async #release(reason: Parameters<SceneOutputLease['close']>[0] = 'interrupted'): Promise<void> {
    this.#unschedule()
    this.#checkHandoff = undefined
    const lease = this.#lease
    this.#lease = undefined
    try {
      await lease?.close(reason)
    } catch (cause) {
      if (this.owner.isClosed()) this.#shutdownFailure = { code: 'output-failed', cause }
      throw cause
    } finally {
      this.owner.release(this)
      this.#lastCue = -2
    }
  }

  #currentPosition(): number {
    return Math.min(this.timeline.durationMs, Math.max(this.#positionMs, Math.floor(this.clock.now() - this.#startMs)))
  }

  #isPlaybackExpired = () => this.clock.now() - this.#startMs >= this.timeline.durationMs

  #assertOpen = () => {
    if (this.owner.isClosed()) throw new SceneOutputClosed()
    this.#checkHandoff?.()
  }

  async #present(positionMs: number, force = false, isPlaybackExpired = () => false): Promise<void> {
    this.#assertOpen()
    this.#lease?.assertCurrent?.()
    const index = cueIndex(this.timeline.cues, positionMs)
    const presentation = this.timeline.cues[index]?.presentation ?? EMPTY
    if (index !== this.#lastCue || force || presentation.effect) {
      await this.#lease?.present(presentation, positionMs, this.#assertOpen, isPlaybackExpired)
      this.#assertOpen()
      this.#checkHandoff = undefined
      this.#lastCue = index
    }
    this.#positionMs = positionMs
  }

  #unschedule(): void {
    this.#version++
    this.#cancel?.()
    this.#cancel = undefined
  }

  #schedule(): void {
    const playing = this.#status === 'playing'
    const index = cueIndex(this.timeline.cues, this.#positionMs)
    const presentation = this.timeline.cues[index]?.presentation
    const pollsOwnership = presentation?.neck && this.#lease?.assertCurrent
    if (!playing && !pollsOwnership) return
    const atMs = playing ? this.#currentPosition() : this.#positionMs
    const next = this.timeline.cues[index + 1]?.atMs ?? this.timeline.durationMs
    const needsUpdates = presentation?.effect || pollsOwnership
    const delayMs = playing
      ? Math.max(1, Math.min(next - atMs, needsUpdates ? UPDATE_MS : this.timeline.durationMs - atMs))
      : UPDATE_MS
    const version = this.#version
    this.#cancel = this.clock.schedule(delayMs, () => {
      void this.#command(async () => {
        if (version !== this.#version || this.owner.isClosed()) return ok(undefined)
        this.#cancel = undefined
        if (!playing) {
          this.#lease?.assertCurrent?.()
          this.#schedule()
          return ok(undefined)
        }
        if (this.clock.now() - this.#startMs > this.timeline.durationMs) {
          this.#lease?.assertCurrent?.()
          this.#positionMs = this.timeline.durationMs
          await this.#finish()
          return ok(undefined)
        }
        let expired = false
        await this.#present(this.#currentPosition(), false, () => {
          expired = this.#isPlaybackExpired()
          return expired
        })
        if (expired || this.#positionMs === this.timeline.durationMs) {
          this.#positionMs = this.timeline.durationMs
          await this.#finish()
        } else this.#schedule()
        return ok(undefined)
      })
    })
  }
}
