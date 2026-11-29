import Preference from 'preference'

const domain = 'findhub-poc'
const key = 'owner-v1'

// A single NVS blob makes the account keys, EIK and separated-mode address
// change together across provisioning, factory reset and power loss.
export class OwnerStore {
  constructor() {
    const raw = Preference.get(domain, key)
    try {
      const record = raw === undefined ? {} : JSON.parse(raw)
      this.keys = (record.keys ?? []).map(value => Uint8Array.from(value))
      this.beacon = record.beacon && { ...record.beacon, eik: Uint8Array.from(record.beacon.eik) }
      this.address = record.address && { ...record.address, address: Uint8Array.from(record.address.address) }
      if (this.keys.length > 10 || this.keys.some(k => k.length !== 16 || k[0] !== 4) ||
          (this.beacon && (!this.keys.length || this.beacon.eik.length !== 32))) {
        throw new Error('Invalid owner record')
      }
    } catch {
      this.keys = []
      this.beacon = undefined
      this.address = undefined
      this.locked = true
    }
  }

  commit(keys, beacon, address) {
    const record = {
      keys: keys.map(key => Array.from(key)),
      beacon: beacon && { ...beacon, eik: Array.from(beacon.eik) },
      address: address && { address: Array.from(address.address), addressSince: address.addressSince },
    }
    if (keys.length) Preference.set(domain, key, JSON.stringify(record))
    else Preference.delete(domain, key)
    this.locked = false
    this.keys = keys
    this.beacon = beacon
    this.address = address
  }

  addKey(value) {
    if (this.keys.some(key => key.every((b, i) => b === value[i]))) return
    const keys = this.keys.slice()
    if (keys.length === 10) keys.splice(1, 1)
    keys.push(value.slice())
    this.commit(keys, this.beacon, this.address)
  }

  saveBeacon(state) {
    this.commit(state ? this.keys : [], state, state?.protection ? this.address : undefined)
  }

  saveAddress(address) {
    this.commit(this.keys, this.beacon, address)
  }
}

