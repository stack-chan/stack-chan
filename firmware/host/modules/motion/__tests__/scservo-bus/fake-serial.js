export default class FakeSerial {
  static instance
  writes = []
  incoming = []
  failures = 0
  constructor(options) {
    this.options = options
    this.format = options.format
    FakeSerial.instance = this
  }
  write(bytes) {
    if (this.failures > 0) {
      this.failures--
      throw new Error('serial write failed')
    }
    this.writes.push(Uint8Array.from(bytes))
  }
  read() {
    if (this.format === 'buffer') {
      if (this.incoming.length === 0) return undefined
      return Uint8Array.from(this.incoming.splice(0)).buffer
    }
    return this.incoming.shift()
  }
  inject(bytes) {
    this.incoming.push(...bytes)
    this.options.onReadable.call(this, bytes.length)
  }
}
