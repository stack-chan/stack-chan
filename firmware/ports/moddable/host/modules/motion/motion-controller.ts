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

/**
 * Return a cancel handle only after the first pose write is acknowledged.
 * Report a rejected first write synchronously. Cancel stops future writes and
 * reports any pending write error through done, just like normal completion.
 */
export type PlayNeckSequence = (steps: Float32Array, durationMs: number, done: MotionCompletion) => () => void

export type MotionDriver = {
  playNeckSequence?: PlayNeckSequence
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
  shutdownRequested?: true
  releaseCallbacks?: { enable: boolean; notify: MotionCompletion }[]
  cancelSequence?: () => void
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
  #poseRevision = 0
  #torqueRequested = false
  #torqueRequestVersion = 0
  #options: MotionControllerOptions
  #releasingGazeDriver: MotionDriver | undefined
  #gazeCloseCallbacks?: MotionCompletion[]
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

  #interruptGaze(): void {
    const phase = this.#gaze.phase
    if (this.#gaze.isMoving) this.#releasingGazeDriver = this.#driver
    this.#gaze.reset()
    this.updating = false
    this.#clearReleaseTorqueTimer()
    if (phase === MotionPhase.Settling) this.#releaseInterruptedGazeTorque()
  }

  close(callback?: MotionCompletion): void {
    this.#stopPosePolling()
    const waitForGaze = this.#gaze.isMoving || this.#releasingGazeDriver !== undefined
    if (waitForGaze && callback) {
      this.#gazeCloseCallbacks ??= []
      this.#gazeCloseCallbacks.push(callback)
    }
    this.#interruptGaze()
    if (waitForGaze) return
    const owner = this.#temporaryMotion
    if (owner) {
      this.cancelTorqueRestore()
      owner.closeCallbacks ??= []
      if (callback) owner.closeCallbacks.push(callback)
      owner.cancelSequence?.()
      owner.finish?.()
    } else {
      callback?.()
    }
  }

  useDriver(driver: MotionDriver) {
    this.#poseRevision++
    if (this.#driver != null) {
      if (this.#temporaryMotion) {
        this.#temporaryMotion.superseded = true
        this.#temporaryMotion.cancelSequence?.()
      }
      if (this.#gaze.isMoving) {
        this.#interruptGaze()
        this.#stopPosePollingIfIdle()
      }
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

  captureNeckOwnership(): () => void {
    const revision = this.#poseRevision
    return () => {
      if (revision !== this.#poseRevision) throw new MotionOwnershipLost('Neck sequence was superseded')
    }
  }

  setPose(pose: Pose, time?: number, callback?: MotionCompletion): void {
    this.#poseRevision++
    if (this.#temporaryMotion) {
      this.#temporaryMotion.superseded = true
      this.#temporaryMotion.cancelSequence?.()
    }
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
      this.#driver.setTorque(torque || owner?.driver === this.#driver, complete)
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

  playNeckSequence(steps: Float32Array, durationMs: number, done: MotionCompletion): (() => void) | undefined {
    const driver = this.#driver
    const play = driver.playNeckSequence
    if (!play || !this.#torqueRequested) return undefined
    let cancel = () => {}
    this.withTemporaryTorque((_, finish) => {
      const owner = this.#temporaryMotion
      if (!owner) throw new MotionOwnershipLost('Sequence requires temporary motion ownership')
      cancel = play.call(driver, steps, durationMs, finish)
      owner.cancelSequence = cancel
    }, done)
    return cancel
  }

  withTemporaryTorque(
    move: (setPose: WriteMotionPose, done: MotionCompletion, assertCurrent: () => void) => void,
    callback: MotionCompletion,
  ): void {
    if (this.#temporaryMotion || this.#gaze.isMoving || this.#releasingGazeDriver) {
      callback(new MotionBusy('Motion is already owned'))
      return
    }
    const driver = this.#driver
    const owner: TemporaryMotion = { driver, superseded: false }
    this.#temporaryMotion = owner
    const interruption = () => {
      if (owner.superseded || owner.releaseCallbacks) return new MotionOwnershipLost('Temporary motion was superseded')
      if (owner.shutdownRequested) return new MotionTorqueCanceled('Temporary motion was canceled for shutdown')
    }
    const finish: MotionCompletion = (motionError) => {
      if (owner.releaseCallbacks) return
      motionError ??= interruption()
      const callbacks: NonNullable<TemporaryMotion['releaseCallbacks']> = []
      owner.releaseCallbacks = callbacks
      let appliedTorque = true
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
        // A recovery pose must never overwrite a newer owner's command, even
        // when cancel reports a pending write failure or release fails later.
        const failure = releaseError ?? motionError
        if (owner.superseded && !(failure instanceof MotionOwnershipLost)) {
          callback(new MotionOwnershipLost('Temporary motion was superseded', { cause: failure }))
        } else callback(failure)
        for (const { enable, notify } of callbacks) {
          const notEnabled = enable && !appliedTorque ? new MotionTorqueCanceled('Torque enable canceled') : undefined
          notify(releaseError ?? notEnabled)
        }
        for (const notify of owner.closeCallbacks ?? []) notify(releaseError)
      }
      restore()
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
      if (this.#torqueRequested) begin()
      else driver.setTorque(true, begin)
    } catch (error) {
      finish(error)
    }
  }

  updatePose(_id?: unknown): void {
    if (this.updating || this.#releasingGazeDriver || this.#options.isPaused()) {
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
        this.#failGaze()
      }
      return
    }
    this.updating = this.#gaze.isUpdating
    if (effect.stopPolling) {
      this.#stopPosePolling()
    }
  }

  #handleTorqueEnabled: MotionCompletion = (torqueError) => {
    if (this.#releasingGazeDriver) {
      this.#releaseInterruptedGazeTorque()
      return
    }
    if (torqueError) {
      trace(`[MotionController] set torque failed: ${String(torqueError)}\n`)
      this.#failGaze()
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
      this.#failGaze()
    }
  }

  #handleMotionApplied: MotionCompletion = (moveError) => {
    if (this.#releasingGazeDriver) {
      this.#releaseInterruptedGazeTorque()
      return
    }
    if (moveError) {
      trace(`[MotionController] apply rotation failed: ${String(moveError)}\n`)
      this.#failGaze()
      return
    }
    const effect = this.#gaze.onMotionApplied()
    if (effect.kind === MotionEffectKind.ScheduleTorqueRelease) {
      try {
        this.#clearReleaseTorqueTimer()
        this.#releaseTorqueHandler = Timer.set(this.#releaseTorque, effect.settleDelayMs)
      } catch (error) {
        trace(`[MotionController] release torque failed: ${String(error)}\n`)
        this.#failGaze()
      }
    }
    this.updating = this.#gaze.isUpdating
  }

  #failGaze(): void {
    const effect = this.#gaze.onError()
    this.updating = this.#gaze.isUpdating
    if (effect.stopPolling) this.#stopPosePolling()
    this.#releasingGazeDriver = this.#driver
    this.#releaseInterruptedGazeTorque()
  }

  #releaseInterruptedGazeTorque(): void {
    const driver = this.#releasingGazeDriver
    if (!driver) return
    if (driver === this.#driver && this.#torqueRequested) {
      this.#handleTorqueReleased()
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
    if (this.#releasingGazeDriver) {
      this.#releasingGazeDriver = undefined
      const callbacks = this.#gazeCloseCallbacks
      this.#gazeCloseCallbacks = undefined
      if (callbacks) for (const notify of callbacks) notify(releaseError)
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
