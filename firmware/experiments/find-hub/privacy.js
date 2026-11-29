const PERIOD = 1024
const DAY = 86400

function validAddress(address) {
  return address?.length === 6 && address[5] < 64 && address.some(byte => byte !== 0) &&
    address.some((byte, index) => byte !== (index === 5 ? 63 : 255))
}

export class Rotation {
  constructor(randomBytes) {
    this.randomBytes = randomBytes
  }

  update(seconds, separated, saved) {
    if (!Number.isInteger(seconds) || seconds < 0 || seconds > 0xffffffff)
      throw new RangeError('Invalid beacon clock')
    const epoch = seconds - seconds % PERIOD
    const eidChanged = this.eidTime === undefined || seconds >= this.next || seconds < this.last
    const entering = separated && !this.separated
    const leaving = !separated && this.separated
    if (eidChanged) {
      this.eidTime = epoch
      this.next = epoch + PERIOD + 1 + Math.floor(this.randomBytes(1)[0] * 204 / 256)
    }
    if (separated && !this.address && validAddress(saved?.address) && Number.isInteger(saved.addressSince)) {
      this.address = saved.address.slice()
      this.addressSince = Math.min(seconds, saved.addressSince)
    } else if (entering && this.address) {
      this.addressSince = seconds
    }
    const addressChanged = !this.address || leaving || (separated ? seconds - this.addressSince >= DAY : eidChanged)
    if (addressChanged) {
      const address = this.randomBytes(6)
      address[5] &= 63
      if (!validAddress(address)) throw new Error('Invalid random private address')
      this.address = address
      this.addressSince = seconds
    }
    this.separated = separated
    this.last = seconds
    return { eidTime: this.eidTime, address: this.address, addressSince: this.addressSince,
      changed: Boolean(eidChanged || addressChanged || entering || leaving) }
  }
}
