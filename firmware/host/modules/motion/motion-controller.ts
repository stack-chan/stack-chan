import { secondsToCentiseconds, secondsToMilliseconds } from 'domain-values'
import { GazeTrackingAggregate, type MotionControllerPose, MotionEffectKind, MotionPhase } from 'gaze-tracking-state'
import type { Maybe, Pose, Rotation as RotationType, Vector3 } from 'stackchan-util'
import Timer from 'timer'

const INTERVAL_POSE = 1000 / 10

export type MotionDurationSeconds = number
export type ServoGoalTimeMilliseconds = number
export type ServoGoalTimeCentiseconds = number
export type MotionCompletion = (error?: unknown) => void
export type MotionResultCallback<T> = (result: T) => void
export type { MotionControllerPose }

type WriteMotionPose = (pose: Pose, time: MotionDurationSeconds | undefined, callback: MotionCompletion) => void

export type MotionDriver = {
  readYaw?: (callback: MotionResultCallback<Maybe<number>>) => void
  readYawSpeed?: (callback: MotionResultCallback<Maybe<number>>) => void
  readPitch?: (callback: MotionResultCallback<Maybe<number>>) => void
  acquireYawPWM?: (callback: MotionCompletion) => void
  prepareYawPWM?: (callback: MotionCompletion) => void
  renewYawPWM?: (receivedAt: number) => void
  restoreYawPWM?: (callback: MotionCompletion) => void
  writeYawPWM?: (velocity: number, callback: MotionCompletion) => void
  applyPitch?: (pitch: number, time: MotionDurationSeconds, callback: MotionCompletion) => void
  applyRotation: (ori: RotationType, time?: MotionDurationSeconds, callback?: MotionCompletion) => void
  getRotation: (callback: MotionResultCallback<Maybe<RotationType>>) => void
  setTorque: (torque: boolean, callback?: MotionCompletion) => void
  onAttached?: () => void
  onDetached?: () => void
}

export class MotionBusy extends Error {}

export class MotionOwnershipLost extends Error {
  readonly code = 'motion-ownership-lost'
}

export class MotionTorqueCanceled extends Error {}

type TemporaryMotion = {
  driver: MotionDriver
  superseded: boolean
  yawPWM: boolean
  shutdownRequested?: true
  releaseCallbacks?: { enable: boolean; notify: MotionCompletion }[]
  finish?: MotionCompletion
  closeCallbacks?: MotionCompletion[]
}

export type MotionControllerConstructorParam = {
  driver: MotionDriver
  pose?: MotionControllerPose
}

type MotionControllerOptions = {
  isPaused: () => boolean
}

export function motionDurationSecondsToMilliseconds(duration: MotionDurationSeconds): ServoGoalTimeMilliseconds {
  return secondsToMilliseconds(duration)
}

export function motionDurationSecondsToCentiseconds(duration: MotionDurationSeconds): ServoGoalTimeCentiseconds {
  return secondsToCentiseconds(duration)
}

export class MotionController {
  // The constructor always initializes this through useDriver, including attachment.
  #driver!: MotionDriver
  #gaze: GazeTrackingAggregate
  #temporaryMotion: TemporaryMotion | undefined
  #torqueRequested = false
  #torqueRequestVersion = 0
  #options: MotionControllerOptions
  #closingGazeDriver: MotionDriver | undefined
  #releaseTorqueHandler: ReturnType<typeof Timer.set> | undefined
  #updatePoseHandler: ReturnType<typeof Timer.repeat> | undefined
  #updatePose = () => this.updatePose()
  updating = false

  constructor(params: MotionControllerConstructorParam, options: MotionControllerOptions) {
    this.#options = options
    this.#gaze = new GazeTrackingAggregate({ pose: params.pose })
    this.useDriver(params.driver)
  }

  get driver(): MotionDriver {
    return this.#driver
  }

  get gazePoint(): Vector3 | null {
    return this.#gaze.gazePoint
  }

  get pose(): MotionControllerPose {
    return this.#gaze.pose
  }

