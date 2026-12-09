import {
  type IMUSample,
  type IMUVector3,
  MotionRecognizer,
  type MotionRecognizerOptions,
  type MotionType,
} from 'imu-motion'
import { createIMUInputEvent, type IMUInputEvent } from 'input-event'
import Time from 'time'
import Timer from 'timer'

export type IMUOptions = MotionRecognizerOptions & {
  interval?: number
}

type IMUDriver = {
  sample: () => IMUSample
  readMotion?: () => MotionType | undefined
  configure?: (options: unknown) => void
  close?: () => void
}

type IMUConstructor = new (options: unknown) => IMUDriver

export default class IMU {
  #driver: IMUDriver
  #timer: Timer | undefined
  #recognizer: MotionRecognizer
  #interval: number
  #lastSample: IMUSample = {}
  #sampleErrorReported = false
  #started = false
  #listeners = new Set<(event: IMUInputEvent) => void>()
  onEvent?: (event: IMUInputEvent) => void

  constructor(IMUConstructor: IMUConstructor, options: IMUOptions = {}) {
    this.#recognizer = new MotionRecognizer(options)
    this.#driver = new IMUConstructor({})
    this.#interval = options.interval ?? 100
    this.#driver.configure?.({ order: 'zxy' })
  }

  #sample(): IMUSample {
    this.#lastSample = this.#driver.sample()
    return copySample(this.#lastSample)
  }

  readVerticalAngularSpeed(): number | undefined {
    const { accelerometer: gravity, gyroscope } = this.#sample()
    if (!gravity || !gyroscope) return
    const magnitude = Math.hypot(gravity.x, gravity.y, gravity.z)
    if (magnitude > 0)
      return Math.abs((gravity.x * gyroscope.x + gravity.y * gyroscope.y + gravity.z * gyroscope.z) / magnitude)
  }

  subscribe(listener: (event: IMUInputEvent) => void): () => void {
    this.#listeners.add(listener)
    this.#startPolling()
    return () => {
      this.#listeners.delete(listener)
      if (!this.#started && this.#listeners.size === 0) this.#stopPolling()
    }
  }

  start(): void {
    this.#started = true
    this.#startPolling()
  }

  #startPolling(): void {
    if (this.#timer) return
    this.#timer = Timer.repeat(() => {
      const ticks = Time.ticks
      let sample: IMUSample
      try {
        sample = this.#sample()
        this.#sampleErrorReported = false
      } catch (error) {
        // Transient I2C read failures (e.g. bus contention while the camera SCCB is active)
        // must not tear down the polling timer; skip this tick and keep going.
        if (!this.#sampleErrorReported) {
          trace(`[IMU] sample error ${errorMessage(error)}\n`)
          this.#sampleErrorReported = true
        }
        return
      }
      const motion = this.#driver.readMotion?.() ?? this.#recognizer.update(sample, ticks)?.type
      if (!motion) return
      const event = createIMUInputEvent(motion, ticks ?? Date.now())
      if (this.onEvent) {
        try {
          this.onEvent(event)
        } catch (error) {
          trace(`[IMU] listener error ${errorMessage(error)}\n`)
        }
      }
      for (const listener of Array.from(this.#listeners)) {
        if (!this.#listeners.has(listener)) continue
        try {
          listener(event)
        } catch (error) {
          trace(`[IMU] listener error ${errorMessage(error)}\n`)
        }
      }
    }, this.#interval)
  }

  stop(): void {
    this.#started = false
    if (this.#listeners.size === 0) this.#stopPolling()
  }

  #stopPolling(): void {
    if (this.#timer) {
      Timer.clear(this.#timer)
      this.#timer = undefined
    }
  }

  close(): void {
    this.#listeners.clear()
    this.stop()
    this.#driver.close?.()
  }
}

function copySample(sample: IMUSample): IMUSample {
  return {
    ...(sample.accelerometer && { accelerometer: { ...sample.accelerometer } }),
    ...(sample.gyroscope && { gyroscope: { ...sample.gyroscope } }),
  }
}

function errorMessage(error: unknown): string {
  if (error && typeof error === 'object' && 'message' in error) {
    return String((error as { message: unknown }).message)
  }
  return String(error)
}

export { type IMUSample, type IMUVector3, MotionRecognizer, type MotionType }
