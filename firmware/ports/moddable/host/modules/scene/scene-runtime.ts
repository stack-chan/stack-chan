import { Emoticon, type EmoticonKey } from 'effects/emoticon'
import { type Emotion, toPiuColorString } from 'face-state'
import { type HandPairState, Hands } from 'hands'
import { MotionBusy, type MotionController, MotionTorqueCanceled } from 'motion-controller'
import { type Container as PiuContainer, type Content as PiuContent, type Port as PiuPort, Port, Texture } from 'piu/MC'
import {
  createSceneRuntime,
  type NeckPose,
  type SceneObject,
  SceneOutputBusy,
  SceneOutputClosed,
  type SceneOutputLease,
} from 'stackchan/scene'
import type { Pose } from 'stackchan-util'
import Time from 'time'
import Timer from 'timer'

type OverlayPort = {
  addEffect(content: PiuContent, key: symbol): void
  removeEffect(content: PiuContent): void
}

export type RuntimeScenePorts = {
  getOverlayPort(): OverlayPort
  openSceneExpression(): { set(emotion: Emotion | undefined): void; close(): void }
  captureNeckOwnership?: MotionController['captureNeckOwnership']
  playNeckSequence?: MotionController['playNeckSequence']
  withTemporaryTorque: MotionController['withTemporaryTorque']
}

const SCENE_EFFECT_KEY = Symbol()
const SCENE_HANDS_KEY = Symbol()
const SCENE_OBJECT_KEY = Symbol()
const SCENE_LAYER_KEYS = [SCENE_EFFECT_KEY, SCENE_HANDS_KEY, SCENE_OBJECT_KEY]
const EMPTY_HANDS: HandPairState = {}
const MIN_NECK_TRANSITION_SECONDS = 0.15

class ObjectBehavior extends Behavior {
  #object?: SceneObject
  #texture?: InstanceType<typeof Texture>
  #color = '#000000'