  close(callback?: MotionCompletion): void {
    const phase = this.#gaze.phase
    if (this.#gaze.isMoving) this.#closingGazeDriver = this.#driver
    this.#gaze.reset()
    this.updating = false
    this.#stopPosePolling()
    this.#clearReleaseTorqueTimer()
    if (phase === MotionPhase.Settling) this.#releaseClosedGazeTorque(true)
    const owner = this.#temporaryMotion
    if (owner) {
      this.cancelTorqueRestore()
      owner.closeCallbacks ??= []
      if (callback) owner.closeCallbacks.push(callback)
      owner.finish?.()
    } else {
      callback?.()
    }
  }

  useDriver(driver: MotionDriver) {
    if (this.#driver != null) {
      if (this.#temporaryMotion) this.#temporaryMotion.superseded = true
      this.#driver.onDetached?.()
    }
    this.#driver = driver
    this.#driver.onAttached?.()
  }

  lookAt(position?: Vector3 | null) {
    if (position == null) {
      this.lookAway()
      return
    }
    this.#gaze.setGazePoint(position)
    this.#startPosePolling()
    this.updatePose()
  }

  lookAway() {
    this.#gaze.setGazePoint(null)
    this.#stopPosePollingIfIdle()
  }

  setPose(pose: Pose, time?: number, callback?: MotionCompletion): void {
    if (this.#temporaryMotion) this.#temporaryMotion.superseded = true
    this.#driver.applyRotation(pose.rotation, time, callback)
  }

  setTorque(torque: boolean, callback?: MotionCompletion): void {
    const version = ++this.#torqueRequestVersion
    this.#torqueRequested = torque
    const complete: MotionCompletion = (error) => {
      if (error != null && version === this.#torqueRequestVersion) this.#torqueRequested = false
      callback?.(error)
    }
    const owner = this.#temporaryMotion
    if (owner?.driver === this.#driver && owner.releaseCallbacks) {
      owner.releaseCallbacks.push({ enable: torque, notify: complete })
      return
    }
    try {
      if (owner?.driver === this.#driver && owner.yawPWM) complete()
      else this.#driver.setTorque(torque || owner?.driver === this.#driver, complete)
    } catch (error) {
      if (version === this.#torqueRequestVersion) this.#torqueRequested = false
      throw error
    }
  }

  cancelTorqueRestore(): void {
    this.#torqueRequestVersion++
    this.#torqueRequested = false
    if (this.#temporaryMotion) this.#temporaryMotion.shutdownRequested = true
  }

  releaseExplicitTorque(callback: MotionCompletion): void {
    this.#driver.setTorque(false, callback)
  }

  withTemporaryTorque(
    move: (setPose: WriteMotionPose, done: MotionCompletion, assertCurrent: () => void) => void,
    callback: MotionCompletion,
    yawPWM = false,
  ): void {
    if (this.#temporaryMotion || this.#gaze.isMoving || this.#closingGazeDriver) {
      callback(new MotionBusy('Motion is already owned'))
      return
    }
    const driver = this.#driver
    const owner: TemporaryMotion = { driver, superseded: false, yawPWM }
    this.#temporaryMotion = owner
    const interruption = () => {
      if (owner.superseded) return new MotionOwnershipLost('Temporary motion was superseded')
      if (owner.shutdownRequested) return new MotionTorqueCanceled('Temporary motion was canceled for shutdown')
    }
    const finish: MotionCompletion = (motionError) => {
      if (owner.releaseCallbacks) return
      motionError ??= interruption()
      owner.superseded = true
      const callbacks: NonNullable<TemporaryMotion['releaseCallbacks']> = []
      owner.releaseCallbacks = callbacks
      if (yawPWM && driver === this.#driver) this.#torqueRequested = false
      let appliedTorque: boolean | undefined = yawPWM ? undefined : true
      const restore: MotionCompletion = (releaseError) => {
        const requestedTorque = driver === this.#driver && this.#torqueRequested
        if (
          releaseError == null &&
          (driver === this.#driver || owner.closeCallbacks) &&
          appliedTorque !== requestedTorque
        ) {
          appliedTorque = requestedTorque
          try {
            driver.setTorque(appliedTorque, restore)
            return
          } catch (error) {
            releaseError = error
          }
        }
        if (this.#temporaryMotion !== owner) return
        this.#temporaryMotion = undefined
        if (releaseError != null && driver === this.#driver) this.#torqueRequested = false
        callback(releaseError ?? motionError)
        for (const { enable, notify } of callbacks) {
          const notEnabled = enable && !appliedTorque ? new MotionTorqueCanceled('Torque enable canceled') : undefined
          notify(releaseError ?? notEnabled)
        }
        for (const notify of owner.closeCallbacks ?? []) notify(releaseError)
      }
      const releaseTorque: MotionCompletion = (error) => {
        motionError ??= error
        if (yawPWM) {
          try {
            driver.setTorque(false, (offError) => {
              appliedTorque = false
              restore(offError)
            })
          } catch (offError) {
            restore(offError)
          }
        } else restore()
      }
      if (driver.restoreYawPWM) driver.restoreYawPWM(releaseTorque)
      else releaseTorque()
    }
    const setPose: WriteMotionPose = (pose, time, done) => {
      const error = interruption()
      if (error) {
        done(error)
        return
      }
      const complete: MotionCompletion = (cause) => done(cause ?? interruption())
      driver.applyRotation(pose.rotation, time, complete)
    }
    const begin: MotionCompletion = (error) => {
      owner.finish = finish
      const failure = error ?? interruption()
      if (failure != null) {
        finish(failure)
        return
      }
      try {
        move(setPose, finish, () => {
          const error = interruption()
          if (error) throw error
        })
      } catch (moveError) {
        finish(moveError)
      }
    }
    try {
      if (yawPWM) {
        if (driver.acquireYawPWM) driver.acquireYawPWM(begin)
        else begin(new Error('Yaw PWM ownership unavailable'))
      } else if (this.#torqueRequested) begin()
      else driver.setTorque(true, begin)
    } catch (error) {
      finish(error)
    }
  }

  updatePose(_id?: unknown): void {
    if (this.updating || this.#closingGazeDriver || this.#options.isPaused()) {
      return
    }
    const effect = this.#gaze.requestPoll(false)
    if (effect.kind !== MotionEffectKind.ReadRotation) {
      return
    }
    this.updating = this.#gaze.isUpdating
    try {
      this.#driver.getRotation(this.#handleRotation)
    } catch (error) {
      trace(`[MotionController] get rotation failed: ${String(error)}\n`)
      const failureEffect = this.#gaze.onPoseReadError()
      this.updating = this.#gaze.isUpdating
      if (failureEffect.stopPolling) {
        this.#stopPosePolling()
      }
    }
  }

  #handleRotation: MotionResultCallback<Maybe<RotationType>> = (result) => {
    const effect = this.#gaze.onRotationSampled(result, this.#temporaryMotion !== undefined)
    if (effect.kind === MotionEffectKind.EnableTorque) {
      try {
        this.#driver.setTorque(effect.torque, this.#handleTorqueEnabled)
      } catch (error) {
        trace(`[MotionController] set torque failed: ${String(error)}\n`)
        const failureEffect = this.#gaze.onError()
        this.updating = this.#gaze.isUpdating
        if (failureEffect.stopPolling) {
          this.#stopPosePolling()
        }
      }
      return
    }
    this.updating = this.#gaze.isUpdating
    if (effect.stopPolling) {
      this.#stopPosePolling()
    }
  }

  #handleTorqueEnabled: MotionCompletion = (torqueError) => {
    if (this.#closingGazeDriver) {
      this.#releaseClosedGazeTorque(torqueError == null)
      return
    }
    if (torqueError) {
      trace(`[MotionController] set torque failed: ${String(torqueError)}\n`)
      const failureEffect = this.#gaze.onError()
      this.updating = this.#gaze.isUpdating
      if (failureEffect.stopPolling) {
        this.#stopPosePolling()
      }
      return
    }
    const effect = this.#gaze.onTorqueEnabled()
    if (effect.kind !== MotionEffectKind.ApplyRotation) {
      this.updating = this.#gaze.isUpdating
      if (effect.stopPolling) {
        this.#stopPosePolling()
      }
      return
    }
    try {
      this.#driver.applyRotation(effect.targetRotation, effect.durationSeconds, this.#handleMotionApplied)
    } catch (error) {
      trace(`[MotionController] apply rotation failed: ${String(error)}\n`)
      const failureEffect = this.#gaze.onError()
      this.updating = this.#gaze.isUpdating
      if (failureEffect.stopPolling) {
        this.#stopPosePolling()
      }
    }
  }

  #handleMotionApplied: MotionCompletion = (moveError) => {
    if (this.#closingGazeDriver) {
      this.#releaseClosedGazeTorque(true)
      return
    }
    if (moveError) {
      trace(`[MotionController] apply rotation failed: ${String(moveError)}\n`)
      const failureEffect = this.#gaze.onError()
      this.updating = this.#gaze.isUpdating
      if (failureEffect.stopPolling) {
        this.#stopPosePolling()
      }
      return
    }
    const effect = this.#gaze.onMotionApplied()
    if (effect.kind === MotionEffectKind.ScheduleTorqueRelease) {
      try {
        this.#clearReleaseTorqueTimer()
        this.#releaseTorqueHandler = Timer.set(this.#releaseTorque, effect.settleDelayMs)
      } catch (error) {
        trace(`[MotionController] release torque failed: ${String(error)}\n`)
        const failureEffect = this.#gaze.onError()
        if (failureEffect.stopPolling) {
          this.#stopPosePolling()
        }
      }
    }
    this.updating = this.#gaze.isUpdating
  }

  #releaseClosedGazeTorque(torqueEnabled: boolean): void {
    const driver = this.#closingGazeDriver
    if (!driver) return
    if (!torqueEnabled || (driver === this.#driver && this.#torqueRequested)) {
      this.#closingGazeDriver = undefined
      return
    }
    try {
      driver.setTorque(false, this.#handleTorqueReleased)
    } catch (error) {
      this.#handleTorqueReleased(error)
    }
  }

  #releaseTorque = () => {
    this.#releaseTorqueHandler = undefined
    const effect = this.#gaze.onSettleElapsed(this.#torqueRequested)
    if (effect.kind !== MotionEffectKind.ReleaseTorque) {
      if (effect.stopPolling) {
        this.#stopPosePolling()
      }
      return
    }
    try {
      this.#driver.setTorque(effect.torque, this.#handleTorqueReleased)
    } catch (error) {
      trace(`[MotionController] release torque failed: ${String(error)}\n`)
      const failureEffect = this.#gaze.onError()
      this.updating = this.#gaze.isUpdating
      if (failureEffect.stopPolling) {
        this.#stopPosePolling()
      }
    }
  }

  #handleTorqueReleased: MotionCompletion = (releaseError) => {
    if (releaseError) {
      trace(`[MotionController] release torque failed: ${String(releaseError)}\n`)
    }
    if (this.#closingGazeDriver) {
      this.#closingGazeDriver = undefined
      return
    }
    const effect = this.#gaze.onTorqueReleased()
    this.updating = this.#gaze.isUpdating
    if (effect.stopPolling) {
      this.#stopPosePolling()
    }
  }

  #startPosePolling(): void {
    if (this.#updatePoseHandler) return
    this.#updatePoseHandler = Timer.repeat(this.#updatePose, INTERVAL_POSE)
  }

  #stopPosePolling(): void {
    if (!this.#updatePoseHandler) return
    Timer.clear(this.#updatePoseHandler)
    this.#updatePoseHandler = undefined
  }

  #stopPosePollingIfIdle(): void {
    if (!this.#gaze.shouldStopPolling) return
    this.#stopPosePolling()
  }

  #clearReleaseTorqueTimer(): void {
    if (!this.#releaseTorqueHandler) return
    Timer.clear(this.#releaseTorqueHandler)
    this.#releaseTorqueHandler = undefined
  }
}
