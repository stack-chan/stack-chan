export class ServoBus {
  #schedule: (callback: () => void, delay: number) => void
  #busy = false
  #queue: (() => void)[] = []

  constructor(schedule: (callback: () => void, delay: number) => void) {
    this.#schedule = schedule
  }

  acquire(): boolean {
    if (this.#busy) return false
    this.#busy = true
    return true
  }

  enqueue(run: () => void) {
    if (this.acquire()) run()
    else this.#queue.push(run)
  }

  release(delay = 0) {
    const next = () => {
      const run = this.#queue.shift()
      if (run) run()
      else this.#busy = false
    }
    if (delay || this.#queue.length) this.#schedule(next, delay)
    else this.#busy = false
  }
}
