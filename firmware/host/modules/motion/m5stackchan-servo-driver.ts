import {
  angleToRawPosition,
  createM5StackChanServoConfig,
  type M5StackChanServoConfig,
  RAD_TO_01_DEGREE,
  rawPositionToAngle,
  rotationToM5StackChanServoAngles,
  SCS_STEPS_PER_01_DEGREE,
} from 'm5stackchan-servo'
import config from 'mc/config'
import Modules from 'modules'
import {
  type MotionCompletion,
  type MotionDurationSeconds,
  type MotionResultCallback,
  motionDurationSecondsToMilliseconds,
} from 'motion-controller'
import Preference from 'preference'
import SCServo from 'protocols/scservo'
import { type PY32IOExpander, tryGetSharedPY32IOExpander } from 'py32-io-expander'
import type { Maybe, Rotation } from 'stackchan-util'
import Time from 'time'
import Timer from 'timer'

export type M5StackChanServoDriverProps = Partial<{
  panId: number
  tiltId: number
  yawZeroPosition: number
  pitchZeroPosition: number
  config: Partial<{
    serial: Partial<M5StackChanServoConfig['serial']>
    yaw: Partial<M5StackChanServoConfig['yaw']>
    pitch: Partial<M5StackChanServoConfig['pitch']>
  }>
  serial: Partial<M5StackChanServoConfig['serial']>
  servoPower: {
    type?: 'py32' | 'none'
    pin?: number
    address?: number
  }
}>

