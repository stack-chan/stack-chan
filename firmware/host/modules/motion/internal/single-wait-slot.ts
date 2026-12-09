export type TimerHandle = unknown
export type SetTimer = (handler: () => void, timeout: number) => TimerHandle
export type ClearTimer = (handle: TimerHandle) => void
export type WaitSlotCallback<T> = (value: T) => void

export default class SingleWaitSlot<T> {
  #setTimer: SetTimer
  #drainPending?: () => void
  #clearTimer: ClearTimer
  #callback: WaitSlotCallback<T> | null = null
  #timerHandle: TimerHandle | null = null

  constructor(setTimer: SetTimer, clearTimer: ClearTimer, drainPending?: () => void) {
    this.#setTimer = setTimer
    this.#clearTimer = clearTimer
    this.#drainPending = drainPending
  }

  get isWaiting(): boolean {
    return this.#callback != null
  }

  wait(timeout: number, callback: WaitSlotCallback<T>, onTimeout?: () => void): boolean {
    if (this.#callback != null) {
      return false
    }
    this.#callback = callback
    const handle = this.#setTimer(() => {
      if (this.#timerHandle !== handle) return
      this.#timerHandle = null
      this.#drainPending?.()
      if (this.#callback !== callback || this.#timerHandle !== null) return
      this.#callback = null
      onTimeout?.()
    }, timeout)
    this.#timerHandle = handle
    return true
  }

  resolve(value: T): void {
    if (this.#callback == null) {
      return
    }
    if (this.#timerHandle != null) {
      this.#clearTimer(this.#timerHandle)
      this.#timerHandle = null
    }
    const callback = this.#callback
    this.#callback = null
    callback(value)
  }
}
