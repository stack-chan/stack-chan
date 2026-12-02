import PWM from 'embedded:io/pwm'
import type { MotionCompletion, MotionDurationSeconds, MotionResultCallback } from 'motion-controller'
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
  _panRef
  _tiltRef
  _driveHandler
  #fromYaw = 0
  #fromPitch = 0
  #goalYaw = 0
  #goalPitch = 0
  #started = 0
  #durationUs = 0
  _range
  _offsetPan
  _offsetTilt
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
    this._panRef = {
      current: 0,
    }
    this._tiltRef = {
      current: 0,
    }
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
    const now = Time.ticks
    if (this._driveHandler != null) {
      this.#sample(now)
      trace('clearing\n')
      Timer.clear(this._driveHandler)
      this._driveHandler = null
    }
    this.#fromYaw = this._panRef.current
    this.#fromPitch = this._tiltRef.current
    this.#goalYaw = rotation.y
    this.#goalPitch = rotation.p
    this.#started = now
    this.#durationUs = Math.max(0, Math.round(time * 1000000))
    this._driveHandler = Timer.repeat(() => {
      if (this.#sample(Time.ticks)) {
        Timer.clear(this._driveHandler)
        this._driveHandler = null
      }
      const p = (this._panRef.current * 180) / Math.PI
      const t = (this._tiltRef.current * 180) / Math.PI
      const writingPan = Math.max(Math.min(p + 90, 170), 10) + this._offsetPan
      const writingTilt = Math.max(Math.min(t + 90, 100), 65) + this._offsetTilt
      this._pan.write(writingPan)
      this._tilt.write(writingTilt)
    }, INTERVAL)
    callback?.()
  }

  #sample(now: number): boolean {
    const elapsedUs = Time.delta(this.#started, now) * 1000
    this._panRef.current = neckTargetRad(this.#fromYaw, this.#goalYaw, elapsedUs, this.#durationUs)
    this._tiltRef.current = neckTargetRad(this.#fromPitch, this.#goalPitch, elapsedUs, this.#durationUs)
    return elapsedUs >= this.#durationUs
  }

  getRotation(callback: MotionResultCallback<Maybe<Rotation>>): void {
    this.#rotation.y = this._panRef.current
    this.#rotation.p = this._tiltRef.current
    this.#rotation.r = 0.0
    callback(this.#rotationResult)
  }
}
