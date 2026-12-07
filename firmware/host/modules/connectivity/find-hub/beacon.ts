import type { BeaconState, FindHubCrypto } from './protocol-types.js'

type BeaconPorts = {
  crypto: FindHubCrypto
  now(): number
  clock(): number
  nonce(): Uint8Array
  load(): BeaconState | undefined
  save(state: BeaconState | undefined): void
  accountKeys(): Uint8Array[]
  ready(): boolean
  recoveryConsent(): boolean
  calibratedPower: number
  eid(): Uint8Array
  ring(durationDs: number, done: () => void): void
  silence(): void
  notify(bytes: Uint8Array): void
}

const EMPTY = new Uint8Array(0)
const VERSION = Uint8Array.of(1)
const UNAUTHENTICATED = 0x80
const INVALID_VALUE = 0x81
const NO_CONSENT = 0x82
const lengths = [[0], [0], [32, 40], [8], [0], [4], [0], [0, 1], [8]]

function fail(att: number): never {
  throw Object.assign(new Error('Beacon Actions request rejected'), { att })
}

function join(...parts: Uint8Array[]) {
  const value = new Uint8Array(parts.reduce((size, part) => size + part.length, 0))
  let offset = 0
  for (const part of parts) {
    value.set(part, offset)
    offset += part.length
  }
  return value
}

function same(a: Uint8Array, b: Uint8Array) {
  if (a.length !== b.length) return false
  let different = 0
  for (let i = 0; i < a.length; i++) different |= a[i] ^ b[i]
  return different === 0
}

export class BeaconActions {
  challenge?: Uint8Array
  private state?: BeaconState
  private ringing?: { key: Uint8Array; challenge: Uint8Array; connected: boolean; until: number }

  constructor(private readonly io: BeaconPorts) {
    this.state = io.load()
  }

  read() {
    this.challenge = undefined
    const nonce = this.io.nonce()
    if (!(nonce instanceof Uint8Array) || nonce.length !== 8) throw new Error('Invalid nonce source')
    this.challenge = join(VERSION, nonce)
    return this.challenge.slice()
  }

  disconnect() {
    this.challenge = undefined
    if (this.ringing) this.ringing.connected = false
  }

  save(next?: BeaconState) {
    this.io.save(next)
    this.state = next
  }

  reset() {
    this.disconnect()
    this.stopRing()
    this.save(undefined)
  }

  signed(key: Uint8Array, challenge: Uint8Array, id: number, data: Uint8Array = EMPTY) {
    const header = Uint8Array.of(id, data.length + 8)
    const tag = this.io.crypto.hmac(key, join(challenge, header, data, VERSION)).subarray(0, 8)
    return join(header, tag, data)
  }

  stopRing(reason: number | null = 3) {
    const ring = this.ringing
    if (!ring) return
    this.ringing = undefined
    this.io.silence()
    if (reason !== null && ring.connected)
      this.io.notify(this.signed(ring.key, ring.challenge, 5, Uint8Array.of(reason, 0, 0, 0)))
  }

  ring(key: Uint8Array, challenge: Uint8Array, data: Uint8Array) {
    const [components, high, low, volume] = data
    const duration = (high << 8) | low
    if (![0, 1, 255].includes(components)) fail(UNAUTHENTICATED)
    if (volume !== 0 || (components && (duration === 0 || duration > 6000))) fail(INVALID_VALUE)
    if (!components) {
      this.ringing = undefined
      this.io.silence()
      return Uint8Array.of(4, 0, 0, 0)
    }
    this.ringing = undefined
    this.io.silence()
    const ring = { key, challenge, connected: true, until: this.io.now() + duration * 100 }
    try {
      this.io.ring(duration, () => {
        if (this.ringing === ring) this.stopRing(2)
      })
    } catch {
      this.io.silence()
      return Uint8Array.of(1, 0, 0, 0)
    }
    this.ringing = ring
    return Uint8Array.of(0, 1, high, low)
  }

  write(value: Uint8Array) {
    const challenge = this.challenge
    this.challenge = undefined
    if (!challenge) fail(UNAUTHENTICATED)
    const bytes = new Uint8Array(value)
    const [id, length] = bytes
    const data = bytes.subarray(10)
    if (bytes.length < 10 || length !== bytes.length - 2 || !lengths[id]?.includes(data.length)) fail(INVALID_VALUE)

    const io = this.io
    const { crypto } = io
    const state = this.state
    const accounts = io.accountKeys()
    const message = join(challenge, bytes.subarray(0, 2), data)
    const valid = (key: Uint8Array) => same(crypto.hmac(key, message).subarray(0, 8), bytes.subarray(2, 10))
    let key: Uint8Array | undefined
    if (id < 4) {
      key = (id < 2 ? accounts : accounts.slice(0, 1)).find(valid)
      if (!key) fail(UNAUTHENTICATED)
    } else {
      if (!state) fail(UNAUTHENTICATED)
      const purpose = id === 4 ? 1 : id < 7 ? 2 : 3
      key = crypto.sha256(join(state.eik, Uint8Array.of(purpose))).slice(0, 8)
      if (!(id === 5 && state.protection && state.skipRingAuth) && !valid(key)) fail(UNAUTHENTICATED)
    }
    const matchesEik = (proof: Uint8Array) =>
      state && same(crypto.sha256(join(state.eik, challenge.subarray(1))).subarray(0, 8), proof)

    let payload: Uint8Array = EMPTY
    switch (id) {
      case 0: {
        const params = new Uint8Array(16)
        params[0] = io.calibratedPower
        new DataView(params.buffer).setUint32(1, io.clock(), false)
        params[6] = 1
        payload = crypto.aesEncrypt(key, params)
        break
      }
      case 1:
        payload = join(Uint8Array.of((state ? 1 : 0) | (key === accounts[0] ? 2 : 0)), state ? io.eid() : EMPTY)
        break
      case 2: {
        if ((state || data.length === 40) && !matchesEik(data.subarray(32))) fail(UNAUTHENTICATED)
        if (!io.ready()) fail(UNAUTHENTICATED)
        const eik = crypto.aesDecrypt(key, data.subarray(0, 32))
        this.save({ eik, protection: state?.protection ?? false, skipRingAuth: state?.skipRingAuth ?? false })
        this.stopRing(null)
        break
      }
      case 3:
        if (!matchesEik(data)) fail(UNAUTHENTICATED)
        this.save(undefined)
        this.stopRing(null)
        break
      case 4:
        if (!io.recoveryConsent()) fail(NO_CONSENT)
        if (!accounts[0] || !state) fail(UNAUTHENTICATED)
        payload = crypto.aesEncrypt(accounts[0], state.eik)
        break
      case 5:
        payload = this.ring(key, challenge, data)
        break
      case 6: {
        const remaining = this.ringing ? Math.max(0, Math.ceil((this.ringing.until - io.now()) / 100)) : 0
        payload = Uint8Array.of(remaining ? 1 : 0, remaining >> 8, remaining & 255)
        break
      }
      case 7:
        if (!state) fail(UNAUTHENTICATED)
        if (data.length && data[0] & ~1) fail(INVALID_VALUE)
        this.save({ ...state, protection: true, skipRingAuth: data[0] === 1 })
        break
      case 8:
        if (!state || !matchesEik(data)) fail(UNAUTHENTICATED)
        this.save({ ...state, protection: false, skipRingAuth: false })
        break
    }
    return this.signed(key, challenge, id, payload)
  }
}
