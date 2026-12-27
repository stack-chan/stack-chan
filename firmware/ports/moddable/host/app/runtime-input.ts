import type { Button } from 'capabilities'
import type IMU from 'imu'
import { type ButtonInputEvent, createButtonInputEvent } from 'input-event'
import Time from 'time'
import type Touch from 'touch'
import type TouchPanel from 'touch-panel'

type ButtonName = 'a' | 'b' | 'c' | 'power'

type RawButton = {
  read: () => number
  onChanged: (this: RawButton) => void
}

export type RuntimeInputConstructorParam = {
  button?: Partial<Record<ButtonName, RawButton>>
  touch?: Touch
  touchPanel?: TouchPanel
  imu?: IMU
}

export class StackchanRuntimeInput {
  #button: ReturnType<typeof createButtonInputs>
  #imu: IMU | undefined
  #touch: Touch | undefined
  #touchPanel: TouchPanel | undefined

  constructor(params: RuntimeInputConstructorParam) {
    this.#button = createButtonInputs(params.button)
    this.#touch = params.touch
    this.#touchPanel = params.touchPanel
    this.#touchPanel?.start()
    this.#imu = params.imu
  }

  get button() {
    return this.#button?.inputs
  }

  get touch() {
    return this.#touch
  }

  get touchPanel(): TouchPanel | undefined {
    return this.#touchPanel
  }

  get imu(): IMU | undefined {
    return this.#imu
  }

  close(): void {
    this.#button?.close()
    this.#touch?.close()
    this.#touchPanel?.close()
    this.#imu?.close()
  }
}

function createButtonInputs(buttons: RuntimeInputConstructorParam['button']) {
  if (buttons == null) return undefined
  const inputs: Partial<Record<ButtonName, Button>> = {}
  const clearListeners: (() => void)[] = []
  let closed = false
  for (const name of ['a', 'b', 'c', 'power'] as const) {
    const rawButton = buttons[name]
    if (rawButton == null) continue
    const listeners = new Set<(event: ButtonInputEvent) => void>()
    clearListeners.push(() => listeners.clear())
    inputs[name] = {
      subscribe(handler) {
        const listener = (event: ButtonInputEvent) => handler(event)
        if (!closed) listeners.add(listener)
        return () => {
          listeners.delete(listener)
        }
      },
    }
    rawButton.onChanged = function () {
      if (listeners.size === 0) return
      const event = createButtonInputEvent(name, Boolean(this.read()), Time.ticks)
      for (const listener of [...listeners]) {
        try {
          listener(event)
        } catch (error) {
          ;(globalThis as typeof globalThis & { trace?: (message: string) => void }).trace?.(
            `[Button] ${name} listener error ${error instanceof Error ? error.message : 'unknown error'}\n`,
          )
        }
      }
    }
  }
  return {
    inputs,
    close() {
      closed = true
      for (const clear of clearListeners) clear()
    },
  }
}