  onSceneObject(port: PiuPort, object: SceneObject | undefined) {
    if (object === this.#object) return
    const previous = this.#object
    const texture =
      object?.texture === previous?.texture ? this.#texture : object?.texture ? new Texture(object.texture) : undefined
    if (texture && object && (object.width > texture.width || object.height > texture.height))
      throw new RangeError('Scene object is larger than its texture')
    this.#texture = texture
    this.#object = object
    if (previous) port.invalidate(previous.x, previous.y, previous.width, previous.height)
    if (object) {
      this.#color = toPiuColorString(object.color)
      port.invalidate(object.x, object.y, object.width, object.height)
    }
  }

  onDraw(port: PiuPort) {
    const object = this.#object
    if (!object) return
    const { x, y, width, height } = object
    if (this.#texture) port.drawTexture(this.#texture, this.#color, x, y, 0, 0, width, height)
    else port.fillColor(this.#color, x, y, width, height)
  }
}

const SceneObjectPort = Port.template(() => ({
  left: 0,
  right: 0,
  top: 0,
  bottom: 0,
  active: false,
  Behavior: ObjectBehavior,
}))

type NeckLease = {
  assertCurrent(): void
  move(pose: NeckPose): Promise<void>
  close(): Promise<void>
}

function sceneMotionError(error: unknown): unknown {
  if (error instanceof MotionBusy) return new SceneOutputBusy()
  return error instanceof MotionTorqueCanceled ? new SceneOutputClosed() : error
}

function acquireNeck(withTemporaryTorque: RuntimeScenePorts['withTemporaryTorque']): Promise<NeckLease> {
  return new Promise((resolve, reject) => {
    let ready = false
    let finish: (() => void) | undefined
    let resolveClosed!: () => void
    let rejectClosed!: (error: unknown) => void
    const closed = new Promise<void>((resolve, reject) => {
      resolveClosed = resolve
      rejectClosed = reject
    })
    const target: Pose = { position: { x: 0, y: 0, z: 0 }, rotation: { y: 0, p: 0, r: 0 } }
    withTemporaryTorque(
      (apply, done, assertCurrent) => {
        ready = true
        finish = () => done()
        resolve({
          assertCurrent() {
            try {
              assertCurrent()
            } catch (error) {
              throw sceneMotionError(error)
            }
          },
          move(pose) {
            target.rotation.y = pose.yaw
            target.rotation.p = pose.pitch
            return new Promise((resolve, reject) => {
              apply(target, MIN_NECK_TRANSITION_SECONDS, (error) =>
                error == null ? resolve() : reject(sceneMotionError(error)),
              )
            })
          },
          close() {
            const close = finish
            finish = undefined
            close?.()
            return closed
          },
        })
      },
      (error) => {
        if (!ready) reject(sceneMotionError(error))
        else if (error == null || error instanceof MotionTorqueCanceled) resolveClosed()
        else rejectClosed(error)
      },
    )
  })
}

function currentTick(): number {
  return Time.ticks ?? Date.now()
}

function elapsedTicks(start: number, end: number): number {
  return Time.delta(start, end) ?? Math.max(0, end - start)
}

function present(ports: RuntimeScenePorts, useExpression: boolean): SceneOutputLease {
  const overlay = ports.getOverlayPort()
  let face: ReturnType<RuntimeScenePorts['openSceneExpression']> | undefined
  let hands: PiuPort | undefined
  let lastHands: HandPairState | null | undefined
  let object: PiuPort | undefined
  let lastObject: SceneObject | null | undefined
  let effect: PiuContainer | undefined
  let effectKey: EmoticonKey | undefined
  let expression: Emotion | undefined
  let position: NeckPose | undefined
  let neck: NeckLease | undefined
  let lastMoveAckAt: number | undefined
  const releaseNeck = () => {
    const ownedNeck = neck
    neck = undefined
    position = undefined
    lastMoveAckAt = undefined
    return ownedNeck?.close()
  }
  return {
    assertCurrent() {
      neck?.assertCurrent()
    },
    async present(frame, positionMs, assertOpen, isPlaybackExpired) {
      if (frame.neck) {
        if (!neck) {
          neck = await acquireNeck(ports.withTemporaryTorque)
          assertOpen()
          neck.assertCurrent()
        }
        if (frame.neck.yaw !== position?.yaw || frame.neck.pitch !== position?.pitch) {
          if (isPlaybackExpired()) return
          await neck.move(frame.neck)
          lastMoveAckAt = currentTick()
          assertOpen()
          position = frame.neck
        }
      } else if (neck) {
        await releaseNeck()
        assertOpen()
      }
      const nextEffect = frame.effect ?? undefined
      if (nextEffect !== effectKey || (frame.hands && !hands) || (frame.object && !object)) {
        const previousLayers = [effect, hands, object]
        let nextEffectLayer = effect
        if (nextEffect !== effectKey)
          nextEffectLayer = nextEffect ? new Emoticon({ key: nextEffect, sceneTime: true }) : undefined
        const nextHands = hands ?? (frame.hands ? new Hands() : undefined)
        const nextObject = object ?? (frame.object ? new SceneObjectPort() : undefined)
        const layers = [nextEffectLayer, nextHands, nextObject]
        const firstChange = layers.findIndex((layer, index) => layer !== previousLayers[index])
        for (let index = firstChange; index < layers.length; index++) {
          const previous = previousLayers[index]
          if (previous) overlay.removeEffect(previous)
        }
        effect = nextEffectLayer
        hands = nextHands
        object = nextObject
        effectKey = nextEffect
        for (let index = firstChange; index < layers.length; index++) {
          const layer = layers[index]
          if (layer) overlay.addEffect(layer, SCENE_LAYER_KEYS[index])
        }
      }
      if (effect) effect.delegate('onSceneTime', positionMs - frame.effectStartedMs)
      if (frame.hands !== lastHands) {
        lastHands = frame.hands
        hands?.delegate('onHandPoseChanged', frame.hands ?? EMPTY_HANDS)
      }
      if (frame.object !== lastObject) {
        lastObject = frame.object
        object?.delegate('onSceneObject', frame.object ?? undefined)
      }
      const nextExpression = frame.expression ?? undefined
      if (useExpression) face ??= ports.openSceneExpression()
      if (nextExpression !== expression) {
        expression = nextExpression
        face?.set(expression)
      }
    },
    async close(reason) {
      // The driver acknowledges the command, not the end of mechanical travel.
      // At natural completion, don't cut torque before the last commanded move has had time to run.
      if (reason === 'finished' && lastMoveAckAt !== undefined) {
        const remainingMs = MIN_NECK_TRANSITION_SECONDS * 1000 - elapsedTicks(lastMoveAckAt, currentTick())
        if (remainingMs > 0) await new Promise<void>((resolve) => Timer.set(() => resolve(), remainingMs))
      }
      let failed = false
      let failure: unknown
      const remember = (error: unknown) => {
        if (failed) return
        failed = true
        failure = error
      }
      for (const layer of [effect, hands, object]) {
        if (!layer) continue
        try {
          overlay.removeEffect(layer)
        } catch (error) {
          remember(error)
        }
      }
      try {
        face?.close()
      } catch (error) {
        remember(error)
      }
      try {
        await releaseNeck()
      } catch (error) {
        remember(error)
      }
      if (failed) throw failure
    },
  }
}

export function createRuntimeScene(ports: RuntimeScenePorts) {
  let tick = currentTick()
  let elapsed = 0
  return createSceneRuntime(
    {
      captureNeckOwnership: ports.captureNeckOwnership,
      playNeckSequence:
        ports.playNeckSequence &&
        ((steps, durationMs, done) =>
          ports.playNeckSequence?.(steps, durationMs, (error) => done(sceneMotionError(error)))),
      acquire(channels) {
        return present(ports, channels.expression)
      },
    },
    {
      now() {
        const next = currentTick()
        elapsed += elapsedTicks(tick, next)
        tick = next
        return elapsed
      },
      schedule(delayMs, callback) {
        const timer = Timer.set(callback, delayMs)
        return () => Timer.clear(timer)
      },
    },
  )
}
