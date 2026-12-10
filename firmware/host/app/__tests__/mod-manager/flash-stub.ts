import { flashTestState } from 'flash-test-state'

export default class FlashStub {
  readonly byteLength = flashTestState.storage.length
  readonly blockSize = 16
  readonly storage = flashTestState.storage

  constructor(_partition: string) {}

  erase(sector: number): void {
    flashTestState.erases += 1
    const offset = sector * this.blockSize
    this.storage.fill(0xff, offset, offset + this.blockSize)
  }

  write(offset: number, byteLength: number, buffer: Uint8Array): void {
    this.storage.set(buffer.subarray(0, byteLength), offset)
    flashTestState.writes += 1
  }

  read(offset: number, byteLength: number): ArrayBuffer {
    return this.storage.slice(offset, offset + byteLength).buffer
  }
}
