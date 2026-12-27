export type TouchPanelSample = number[]

export type TouchPanelGestureType = 'press' | 'release' | 'forwardSwipe' | 'backwardSwipe'

export type TouchPanelTap = {
  durationMs: number
  maxMovement: number
  position: number
}

export type TouchPanelGesture = {
  type: TouchPanelGestureType
  sample: TouchPanelSample
  ticks: number
  tap?: TouchPanelTap
}

export type TouchPanelGestureRecognizerOptions = {
  touchThreshold?: number
  swipeThreshold?: number
  tapMaxDuration?: number
  tapMaxMovement?: number
}

const TouchState = Object.freeze({
  IDLE: 0,
  TOUCHED: 1,
  SWIPING: 2,
} as const)

type TouchState = (typeof TouchState)[keyof typeof TouchState]

export class GestureRecognizer {
  #state: TouchState = TouchState.IDLE
  #initialPosition = 0
  #initialTicks = 0
  #maxMovement = 0
  #tapDurationMs = -1
  #touchThreshold: number
  #swipeThreshold: number
  #tapMaxDuration: number
  #tapMaxMovement: number

  constructor(options: TouchPanelGestureRecognizerOptions = {}) {
    this.#touchThreshold = options.touchThreshold ?? 1
    this.#swipeThreshold = options.swipeThreshold ?? 60
    this.#tapMaxDuration = options.tapMaxDuration ?? 300
    this.#tapMaxMovement = options.tapMaxMovement ?? 15
  }

  reset(): void {
    this.#state = TouchState.IDLE
    this.#initialPosition = 0
    this.#initialTicks = 0
    this.#maxMovement = 0
  }

  update(sample: TouchPanelSample, ticks: number): TouchPanelGesture | undefined {
    const type = this.#advance(this.getPosition(sample), sampleIntensity(sample), ticks)
    if (!type) return undefined
    const tap = this.#tap()
    return { type, sample: [...sample], ticks, ...(tap ? { tap } : {}) }
  }

  dispatch(
    sample: TouchPanelSample,
    ticks: number,
    notify: (
      type: TouchPanelGestureType,
      position: number,
      intensity: number,
      ticks: number,
      tap?: TouchPanelTap,
    ) => void,
  ): void {
    const position = this.getPosition(sample)
    const intensity = sampleIntensity(sample)
    const type = this.#advance(position, intensity, ticks)
    if (type) notify(type, position, intensity, ticks, this.#tap())
  }

  #advance(position: number, intensity: number, ticks: number): TouchPanelGestureType | undefined {
    const touched = intensity >= this.#touchThreshold
    this.#tapDurationMs = -1
    switch (this.#state) {
      case TouchState.IDLE:
        if (touched) {
          this.#state = TouchState.TOUCHED
          this.#initialPosition = position
          this.#initialTicks = ticks
          this.#maxMovement = 0
          return 'press'
        }
        break

      case TouchState.TOUCHED:
        if (!touched) {
          this.#state = TouchState.IDLE
          const durationMs = Math.max(0, ticks - this.#initialTicks)
          if (durationMs <= this.#tapMaxDuration && this.#maxMovement <= this.#tapMaxMovement) {
            this.#tapDurationMs = durationMs
          }
          return 'release'
        }

        {
          const delta = position - this.#initialPosition
          this.#maxMovement = Math.max(this.#maxMovement, Math.abs(delta))
          if (delta > this.#swipeThreshold) {
            this.#state = TouchState.SWIPING
            return 'forwardSwipe'
          }
          if (delta < -this.#swipeThreshold) {
            this.#state = TouchState.SWIPING
            return 'backwardSwipe'
          }
        }
        break

      case TouchState.SWIPING:
        if (!touched) {
          this.#state = TouchState.IDLE
          return 'release'
        }
        break
    }

    return undefined
  }

  getPosition(sample: TouchPanelSample): number {
    const left = sample[0] ?? 0
    const center = sample[1] ?? 0
    const right = sample[2] ?? 0
    const total = left + center + right
    if (total === 0) return 0

    return Math.trunc((left * -100 + center * 0 + right * 100) / total)
  }

  #tap(): TouchPanelTap | undefined {
    if (this.#tapDurationMs < 0) return undefined
    return { durationMs: this.#tapDurationMs, maxMovement: this.#maxMovement, position: this.#initialPosition }
  }
}

function sampleIntensity(sample: TouchPanelSample): number {
  return Math.max(sample[0] ?? 0, sample[1] ?? 0, sample[2] ?? 0)
}
