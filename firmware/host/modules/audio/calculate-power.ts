function calculatePower(this: unknown, sample: ArrayBufferLike): number {
  return native('xs_calculatePower').call(this, sample)
}
export default calculatePower
