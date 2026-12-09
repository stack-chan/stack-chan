export class ServoReadWindow {
  #frame = new Uint8Array(64)
  #size = 0
  #expected = 0
  #id: number
  #echo?: Uint8Array

  begin(id: number, payloadSize: number): boolean {
    if (this.#expected || !Number.isInteger(payloadSize) || payloadSize < 0 || payloadSize + 6 > this.#frame.length)
      return false
    this.#id = id
    this.#size = 0
    this.#expected = payloadSize + 6
    return true
  }

  sent(packet: Uint8Array) {
    this.#echo = packet
  }

  reset(id: number) {
    if (id !== this.#id) return
    this.#expected = this.#size = 0
    this.#echo = undefined
  }

  get waiting() {
    return this.#expected > 0
  }

  push(byte: number): Uint8Array | Error | undefined {
    if (!this.#expected) return
    const f = this.#frame
    const limit = Math.max(this.#expected, this.#echo?.length ?? 0)
    if (this.#size === limit) {
      f.copyWithin(0, 1, this.#size)
      this.#size--
    }
    f[this.#size++] = byte
    const echo = this.#echo
    if (echo && this.#size >= echo.length) {
      const offset = this.#size - echo.length
      let i = 0
      while (i < echo.length && f[offset + i] === echo[i]) i++
      if (i === echo.length) {
        this.#size = 0
        return
      }
    }
    return this.#status(this.#expected) ?? (this.#expected !== 6 ? this.#status(6) : undefined)
  }

  #status(length: number): Uint8Array | Error | undefined {
    const f = this.#frame
    const offset = this.#size - length
    if (
      offset < 0 ||
      f[offset] !== 255 ||
      f[offset + 1] !== 255 ||
      f[offset + 2] !== this.#id ||
      f[offset + 3] !== length - 4
    )
      return
    const status = f[offset + 4]
    if (length !== this.#expected && !status) return
    let sum = 0
    for (let i = offset + 2; i < this.#size; i++) sum += f[i]
    if ((sum & 255) !== 255) return
    const result = status
      ? new Error(`SCServo status id=${this.#id} error=0x${status.toString(16)}`)
      : f.slice(offset + 5, this.#size - 1)
    this.reset(this.#id)
    return result
  }
}
