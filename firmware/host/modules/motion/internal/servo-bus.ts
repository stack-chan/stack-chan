type ReleaseBus = (delay?: number) => void
type Transaction = (release: ReleaseBus) => void

export class ServoBus {
  #schedule: (callback: () => void, delay: number) => void
  #busy = false
  #queue: Transaction[] = []

  constructor(schedule: (callback: () => void, delay: number) => void) {
    this.#schedule = schedule
  }

  acquire(): ReleaseBus | undefined {
    if (this.#busy) return
    this.#busy = true
    let released = false
    return (delay = 0) => {
      if (released) return
      released = true
      const next = () => {
        this.#busy = false
        const run = this.#queue.shift()
        if (run) this.enqueue(run)
      }
      if (delay || this.#queue.length) this.#schedule(next, delay)
      else this.#busy = false
    }
  }

  enqueue(run: Transaction) {
    const release = this.acquire()
    if (release) run(release)
    else this.#queue.push(run)
  }
}
