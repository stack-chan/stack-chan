type IO = {
  read(address: number, length: number): Promise<number[]>
  write(address: number, values: number[]): Promise<void>
  resetPower?(): Promise<void>
  load(): unknown
  save(value: string): void
  clear(): void
  log(message: string): void
}

const same = (a: number[], b: number[]) => a.length === b.length && a.every((n, i) => n === b[i])
const word = (a: number[], i = 0) => a[i] * 256 + a[i + 1]
const validLimits = (a: number[]) =>
  a.length === 4 &&
  a.every((n) => Number.isInteger(n) && n >= 0 && n <= 255) &&
  word(a) < word(a, 2) &&
  word(a, 2) <= 1023

export class YawPWM {
  #ready = false
  #serial = Promise.resolve()
  #generation = 0
  #value = 0
  constructor(private io: IO) {}

  get pending() {
    return this.io.load() !== undefined
  }
  #run(fn: () => Promise<void>) {
    const operation = this.#serial.then(fn)
    this.#serial = operation.catch(() => {})
    return operation
  }
  async #checked(address: number, values: number[]) {
    await this.io.write(address, values)
    if (!same(await this.io.read(address, values.length), values))
      throw new Error(`Yaw register ${address} readback mismatch`)
  }
  prepare() {
    const generation = this.#generation
    return this.#run(async () => {
      if (generation !== this.#generation) throw new Error('Yaw acquisition canceled')
      if (this.#ready) return
      if (this.pending) await this.#restore()
      const limits = await this.io.read(9, 4)
      const [lock] = await this.io.read(48, 1)
      if (!validLimits(limits) || (lock !== 0 && lock !== 1)) throw new Error('Invalid original yaw limits or lock')
      const journal = JSON.stringify({ lock, limits })
      this.io.save(journal)
      if (this.io.load() !== journal) throw new Error('Yaw recovery journal unconfirmed')
      this.io.log(`original limits=${limits} lock=${lock}`)
      try {
        await this.#checked(40, [0])
        await this.#checked(44, [0, 0])
        if (!lock) await this.#checked(48, [1])
        await this.#checked(9, [0, 0, 0, 0])
        if (generation !== this.#generation) throw new Error('Yaw acquisition canceled')
        await this.#checked(40, [1])
        this.#ready = true
      } catch (error) {
        await this.#restore()
        throw error
      }
    })
  }
  write(value: number, canStart: () => boolean) {
    const generation = value ? this.#generation : ++this.#generation
    return this.#run(async () => {
      if (!this.#ready || generation !== this.#generation || !Number.isInteger(value) || Math.abs(value) > 128)
        throw new Error('Invalid PWM state')
      if (value && !canStart()) throw new Error('Yaw feedback expired or outside safe range')
      if (value === this.#value && value) return
      const raw = Math.abs(value) | (value < 0 ? 1024 : 0)
      if (value) await this.io.write(44, [raw >> 8, raw & 255])
      else await this.#checked(44, [0, 0])
      this.#value = value
      this.io.log(`PWM issued raw=${value}`)
    })
  }
  stop() {
    this.#generation++
    return this.#run(async () => {
      try {
        await this.#restore()
      } catch (cause) {
        if (!this.io.resetPower) throw cause
        this.io.log(`stop unconfirmed; resetting servo power: ${String(cause)}`)
        await this.io.resetPower()
        await this.#restore()
      }
    })
  }
  async #restore() {
    this.#ready = false
    this.#value = 0
    const stored = this.io.load()
    if (stored === undefined) return
    let zeroError: unknown
    try {
      await this.#checked(44, [0, 0])
      this.io.log('PWM zero verified')
    } catch (error) {
      zeroError = error
    }
    await this.#checked(40, [0])
    this.io.log('yaw torque OFF verified')
    const saved = JSON.parse(String(stored))
    const legacy = Array.isArray(saved)
    const lock = legacy ? saved[0] : saved?.lock
    const limits = legacy ? saved.slice(1) : saved?.limits
    if (![0, 1].includes(lock) || !Array.isArray(limits) || !validLimits(limits))
      throw new Error('Invalid yaw recovery journal')
    let currentLock = (await this.io.read(48, 1))[0]
    if (!same(await this.io.read(9, 4), limits)) {
      const writeLock = legacy ? 0 : 1
      if (currentLock !== writeLock) {
        await this.#checked(48, [writeLock])
        currentLock = writeLock
      }
      await this.#checked(9, limits)
    }
    if (currentLock !== lock) await this.#checked(48, [lock])
    const position = await this.io.read(56, 2)
    if (word(position) < word(limits) || word(position) > word(limits, 2))
      throw new Error('Yaw encoder outside original limits')
    await this.#checked(42, position)
    if (zeroError) throw zeroError
    this.io.log(`restored limits=${limits} lock=${lock} position=${word(position)}`)
    this.io.clear()
    if (this.pending) throw new Error('Yaw recovery journal still present')
  }
}
