import type { MotionCompletion, MotionDurationSeconds, MotionResultCallback } from 'motion-controller'
import Dynamixel, { OPERATING_MODE } from 'protocols/dynamixel'
import { isCommandTimeoutReason } from 'servo-command-error'
import type { Maybe, Rotation } from 'stackchan-util'
import Timer from 'timer'

type DynamixelDriverProps = {
  panId: number
  tiltId: number
  baud: number
  commandTimeoutMs?: number
  serial?: Partial<{
    receive: number
    transmit: number
    port: number
    baud: number
  }>
}

function isTimeoutError(error: unknown): boolean {
  if (error == null) {
    return false
  }
  const message = error instanceof Error ? error.message : String(error)
  return isCommandTimeoutReason(message)
}

class PControl {
  name: string
  servo: Dynamixel
  gain: number
  saturation: number
  minCurrent: number
  goalPosition: number
  _offset: number
  _lastGoalPosition: number
  presentPosition: number
  constructor(servo: Dynamixel, gain: number, saturation: number, minCurrent: number, name = 'servo') {
    this.servo = servo
    this.gain = gain
    this.saturation = saturation
    this.minCurrent = minCurrent
    this.name = name
    this.goalPosition = 0
    this.presentPosition = 0
    this._offset = 0
    this._lastGoalPosition = 0
  }

  init(torqueEnabled: boolean, callback: MotionCompletion): void {
    this.servo.readPresentPosition((result) => {
      if (result.success && result.value > 4096) {
        this._offset = 4096
      } else if (result.success === false) {
        // During initialization a timeout is treated as an error so control() re-runs the
        // whole init sequence next cycle instead of leaving the servo half-configured.
        if (isCommandTimeoutReason(result.reason)) {
          callback(new Error(result.reason))
          return
        }
        trace(`${this.name} ... failed to read initial position for offset detection\n`)
      }
      this.goalPosition = 2048
      // Use CURRENT_BASED_POSITION mode for dynamic torque control
      this.servo.setOperatingMode(OPERATING_MODE.CURRENT_BASED_POSITION, (modeError) => {
        if (modeError != null) {
          callback(modeError)
          return
        }
        this.servo.setTorque(torqueEnabled, callback)
      })
    })
  }

  update(callback: MotionCompletion): void {
    if (this._lastGoalPosition !== this.goalPosition) {
      this.servo.setGoalPosition(this.goalPosition + this._offset, (goalError) => {
        if (goalError != null) {
          // A transient bus timeout must not stop the control loop. Skip this cycle and
          // retry next tick; keep _lastGoalPosition unchanged so the write is re-attempted.
          if (isTimeoutError(goalError)) {
            trace(`[DynamixelDriver] ${this.name} goal position timeout; skip this cycle\n`)
            callback()
            return
          }
          callback(goalError)
          return
        }
        this._lastGoalPosition = this.goalPosition
        this.#updateCurrent(callback)
      })
      return
    }

    this.#updateCurrent(callback)
  }

  readPresentPosition(callback: MotionCompletion): void {
    this.servo.readPresentPosition((result) => {
      if (result.success === false) {
        if (isCommandTimeoutReason(result.reason)) {
          trace(`[DynamixelDriver] ${this.name} present position timeout; skip this cycle\n`)
        }
        callback()
        return
      }
      this.presentPosition = result.value - this._offset
      callback()
    })
  }

  #updateCurrent(callback: MotionCompletion): void {
    this.servo.readPresentPosition((result) => {
      if (result.success === false) {
        if (isCommandTimeoutReason(result.reason)) {
          trace(`[DynamixelDriver] ${this.name} present position timeout; skip this cycle\n`)
        }
        callback()
        return
      }
      this.presentPosition = result.value - this._offset
      const position = this.presentPosition
      const positionError = Math.abs(this.goalPosition - position)
      const current = Math.min(Math.max(positionError * this.gain, this.minCurrent), this.saturation)
      this.servo.setGoalCurrent(current, (currentError) => {
        if (currentError != null) {
          if (isTimeoutError(currentError)) {
            trace(`[DynamixelDriver] ${this.name} goal current timeout; skip this cycle\n`)
            callback()
            return
          }
          callback(currentError)
          return
        }
        callback()
      })
    })
  }
}

export class DynamixelDriver {
  _pan: Dynamixel
  _tilt: Dynamixel
  _nextTimer?: ReturnType<typeof Timer.set>
  _controls: PControl[]
  _initialized: boolean
  _torque: boolean
  _running: boolean
  _attached: boolean
  _interval: number
  #rotation: Rotation = { y: 0, p: 0, r: 0 }
  #rotationResult: Maybe<Rotation> = { success: true, value: this.#rotation }

