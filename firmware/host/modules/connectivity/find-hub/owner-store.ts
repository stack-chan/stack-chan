import type { BeaconState, FindHubPreference, PrivateAddress } from './protocol-types.js'

const key = 'owner-v1'

function bytes(value: unknown, length: number): Uint8Array {
  if (
    !Array.isArray(value) ||
    value.length !== length ||
    !value.every((byte) => Number.isInteger(byte) && byte >= 0 && byte <= 255)
  ) {
    throw new Error('Invalid owner record')
  }
  return Uint8Array.from(value)
}

export class OwnerStore {
  keys: Uint8Array[] = []
  beacon?: BeaconState
  address?: PrivateAddress
  locked = false

  constructor(
    private readonly preference: FindHubPreference,
    private readonly domain: string,
  ) {
    try {
      const raw = preference.get(domain, key)
      if (raw === undefined) return
      if (typeof raw !== 'string') throw new Error('Invalid owner record')
      const record = JSON.parse(raw)
      if (!Array.isArray(record.keys) || !record.keys.length || record.keys.length > 10)
        throw new Error('Invalid owner record')
      const keys = record.keys.map((value: unknown) => bytes(value, 16))
      if (keys.some((value: Uint8Array) => value[0] !== 4)) throw new Error('Invalid owner record')
      const beacon = record.beacon
      const address = record.address
      if (beacon !== undefined) {
        if (
          typeof beacon.protection !== 'boolean' ||
          typeof beacon.skipRingAuth !== 'boolean' ||
          (beacon.skipRingAuth && !beacon.protection)
        )
          throw new Error('Invalid owner record')
        this.beacon = { eik: bytes(beacon.eik, 32), protection: beacon.protection, skipRingAuth: beacon.skipRingAuth }
      }
      if (address !== undefined) {
        const value = bytes(address.address, 6)
        if (
          !this.beacon?.protection ||
          value[5] >= 64 ||
          value.every((byte) => byte === 0) ||
          value.every((byte, index) => byte === (index === 5 ? 63 : 255)) ||
          !Number.isInteger(address.addressSince) ||
          address.addressSince < 0 ||
          address.addressSince > 0xffffffff
        ) {
          throw new Error('Invalid owner record')
        }
        this.address = { address: value, addressSince: address.addressSince }
      }
      this.keys = keys
    } catch {
      this.beacon = undefined
      this.address = undefined
      this.locked = true
    }
  }

  // NVSの単一レコードに保存し、EIK・アカウント鍵・分離モードのアドレスを一緒に更新する
  private commit(keys: Uint8Array[], beacon?: BeaconState, address?: PrivateAddress) {
    if (keys.length) {
      this.preference.set(
        this.domain,
        key,
        JSON.stringify({
          keys: keys.map((value) => Array.from(value)),
          beacon: beacon && { ...beacon, eik: Array.from(beacon.eik) },
          address: address && { address: Array.from(address.address), addressSince: address.addressSince },
        }),
      )
    } else {
      this.preference.delete(this.domain, key)
    }
    this.locked = false
    this.keys = keys
    this.beacon = beacon
    this.address = address
  }

  addKey(value: Uint8Array) {
    let exists = false
    for (const key of this.keys) {
      let different = 0
      for (let index = 0; index < key.length; index++) different |= key[index] ^ value[index]
      exists = different === 0 || exists
    }
    if (exists) return
    const keys = this.keys.slice()
    if (keys.length === 10) keys.splice(1, 1)
    keys.push(value.slice())
    this.commit(keys, this.beacon, this.address)
  }

  saveBeacon(state?: BeaconState) {
    this.commit(state ? this.keys : [], state, state?.protection ? this.address : undefined)
  }

  saveAddress(address: PrivateAddress) {
    this.commit(this.keys, this.beacon, address)
  }
}
