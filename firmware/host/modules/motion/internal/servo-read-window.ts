export class ServoReadWindow {
  #frame = new Uint8Array(64)
  #size = 0
  #expected = 0
  #id: number

  begin(id: number, payloadSize: number): boolean {
    if (this.#expected || payloadSize < 0 || payloadSize + 6 > this.#frame.length) return false
    this.#id = id
    this.#size = 0
    this.#expected = payloadSize + 6
    return true
  }

  reset(id: number) {
    if (id === this.#id) this.#expected = this.#size = 0
  }

  get waiting() {
    return this.#expected > 0
  }

  push(byte: number): Uint8Array | undefined {
    if (!this.#expected) return
    const f = this.#frame
    f[this.#size++] = byte
    if (this.#size < this.#expected) return
    if (
      f[0] === 255 &&
      f[1] === 255 &&
      f[2] === this.#id &&
      f[3] === this.#expected - 4 &&
      (f[4] === 0 || f[4] === 1)
    ) {
      let sum = 0
      for (let i = 2; i < this.#expected; i++) sum += f[i]
      if ((sum & 255) === 255) {
        const payload = f.slice(5, this.#expected - 1)
        this.reset(this.#id)
        return payload
      }
    }
    f.copyWithin(0, 1, this.#size)
    this.#size--
  }
}
