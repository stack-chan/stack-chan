import type { FindHubCrypto, RandomBytes } from './protocol-types.js'

type PairingPorts = {
  crypto: FindHubCrypto
  random: RandomBytes
  now(): number
  privateKey: Uint8Array
  addresses(): Uint8Array[]
  saveAccountKey(key: Uint8Array): void
  pairingMode(): boolean
}

function same(a: Uint8Array, b: Uint8Array) {
  return a?.length === b?.length && a.every((v, i) => v === b[i])
}

// One instance for the peripheral lifetime. The application accepts one link at a time.
export class FastPair {
  private salts: Uint8Array[] = []
  private failures = 0
  private blockedUntil = 0
  private session?: { key: Uint8Array; expires: number }

  constructor(private readonly io: PairingPorts) {}

  disconnect() {
    this.session?.key.fill(0)
    this.session = undefined
  }

  begin(request: Uint8Array) {
    this.disconnect()
    const now = this.io.now()
    if (now < this.blockedUntil) return
    if (!this.io.pairingMode() || this.io.privateKey?.length !== 32) return
    if (request.length !== 80) return this.failed(now)
    let key: Uint8Array
    try {
      const secret = this.io.crypto.ecdh(this.io.privateKey, request.subarray(16))
      key = this.io.crypto.sha256(secret).slice(0, 16)
      secret.fill(0)
    } catch {
      return this.failed(now)
    }
    const addresses = this.io.addresses()
    if (addresses[0]?.length !== 6) return
    const raw = this.io.crypto.aesDecrypt(key, request.subarray(0, 16))
    if (raw[0] !== 0 || !addresses.some((address) => same(address, raw.subarray(2, 8)))) return this.failed(now)
    // A locator with no BR/EDR radio does not initiate Classic or retroactive bonding.
    if (raw[1] & 0x50) return
    const salt = raw.slice(8)
    if (this.salts.some((used) => same(salt, used))) return
    const response = this.io.random(16)
    if (raw[1] & 0x08) {
      response.set([2, 0xc0, 1])
      response.set(addresses[0], 3)
    } else {
      response[0] = 1
      response.set(addresses[0], 1)
    }
    const encrypted = this.io.crypto.aesEncrypt(key, response)
    this.salts.push(salt)
    if (this.salts.length > 64) this.salts.shift()
    this.failures = 0
    this.session = { key, expires: now + 10000 }
    return encrypted
  }

  failed(now: number) {
    if (++this.failures === 10) {
      this.blockedUntil = now + 300000
      this.failures = 0
    }
  }

  accountKey(request: Uint8Array) {
    const session = this.session
    try {
      if (!session || this.io.now() >= session.expires || request.length !== 16) return false
      const key = this.io.crypto.aesDecrypt(session.key, request)
      if (key[0] === 0xff) return true
      if (key[0] !== 4) return false
      this.io.saveAccountKey(key)
      return true
    } finally {
      this.disconnect()
    }
  }
}

// Fast Pair service data after loss of clock synchronization. Type 2 suppresses the pairing UI.
export function accountData(keys: Uint8Array[], salt: Uint8Array, crypto: FindHubCrypto) {
  const size = Math.floor(1.2 * keys.length + 3)
  if (!keys.length || size > 15 || salt.length !== 2) throw new RangeError('Invalid account filter')
  const data = new Uint8Array(5 + size)
  data[1] = (size << 4) | 2
  data[2 + size] = 0x21
  data.set(salt, 3 + size)
  const input = new Uint8Array(18)
  input.set(salt, 16)
  for (const key of keys) {
    if (key.length !== 16) throw new RangeError('Invalid account key')
    input.set(key)
    const digest = crypto.sha256(input)
    const words = new DataView(digest.buffer, digest.byteOffset, digest.byteLength)
    for (let i = 0; i < 32; i += 4) {
      const bit = words.getUint32(i) % (size * 8)
      data[2 + (bit >> 3)] |= 1 << (bit & 7)
    }
  }
  return data
}
