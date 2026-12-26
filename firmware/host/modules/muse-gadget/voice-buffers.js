// Single producer per direction. Only the writer publishes a new head after
// copying the PCM. Every reply slot carries its originating PTT press.
const MIC = 65536
const SLOT = 4092
const SLOTS = 12
const PRESS = 0,
  START = 1,
  MIC_IN = 2,
  MIC_OUT = 3,
  IN = 4,
  OUT = 5,
  FLUSH = 6,
  STOP = 7
const FENCE = 8,
  ORIGIN = 9
const HEADER = 10 + 2 * SLOTS

export function voiceBuffers(shared = new SharedArrayBuffer(HEADER * 4 + MIC + SLOT * SLOTS)) {
  const state = new Int32Array(shared, 0, HEADER)
  const mic = new Uint8Array(shared, HEADER * 4, MIC)
  const slots = Array.from({ length: SLOTS }, (_, i) => new Uint8Array(shared, HEADER * 4 + MIC + i * SLOT, SLOT))
  const load = (key) => Atomics.load(state, key)
  const store = (key, value) => Atomics.store(state, key, value)
  let active = 0
  let seen = 0
  return {
    shared,
    stop() {
      store(STOP, 1)
    },
    stopped() {
      return load(STOP) !== 0
    },
    talk(press, held) {
      if (held) store(START, load(MIC_IN))
      store(PRESS, held ? press : -press)
    },
    capture(bytes) {
      const pos = load(MIC_IN)
      if (pos + bytes.length - load(MIC_OUT) > MIC) throw new Error('Muse capture queue full')
      const offset = pos % MIC
      const first = Math.min(MIC - offset, bytes.length)
      mic.set(bytes.subarray(0, first), offset)
      if (first < bytes.length) mic.set(bytes.subarray(first))
      store(MIC_IN, pos + bytes.length)
    },
    transfer(core) {
      const command = load(PRESS)
      if (!command || (active === command && command < 0)) return active
      const end = load(MIC_IN)
      const start = load(START)
      if (command !== load(PRESS)) return active
      let pos = load(MIC_OUT)
      if (Math.abs(command) !== Math.abs(active)) {
        pos = start
        if (active) core.talk(true)
      }
      while (pos < end) {
        const offset = pos % MIC
        const take = Math.min(end - pos, MIC - offset)
        core.capture(mic.subarray(offset, offset + take))
        pos += take
      }
      store(MIC_OUT, pos)
      if (command < 0) core.talk(false)
      active = command
      return active
    },
    publish(core, press) {
      for (let i = 0; i < 4; i++) {
        const head = load(IN)
        if (head - load(OUT) >= SLOTS) return
        const slot = head % SLOTS
        const size = core.read(slots[slot])
        if (!size && size !== null) return
        state[10 + 2 * slot] = press
        state[11 + 2 * slot] = size ?? 0
        store(IN, head + 1)
        if (size === null) return
      }
    },
    flush(press) {
      store(FENCE, load(IN))
      store(ORIGIN, press)
      Atomics.add(state, FLUSH, 1)
    },
    takeFlush() {
      const value = load(FLUSH)
      if (value === seen) return 0
      seen = value
      store(OUT, Math.max(load(OUT), load(FENCE)))
      return load(ORIGIN)
    },
    discard() {
      store(OUT, load(IN))
    },
    read(press, buffer) {
      let pos = load(OUT)
      const end = load(IN)
      while (pos < end) {
        const slot = pos++ % SLOTS
        const matches = state[10 + 2 * slot] === press
        const size = state[11 + 2 * slot]
        if (matches && size) buffer.set(slots[slot].subarray(0, size))
        store(OUT, pos)
        if (matches) return size || null
      }
    },
  }
}
