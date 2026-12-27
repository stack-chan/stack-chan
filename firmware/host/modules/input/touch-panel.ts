import { createTouchPanelInputEvent, type TouchPanelInputEvent } from 'input-event'
import Time from 'time'
import Timer from 'timer'
import {
  GestureRecognizer,
  type TouchPanelGesture,
  type TouchPanelGestureRecognizerOptions,
  type TouchPanelGestureType,
  type TouchPanelSample,
  type TouchPanelTap,
} from 'touch-panel-gesture'

type TouchPanelDriver = {
  sample: (points?: TouchPanelSample) => TouchPanelSample
  readGesture?: () => Pick<TouchPanelGesture, 'type' | 'tap'> | undefined
  configure?: (options: unknown) => void
  close?: () => void
}

type TouchPanelConstructor = new (options: unknown) => TouchPanelDriver

type TouchPanelOptions = TouchPanelGestureRecognizerOptions & {
  interval?: number
  channels?: number
  sensitivityType?: number
  sensitivityLevel?: number
}

export default class TouchPanel {
  #driver: TouchPanelDriver
  #timer: ReturnType<typeof Timer.repeat> | undefined
  #recognizer: GestureRecognizer
  #interval: number
  #listeners = new Set<(event: TouchPanelInputEvent) => void>()
  #sampleErrorReported = false
  #lastSample: TouchPanelSample = []
  #sampleBuffer: TouchPanelSample = []
  #publishedBuffer: TouchPanelSample = []
  #snapshot: readonly number[] | undefined
  onEvent?: (event: TouchPanelInputEvent) => void

  constructor(TouchPanelConstructor: TouchPanelConstructor, options: TouchPanelOptions = {}) {
    trace('[TouchPanel] constructor: instantiating\n')
    this.#recognizer = new GestureRecognizer(options)
    const driverOptions = {
      channels: options.channels ?? 3,
      ...(options.sensitivityType !== undefined && { sensitivityType: options.sensitivityType }),
      sensitivityLevel: options.sensitivityLevel ?? 3,
    }
    this.#driver = new TouchPanelConstructor(driverOptions)
    this.#interval = options.interval ?? 50
  }

  #sample(): TouchPanelSample {
    const sample = this.#driver.sample(this.#sampleBuffer)
    if (sample === this.#sampleBuffer) {
      const previous = this.#publishedBuffer
      this.#publishedBuffer = this.#sampleBuffer
      this.#sampleBuffer = previous
    }
    this.#snapshot = undefined
    this.#lastSample = sample
    return sample
  }

  configure(options: TouchPanelOptions): void {
    if (options.interval !== undefined) {
      this.#interval = options.interval
      if (this.#timer) {
        this.stop()
        this.start()
      }
    }
    this.#driver.configure?.(options)
  }

  get sample(): readonly number[] {
    if (this.#lastSample !== this.#publishedBuffer) return this.#lastSample
    this.#snapshot ??= Object.freeze(this.#lastSample.slice())
    return this.#snapshot
  }

  subscribe(listener: (event: TouchPanelInputEvent) => void): () => void {
    this.#listeners.add(listener)
    return () => this.#listeners.delete(listener)
  }

  start(): void {
    if (this.#timer) return
    trace(`[TouchPanel] start interval=${this.#interval}ms\n`)
    this.#timer = Timer.repeat(() => {
      const ticks = Time.ticks
      let sample: TouchPanelSample
      try {
        sample = this.#sample()
        this.#sampleErrorReported = false
      } catch (error) {
        if (!this.#sampleErrorReported) {
          trace(`[TouchPanel] sample error ${errorMessage(error)}\n`)
          this.#sampleErrorReported = true
        }
        return
      }

      const simulated = this.#driver.readGesture?.()
      if (simulated) {
        this.#emit(createTouchPanelInputEvent(simulated.type, 0.5, 1, ticks ?? Date.now(), simulated.tap))
        return
      }
      this.#recognizer.dispatch(sample, ticks, this.#emitGesture)
    }, this.#interval)
  }

  stop(): void {
    if (this.#timer) {
      trace('[TouchPanel] stop\n')
      Timer.clear(this.#timer)
      this.#timer = undefined
    }
  }

  close(): void {
    this.stop()
    this.#listeners.clear()
    this.#driver.close?.()
  }

  #emitGesture = (
    type: TouchPanelGestureType,
    position: number,
    intensity: number,
    ticks: number,
    tap?: TouchPanelTap,
  ): void => {
    this.#emit(createTouchPanelInputEvent(type, position, intensity, ticks, tap))
  }

  #emit(event: TouchPanelInputEvent): void {
    const listeners = this.onEvent ? [this.onEvent, ...this.#listeners] : [...this.#listeners]
    for (const listener of listeners) {
      try {
        listener(event)
      } catch (error) {
        trace(`[TouchPanel] listener error ${errorMessage(error)}\n`)
      }
    }
  }
}

export {
  GestureRecognizer,
  type TouchPanelGesture,
  type TouchPanelGestureType,
  type TouchPanelSample,
  type TouchPanelTap,
}

function errorMessage(error: unknown): string {
  if (error && typeof error === 'object' && 'message' in error) {
    return String((error as { message: unknown }).message)
  }
  return String(error)
}
