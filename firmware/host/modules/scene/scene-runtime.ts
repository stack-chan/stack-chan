import { Emoticon, type EmoticonKey } from 'effects/emoticon'
import { type Emotion, toPiuColorString } from 'face-state'
import { type HandPairState, Hands } from 'hands'
import { type MotionController, MotionOwnershipLost } from 'motion-controller'
import { type Container as PiuContainer, type Content as PiuContent, type Port as PiuPort, Port, Texture } from 'piu/MC'
import {
  createSceneRuntime,
  type NeckPose,
  type SceneObject,
  SceneOutputBusy,
  type SceneOutputLease,
} from 'stackchan/scene'
import type { Pose } from 'stackchan-util'
import Time from 'time'
import Timer from 'timer'

type OverlayPort = {
  addEffect(content: PiuContent): void
  removeEffect(content: PiuContent): void
}

export type RuntimeScenePorts = {
  getOverlayPort(): OverlayPort
  openSceneExpression(): { set(emotion: Emotion | undefined): void; close(): void }
  withTemporaryTorque: MotionController['withTemporaryTorque']
}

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
  isCurrent(): boolean
  move(pose: NeckPose): Promise<void>
  close(): Promise<void>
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
      (apply, done, isCurrent) => {
        ready = true
        finish = () => done()
        resolve({
          isCurrent,
          move(pose) {
            target.rotation.y = pose.yaw
            target.rotation.p = pose.pitch
            return new Promise((resolve, reject) => {
              apply(target, MIN_NECK_TRANSITION_SECONDS, (error) => (error == null ? resolve() : reject(error)))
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
        if (!ready) reject(error ?? new SceneOutputBusy())
        else if (error == null) resolveClosed()
        else rejectClosed(error)
      },
      { reportSuperseded: true },
    )
  })
}

function present(ports: RuntimeScenePorts, neck: NeckLease | undefined, useExpression: boolean): SceneOutputLease {
  const overlay = ports.getOverlayPort()
  const face = useExpression ? ports.openSceneExpression() : undefined
  let hands: PiuPort | undefined
  let lastHands: HandPairState | null | undefined
  let object: PiuPort | undefined
  let lastObject: SceneObject | null | undefined
  let effect: PiuContainer | undefined
  let effectKey: EmoticonKey | undefined
  let expression: Emotion | undefined
  let position: NeckPose | undefined
  return {
    present(frame, positionMs) {
      if (neck && !neck.isCurrent()) throw new MotionOwnershipLost('Scene neck motion was superseded')
      const nextEffect = frame.effect ?? undefined
      if (nextEffect !== effectKey) {
        if (effect) overlay.removeEffect(effect)
        effect = undefined
        if (nextEffect) {
          effect = new Emoticon({ key: nextEffect, sceneTime: true })
          overlay.addEffect(effect)
        }
        effectKey = nextEffect
      }
      if (effect) effect.delegate('onSceneTime', positionMs - frame.effectStartedMs)
      if (frame.hands !== lastHands) {
        lastHands = frame.hands
        if (frame.hands && !hands) {
          hands = new Hands()
          overlay.addEffect(hands)
        }
        hands?.delegate('onHandPoseChanged', frame.hands ?? EMPTY_HANDS)
      }
      if (frame.object !== lastObject) {
        lastObject = frame.object
        if (frame.object && !object) {
          object = new SceneObjectPort()
          overlay.addEffect(object)
        }
        object?.delegate('onSceneObject', frame.object ?? undefined)
      }
      const nextExpression = frame.expression ?? undefined
      if (nextExpression !== expression) {
        expression = nextExpression
        face?.set(expression)
      }
      if (frame.neck && (frame.neck.yaw !== position?.yaw || frame.neck.pitch !== position?.pitch)) {
        position = frame.neck
        return neck?.move(position)
      }
    },
    async close() {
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
        await neck?.close()
      } catch (error) {
        remember(error)
      }
      if (failed) throw failure
    },
  }
}

export function createRuntimeScene(ports: RuntimeScenePorts) {
  let tick = Time.ticks
  let elapsed = 0
  return createSceneRuntime(
    {
      async acquire(channels) {
        const neck = channels.neck ? await acquireNeck(ports.withTemporaryTorque) : undefined
        try {
          return present(ports, neck, channels.expression)
        } catch (error) {
          await neck?.close()
          throw error
        }
      },
    },
    {
      now() {
        const next = Time.ticks
        elapsed += Time.delta(tick, next)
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