export class M5StackChanServoDriver {
  #verified?: typeof import('./phone-call/verified-motion').setVerifiedPosition
  readYaw?: (done: MotionResultCallback<Maybe<number>>) => void
  readYawSpeed?: (done: MotionResultCallback<Maybe<number>>) => void
  readPitch?: (done: MotionResultCallback<Maybe<number>>) => void
  acquireYawPWM?: (done: MotionCompletion) => void
  #pwm?: import('./phone-call/yaw-pwm').YawPWM
  #bootRecovery?: Promise<void>
  prepareYawPWM?: (done: MotionCompletion) => void
  restoreYawPWM?: (done: MotionCompletion) => void
  writeYawPWM?: (velocity: number, done: MotionCompletion, current?: () => boolean) => void
  applyPitch?: (
    pitch: number,
    time: MotionDurationSeconds,
    done: MotionCompletion,
    options?: import('./phone-call/verified-motion').VerifiedPositionOptions,
  ) => void
  #attached = false
  #feedbackAt?: number
  #positionTorque = false
  #pan: SCServo
  #tilt: SCServo
  #config: M5StackChanServoConfig
  #rotation: Rotation = { y: 0, p: 0, r: 0 }
  #rotationResult: Maybe<Rotation> = { success: true, value: this.#rotation }
  #rotationErrorResult: { success: false; reason?: string } = { success: false }
  #servoPower?: {
    setEnabled: (enabled: boolean) => boolean | Promise<boolean>
  }

  constructor(param: M5StackChanServoDriverProps = {}, remotePower?: (enabled: boolean) => Promise<boolean>) {
    this.#config = createM5StackChanServoConfig({
      serial: {
        ...param.config?.serial,
        ...param.serial,
      },
      yaw: {
        ...param.config?.yaw,
        ...(param.panId !== undefined ? { id: param.panId } : {}),
        ...(param.yawZeroPosition !== undefined ? { zeroPosition: param.yawZeroPosition } : {}),
      },
      pitch: {
        ...param.config?.pitch,
        ...(param.tiltId !== undefined ? { id: param.tiltId } : {}),
        ...(param.pitchZeroPosition !== undefined ? { zeroPosition: param.pitchZeroPosition } : {}),
      },
    })
    const guardedReads = config.phoneCallVerifiedMotion === true
    if (guardedReads)
      this.#verified = (
        Modules.importNow('stackchan/phone-verified-motion', true) as typeof import('./phone-call/verified-motion')
      ).setVerifiedPosition
    this.#pan = new SCServo({
      id: this.#config.yaw.id,
      serial: this.#config.serial,
      awaitWriteResponse: true,
      guardedReads,
    })
    this.#tilt = new SCServo({
      id: this.#config.pitch.id,
      serial: this.#config.serial,
      awaitWriteResponse: true,
      guardedReads,
    })
    if (guardedReads)
      this.readYaw = (done) => {
        this.#feedbackAt = undefined
        this.#pan.readRawPosition((sample) => {
          if (sample.success === false) {
            done(sample)
            return
          }
          const axis = this.#config.yaw
          const { position, issuedAt } = sample.value
          if (
            position < angleToRawPosition(axis.angleLimit.min, axis) ||
            position > angleToRawPosition(axis.angleLimit.max, axis)
          ) {
            done({ success: false, reason: 'Encoder outside configured travel' })
            return
          }
          this.#feedbackAt = issuedAt
          this.#rotation.y = rawPositionToAngle(position, axis) / RAD_TO_01_DEGREE
          done({ success: true, value: this.#rotation.y })
        })
      }
    if (guardedReads) {
      const { YawPWM } = Modules.importNow('stackchan/yaw-pwm', true) as typeof import('./phone-call/yaw-pwm')
      const key = 'yaw' + this.#pan.id
      this.#pwm = new YawPWM({
        read: (address, length) => this.#pan.readYawRegister(address, length),
        write: (address, values) => this.#pan.writeYawRegister(address, values),
        resetPower: param.servoPower?.type === 'none' ? undefined : () => this.#resetServoPower(),
        cutPower: async () => {
          if (!(await this.#servoPower?.setEnabled(false))) throw new Error('Servo power off unconfirmed')
        },
        load: () => Preference.get('phone-pwm', key),
        save: (value) => Preference.set('phone-pwm', key, value),
        clear: () => Preference.delete('phone-pwm', key),
        log: (message) => trace(`[yaw-pwm] ${message}\n`),
      })
      this.acquireYawPWM = (done) => {
        this.#positionTorque = false
        this.#feedbackAt = undefined
        const ready = () => SCServo.setPairTorque(this.#pan, this.#tilt, false, true, done)
        if (this.#pwm.pending || this.#bootRecovery) {
          this.#bootRecovery = undefined
          this.#pwm.stop().then(ready, done)
        } else ready()
      }
      this.readYawSpeed = (done) => {
        const issuedAt = Time.ticks
        this.#feedbackAt = undefined
        this.#pan.readYawRegister(58, 2).then(
          ([hi, lo]) => {
            this.#feedbackAt = issuedAt
            const raw = (hi << 8) | lo
            const speed = (raw & 0x7fff) / SCS_STEPS_PER_01_DEGREE / RAD_TO_01_DEGREE
            done({ success: true, value: raw & 0x8000 ? -speed : speed })
          },
          (error) => done({ success: false, reason: String(error) }),
        )
      }
      this.readPitch = (done) => {
        this.#tilt.readRawPosition((sample) => {
          if (sample.success === false) return done(sample)
          if (!this.#validPosition(sample.value.position, this.#config.pitch))
            return done({ success: false, reason: 'Pitch encoder outside configured travel' })
          this.#rotation.p = -rawPositionToAngle(sample.value.position, this.#config.pitch) / RAD_TO_01_DEGREE
          done({ success: true, value: this.#rotation.p })
        })
      }
      this.applyPitch = (pitch, time, done, options) => {
        if (!Number.isFinite(pitch)) return done(new Error('Invalid pitch angle'))
        const before = { ...this.#rotation }
        const target = { ...before, p: pitch }
        const raw = angleToRawPosition(rotationToM5StackChanServoAngles(target).pitch, this.#config.pitch)
        this.#verified(
          this.#pan,
          this.#tilt,
          undefined,
          raw,
          motionDurationSecondsToMilliseconds(time),
          before,
          target,
          (callback) =>
            this.readPitch((sample) =>
              callback(sample.success === false ? sample : { success: true, value: { ...before, p: sample.value } }),
            ),
          done,
          options,
        )
      }
      this.prepareYawPWM = (done) => {
        this.#positionTorque = false
        this.#pwm.prepare().then(() => done(), done)
      }
      this.restoreYawPWM = (done) => {
        if (this.#pwm.pending) this.#pwm.stop().then(() => done(), done)
        else done()
      }
      this.writeYawPWM = (velocity, done, current) => {
        if (!Number.isFinite(velocity) || Math.abs(velocity) > 1) return done(new Error('Invalid yaw velocity'))
        const at = this.#feedbackAt
        this.#pwm
          .write(
            Math.round(-velocity * (velocity < 0 ? 120 : 124)),
            () => at !== undefined && Time.delta(at, Time.ticks) < 300 && (current?.() ?? true),
          )
          .then(() => done(), done)
      }
    }
    if (param.servoPower?.type !== 'none') {
      this.#servoPower = remotePower
        ? { setEnabled: remotePower }
        : new PY32ServoPower(param.servoPower?.pin ?? 0, param.servoPower?.address)
    }
  }

  onAttached(powerAlreadyOn = false) {
    this.#attached = true
    if (!powerAlreadyOn && this.#servoPower) void this.#servoPower.setEnabled(true)
    if (this.#pwm?.pending) {
      this.#bootRecovery = this.#pwm.stop()
      void this.#bootRecovery.catch(() => trace('[yaw-pwm] boot recovery pending\n'))
    }
  }

  onDetached() {
    this.#attached = false
    if (this.#servoPower) void this.#servoPower.setEnabled(false)
  }

  async #resetServoPower() {
    this.#feedbackAt = undefined
    await SCServo.withBusIdle(async () => {
      if (!this.#attached || !(await this.#servoPower?.setEnabled(false)))
        throw new Error('Servo power off unconfirmed')
      await new Promise<void>((resolve) => Timer.set(() => resolve(), 250))
      if (!this.#attached || !(await this.#servoPower.setEnabled(true))) throw new Error('Servo power on unconfirmed')
      await new Promise<void>((resolve) => Timer.set(() => resolve(), 1500))
      if (!this.#attached) throw new Error('Servo detached during recovery')
    })
    try {
      await new Promise<void>((resolve, reject) =>
        SCServo.setPairTorque(this.#pan, this.#tilt, false, false, (error) =>
          error == null ? resolve() : reject(error),
        ),
      )
    } catch (error) {
      await this.#servoPower?.setEnabled(false)
      throw error
    }
  }

  setTorque(torque: boolean, callback?: MotionCompletion): void {
    if (this.#verified) {
      const setPair = (enabled: boolean, done?: MotionCompletion) =>
        SCServo.setPairTorque(this.#pan, this.#tilt, enabled, enabled, done)
      if (!torque) this.#positionTorque = false
      const configure = () => {
        if (!torque || this.#positionTorque) {
          setPair(torque, callback)
          return
        }
        this.#pan
          .readYawRegister(56, 2)
          .then(async (position) => {
            const raw = (position[0] << 8) | position[1]
            if (!this.#validPosition(raw, this.#config.yaw))
              throw new Error('Yaw position unavailable for torque enable')
            await this.#pan.writeYawRegister(42, position)
            const goal = await this.#pan.readYawRegister(42, 2)
            if (goal[0] !== position[0] || goal[1] !== position[1]) throw new Error('Yaw position goal unconfirmed')
            setPair(true, (error) => {
              this.#positionTorque = error == null
              callback?.(error)
            })
          })
          .catch((error) => callback?.(error))
      }
      if (this.#pwm?.pending || this.#bootRecovery) {
        this.#bootRecovery = undefined
        this.#pwm.stop().then(configure, (error) => setPair(false, () => callback?.(error)))
      } else configure()
      return
    }
    this.#pan.setTorque(torque, (panError) => {
      if (panError != null) {
        callback?.(panError)
        return
      }
      this.#tilt.setTorque(torque, callback)
    })
  }

  applyRotation(ori: Rotation, time: MotionDurationSeconds = 0.5, callback?: MotionCompletion): void {
    const angles = rotationToM5StackChanServoAngles(ori)
    const panRawPosition = angleToRawPosition(angles.yaw, this.#config.yaw)
    const tiltRawPosition = angleToRawPosition(angles.pitch, this.#config.pitch)
    if (this.#verified) {
      if (!this.#positionTorque || this.#pwm?.pending) {
        callback?.(new Error('Yaw position control unavailable'))
        return
      }
      this.#verified(
        this.#pan,
        this.#tilt,
        panRawPosition,
        tiltRawPosition,
        motionDurationSecondsToMilliseconds(time),
        { ...this.#rotation },
        { ...ori },
        (done) => this.getRotation(done),
        callback,
      )
      return
    }
    if (time === 0) {
      this.#pan.setRawPosition(panRawPosition, (panError) => {
        if (panError != null) {
          callback?.(panError)
          return
        }
        this.#tilt.setRawPosition(tiltRawPosition, callback)
      })
    } else {
      const goalTimeMilliseconds = motionDurationSecondsToMilliseconds(time)
      this.#pan.setRawPositionInTime(panRawPosition, goalTimeMilliseconds, (panError) => {
        if (panError != null) {
          callback?.(panError)
          return
        }
        this.#tilt.setRawPositionInTime(tiltRawPosition, goalTimeMilliseconds, callback)
      })
    }
  }

  getRotation(callback: MotionResultCallback<Maybe<Rotation>>): void {
    this.#pan.readRawPosition((panStatus) => {
      if (panStatus.success === false) {
        this.#returnRotationError(callback, panStatus.reason)
        return
      }
      this.#tilt.readRawPosition((tiltStatus) => {
        if (tiltStatus.success === false) {
          this.#returnRotationError(callback, tiltStatus.reason)
          return
        }
        if (this.#verified) {
          if (
            !this.#validPosition(panStatus.value.position, this.#config.yaw) ||
            !this.#validPosition(tiltStatus.value.position, this.#config.pitch)
          ) {
            this.#returnRotationError(callback, 'Encoder outside configured travel')
            return
          }
        }
        const yawAngle = rawPositionToAngle(panStatus.value.position, this.#config.yaw)
        const pitchAngle = rawPositionToAngle(tiltStatus.value.position, this.#config.pitch)
        this.#rotation.y = yawAngle / RAD_TO_01_DEGREE
        this.#rotation.p = -(pitchAngle / RAD_TO_01_DEGREE)
        this.#rotation.r = 0.0
        callback(this.#rotationResult)
      })
    })
  }

  #validPosition(raw: number, axis: M5StackChanServoConfig['yaw']) {
    return raw >= angleToRawPosition(axis.angleLimit.min, axis) && raw <= angleToRawPosition(axis.angleLimit.max, axis)
  }

  #returnRotationError(callback: MotionResultCallback<Maybe<Rotation>>, reason?: string): void {
    this.#rotationErrorResult.reason = reason
    callback(this.#rotationErrorResult)
  }
}

export class PY32ServoPower {
  #pin: number
  #expander?: PY32IOExpander

  constructor(pin: number, address?: number) {
    this.#pin = pin
    const expander = tryGetSharedPY32IOExpander(address === undefined ? undefined : { address }, (error) => {
      trace(`[m5stackchan-servo] PY32 servo power init failed: ${error}\n`)
    })
    if (!expander) return
    this.#expander = expander
    expander.setDirection(this.#pin, true)
    expander.setPullMode(this.#pin, true)
    trace(`[m5stackchan-servo] configured PY32 servo power pin ${this.#pin}\n`)
  }

  setEnabled(enabled: boolean) {
    const expander = this.#expander
    if (!expander) return false
    expander.digitalWrite(this.#pin, enabled)
    const actual = expander.getWriteValue(this.#pin)
    trace(`[m5stackchan-servo] servo power ${enabled ? 'on' : 'off'} (${actual})\n`)
    return actual === enabled
  }
}
