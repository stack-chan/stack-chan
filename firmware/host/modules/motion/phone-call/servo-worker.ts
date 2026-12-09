import { M5StackChanServoDriver } from 'm5stackchan-servo-driver'
import type { MotionCompletion } from 'motion-controller'
import { startMotionControl } from 'stackchan/servo-worker-motion'
import Time from 'time'
import Timer from 'timer'
import type { Self } from 'worker'
import type { ServoReply, ServoRequest } from './servo-worker-proxy'

declare const self: Self

const silenceMs = 300
let driver: M5StackChanServoDriver
const readIMUYawSpeed = native('xs_phone_read_yaw_imu_speed') as () => number | undefined
let closeMotionControl: (() => Promise<void>) | undefined
let initError: string | undefined
let watchdog: Timer | undefined
let expired = false
let receivedAt: number | undefined
let braking: Promise<void> | undefined
let brakeError: unknown
let powerRequest = 0
const pendingPower = new Map<number, (enabled: boolean) => void>()

function post(reply: ServoReply) {
  self.postMessage(reply)
}

function setPower(enabled: boolean) {
  return new Promise<boolean>((resolve) => {
    const id = ++powerRequest
    pendingPower.set(id, resolve)
    post({ kind: 'power', id, enabled })
  })
}

function clearWatchdog() {
  if (watchdog !== undefined) Timer.clear(watchdog)
  watchdog = undefined
  receivedAt = undefined
}

function brake() {
  expired = true
  const age = receivedAt === undefined ? silenceMs : Time.delta(receivedAt, Time.ticks)
  clearWatchdog()
  trace(`[servo-worker] yaw watchdog at ${age} ms\n`)
  braking = new Promise<void>((resolve) => {
    driver.writeYawPWM(0, (error) => {
      if (error == null) {
        trace('[servo-worker] yaw watchdog zero verified\n')
        resolve()
      } else {
        driver.restoreYawPWM((failure) => {
          brakeError = failure
          if (failure) trace(`[servo-worker] yaw watchdog restore failed: ${String(failure)}\n`)
          resolve()
        })
      }
    })
  })
}

function renew(at: number) {
  if (expired) return
  const age = Time.delta(at, Time.ticks)
  if (age >= silenceMs) return
  clearWatchdog()
  receivedAt = at
  watchdog = Timer.set(brake, silenceMs - age)
}

self.onmessage = (message: ServoRequest) => {
  if (message.kind === 'attach') {
    try {
      driver = new M5StackChanServoDriver(message.options, setPower)
      driver.onAttached(true)
      trace('[servo-worker] owns servo UART\n')
    } catch (error) {
      initError = String(error)
      trace(`[servo-worker] init failed: ${initError}\n`)
    }
    return
  }
  if (message.kind === 'power-result') {
    const complete = pendingPower.get(message.id)
    pendingPower.delete(message.id)
    complete?.(message.enabled)
    return
  }
  if (message.kind === 'renew') {
    renew(message.receivedAt)
    return
  }
  const { id, command, args } = message
  const done: MotionCompletion = (cause) =>
    post({ kind: 'reply', id, ...(cause == null ? {} : { error: String(cause) }) })
  if (initError || !driver) return done(initError ?? 'Servo worker unavailable')
  const result = (value: unknown) => post({ kind: 'reply', id, result: value })
  const release = (complete: MotionCompletion) => {
    clearWatchdog()
    const pending = braking
    if (pending) {
      void pending.then(() => {
        braking = undefined
        complete(brakeError)
      })
    } else complete()
  }

  try {
    switch (command) {
      case 'getRotation':
      case 'readYaw':
      case 'readYawSpeed':
      case 'readPitch':
        driver[command](result)
        break
      case 'setTorque':
        driver.setTorque(args[0] as boolean, done)
        break
      case 'applyRotation':
        driver.applyRotation(args[0] as Parameters<typeof driver.applyRotation>[0], args[1] as number, done)
        break
      case 'applyPitch':
        driver.applyPitch(args[0] as number, args[1] as number, done)
        break
      case 'acquireYawPWM':
        driver[command](done)
        break
      case 'prepareYawPWM':
        driver.prepareYawPWM((error) => {
          if (error == null) closeMotionControl ??= startMotionControl(driver, readIMUYawSpeed)
          done(error)
        })
        break
      case 'restoreYawPWM': {
        const draining = closeMotionControl?.() ?? Promise.resolve()
        closeMotionControl = undefined
        void draining.then(
          () =>
            release(() =>
              driver.restoreYawPWM((error) => {
                expired = false
                brakeError = undefined
                done(error)
              }),
            ),
          done,
        )
        break
      }
      case 'writeYawPWM': {
        const velocity = args[0] as number
        if (velocity !== 0) {
          if (expired || receivedAt === undefined || Time.delta(receivedAt, Time.ticks) >= silenceMs)
            done('Yaw command expired')
          else driver.writeYawPWM(velocity, done)
        } else {
          release((error) => {
            if (error) return done(error)
            brakeError = undefined
            if (expired) {
              expired = false
              done()
            } else driver.writeYawPWM(0, done)
          })
        }
        break
      }
    }
  } catch (error) {
    done(error)
  }
}
