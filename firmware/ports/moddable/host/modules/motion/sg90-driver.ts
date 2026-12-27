import PWM from 'embedded:io/pwm'
import {
  type MotionCompletion,
  type MotionDurationSeconds,
  type MotionResultCallback,
  motionDurationSecondsToMilliseconds,
} from 'motion-controller'
import { neckTargetRad } from 'neck-trajectory'
import type { Maybe, Rotation } from 'stackchan-util'
import Time from 'time'
import Timer from 'timer'

const INTERVAL = 16.5

class Servo {
  #pwm: PWM
  #min: number
  #max: number

  constructor(param: { pin: number; min?: number; max?: number }) {
    const TAREGET_PERIOD = 18
    this.#pwm = new PWM({
      pin: param.pin,
      hz: Math.floor(1000 / TAREGET_PERIOD),
    })

    const min = param.min ?? 500
    const max = param.max ?? 2400
    const range = 2 ** this.#pwm.resolution - 1
    this.#min = Math.ceil((min / 1000 / TAREGET_PERIOD) * range)
    this.#max = Math.floor((max / 1000 / TAREGET_PERIOD) * range)
  }

  write(degrees: number): void {
    const value = Math.round(this.#min + (degrees / 180) * (this.#max - this.#min))
    this.#pwm.write(value)
  }
}

type PWMServoDriverProps = {
  pwmPan?: number
  pwmTilt?: number
  offsetPan?: number
  offsetTilt?: number
}
export class PWMServoDriver {
  _pan
  _tilt
  _driveHandler
  _offsetPan
  _offsetTilt
  #yaw = 0
  #pitch = 0
  #rotation: Rotation = { y: 0, p: 0, r: 0 }
  #rotationResult: Maybe<Rotation> = { success: true, value: this.#rotation }

  constructor(param: PWMServoDriverProps = {}) {
    const pwmPan = param.pwmPan ?? 5
    const pwmTilt = param.pwmTilt ?? 2
    this._pan = new Servo({
      pin: pwmPan,
      min: 500,
      max: 2400,
    })
    this._tilt = new Servo({
      pin: pwmTilt,
      min: 500,
      max: 2400,
    })
    this._offsetPan = param.offsetPan ?? 0
    this._offsetTilt = param.offsetTilt ?? 0
  }

  setTorque(_torque: boolean, callback?: MotionCompletion): void {
    // We cannot change torque via Stack-chan board for now.
    // torque keeps on while 5V supplied.
    callback?.()
  }

  applyRotation(rotation: Rotation, time: MotionDurationSeconds = 0.5, callback?: MotionCompletion): void {
    trace(`applyPose: ${JSON.stringify(rotation)}\n`)
    if (this._driveHandler != null) {
      trace('clearing\n')
      Timer.clear(this._driveHandler)
      this._driveHandler = null
    }
    const startPan = this.#yaw
    const startTilt = this.#pitch
    const { y: pan, p: tilt } = rotation
    const started = Time.ticks
    const duration = motionDurationSecondsToMilliseconds(time) * 1000
    this._driveHandler = Timer.repeat(() => {
      const elapsed = Time.delta(started) * 1000
      if (elapsed >= duration) {
        Timer.clear(this._driveHandler)
        this._driveHandler = null
      }
      this.#yaw = neckTargetRad(startPan, pan, elapsed, duration)
      this.#pitch = neckTargetRad(startTilt, tilt, elapsed, duration)
      const p = (this.#yaw * 180) / Math.PI
      const t = (this.#pitch * 180) / Math.PI
      const writingPan = Math.max(Math.min(p + 90, 170), 10) + this._offsetPan
      const writingTilt = Math.max(Math.min(t + 90, 100), 65) + this._offsetTilt
      this._pan.write(writingPan)
      this._tilt.write(writingTilt)
    }, INTERVAL)
    callback?.()
  }

  getRotation(callback: MotionResultCallback<Maybe<Rotation>>): void {
    this.#rotation.y = this.#yaw
    this.#rotation.p = this.#pitch
    this.#rotation.r = 0
    callback(this.#rotationResult)
  }
}
