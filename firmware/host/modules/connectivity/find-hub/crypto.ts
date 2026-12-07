import type { EphemeralId, FindHubCrypto } from './protocol-types.js'

// Find Hub Network accessory specification, Tables 16 and 18 (legacy advertising).
const order160 = 0x0100000000000000000001f4c8f927aed3ca752257n

export function integer(bytes: Uint8Array) {
  let result = 0n
  for (const byte of bytes) result = (result << 8n) | BigInt(byte)
  return result
}

export function bigEndian(value: bigint, width: number) {
  const result = new Uint8Array(width)
  for (let i = width - 1; i >= 0; i--) {
    result[i] = Number(value & 255n)
    value >>= 8n
  }
  return result
}

export function computeEid(
  eik: Uint8Array,
  clock: number,
  {
    aesEncrypt,
    sha256,
    generatorX,
  }: Pick<FindHubCrypto, 'aesEncrypt' | 'sha256'> & { generatorX(scalar: bigint): bigint },
): EphemeralId {
  if (eik.length !== 32 || !Number.isInteger(clock) || clock < 0 || clock > 0xffffffff)
    throw new RangeError('Invalid EIK or beacon clock')

  const input = new Uint8Array(32)
  input.fill(0xff, 0, 11)
  input[11] = input[27] = 10
  const timestamp = clock & ~1023
  const view = new DataView(input.buffer)
  view.setUint32(12, timestamp)
  view.setUint32(28, timestamp)
  const scalar = integer(aesEncrypt(eik, input)) % order160
  if (scalar === 0n) throw new Error('EID point at infinity')

  return {
    identifier: bigEndian(generatorX(scalar), 20),
    flagMask: sha256(bigEndian(scalar, 20))[31],
  }
}

export function encodeAdvertisement({ identifier, flagMask }: EphemeralId, protection = false, battery = 0) {
  if (identifier.length !== 20 || !Number.isInteger(battery) || battery < 0 || battery > 3)
    throw new RangeError('Invalid beacon advertisement fields')
  const frame = new Uint8Array(29)
  frame.set([2, 1, 6, 25, 0x16, 0xaa, 0xfe, protection ? 0x41 : 0x40])
  frame.set(identifier, 8)
  frame[28] = flagMask ^ (battery << 1) ^ Number(protection)
  return frame
}