  constructor(param: DynamixelDriverProps) {
    this._pan = new Dynamixel({
      id: param.panId,
      baudrate: param.baud,
      commandTimeoutMs: param.commandTimeoutMs,
      serial: param.serial,
    })
    this._tilt = new Dynamixel({
      id: param.tiltId,
      baudrate: param.baud,
      commandTimeoutMs: param.commandTimeoutMs,
      serial: param.serial,
    })
    this._controls = [new PControl(this._pan, 1.0, 80, 40, 'pan'), new PControl(this._tilt, 4, 800, 0, 'tilt')]
    this._torque = true
    this._initialized = false
    this._running = false
    this._attached = false
    this._interval = 125
  }

  setTorque(torque: boolean, callback?: MotionCompletion): void {
    this._torque = torque
    this.#setTorqueAt(0, torque, callback)
  }

  #setTorqueAt(index: number, torque: boolean, callback?: MotionCompletion): void {
    if (index >= this._controls.length) {
      callback?.()
      return
    }
    this._controls[index].servo.setTorque(torque, (error) => {
      if (error != null) {
        callback?.(error)
        return
      }
      this.#setTorqueAt(index + 1, torque, callback)
    })
  }

  onAttached(): void {
    if (this._attached) {
      return
    }
    this._attached = true
    this._scheduleNext()
  }

  onDetached(): void {
    this._attached = false
    if (this._nextTimer) {
      Timer.clear(this._nextTimer)
      this._nextTimer = undefined
    }
  }

  control(callback?: MotionCompletion): void {
    if (this._running) {
      callback?.()
      return
    }
    this._running = true
    if (!this._initialized) {
      this.#initialize((error) => {
        if (error != null) {
          // Init failed (typically a startup bus timeout). Leave _initialized false so the
          // next control cycle retries the full init sequence instead of running update()
          // against a servo that was never configured.
          trace(`[DynamixelDriver] initialization failed: ${String(error)}; will retry\n`)
          this.#finishControl(undefined, callback)
          return
        }
        this._initialized = true
        this.#updateControlAt(0, callback)
      })
      return
    }
    this.#updateControlAt(0, callback)
  }

  #initialize(callback: MotionCompletion): void {
    this.#initializeControlAt(0, (initError) => {
      if (initError != null) {
        callback(initError)
        return
      }
      this._pan.setProfileAcceleration(20, (accelError) => {
        if (accelError != null) {
          callback(accelError)
          return
        }
        this._pan.setProfileVelocity(100, (velocityError) => {
          if (velocityError == null) {
            trace('servo initialized\n')
          }
          callback(velocityError)
        })
      })
    })
  }

  #initializeControlAt(index: number, callback: MotionCompletion): void {
    if (index >= this._controls.length) {
      callback()
      return
    }
    this._controls[index].init(this._torque, (error) => {
      if (error != null) {
        callback(error)
        return
      }
      this.#initializeControlAt(index + 1, callback)
    })
  }

  #updateControlAt(index: number, callback?: MotionCompletion): void {
    if (index >= this._controls.length) {
      this.#finishControl(undefined, callback)
      return
    }
    // TODO: use bulk write/read instruction for performance
    const step = (error?: unknown) => {
      if (error != null) {
        this.#finishControl(error, callback)
        return
      }
      this.#updateControlAt(index + 1, callback)
    }
    if (this._torque) {
      this._controls[index].update(step)
    } else {
      this._controls[index].readPresentPosition(step)
    }
  }

  #finishControl(error?: unknown, callback?: MotionCompletion): void {
    if (error != null) {
      trace(`[DynamixelDriver] control failed: ${String(error)}\n`)
    }
    this._running = false
    if (this._attached) {
      this._scheduleNext()
    }
    callback?.(error)
  }

  _scheduleNext(): void {
    if (this._nextTimer || !this._attached) {
      return
    }
    this._nextTimer = Timer.set(() => {
      this._nextTimer = undefined
      this.control()
    }, this._interval)
  }

  applyRotation(ori: Rotation, _time: MotionDurationSeconds = 0.5, callback?: MotionCompletion): void {
    const panAngle = (ori.y * 180) / Math.PI
    const tiltAngle = (ori.p * 180) / Math.PI
    this._controls[0].goalPosition = Math.floor(((panAngle + 180) * 4096) / 360)
    this._controls[1].goalPosition = Math.floor(((Math.min(Math.max(tiltAngle, -30), 10) + 180) * 4096) / 360)
    callback?.()
  }

  getRotation(callback: MotionResultCallback<Maybe<Rotation>>): void {
    const p1 = (this._controls[0].presentPosition * 360) / 4096 - 180
    const p2 = (this._controls[1].presentPosition * 360) / 4096 - 180
    this.#rotation.y = (p1 * Math.PI) / 180
    this.#rotation.p = (p2 * Math.PI) / 180
    this.#rotation.r = 0.0
    callback(this.#rotationResult)
  }
}
