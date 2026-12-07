import * as crypt from 'crypt'
import EC from 'ec'
import ECPoint from 'ecp'
import { bigEndian, computeEid, integer } from 'find-hub/crypto'
import HMAC from 'hmac'
import type { FindHubCrypto } from './protocol-types.js'

// SEC 2 domain parameters. The SDK's generic EC multiplication also accepts secp160r1.
const p160 = 0xffffffffffffffffffffffffffffffff7fffffffn
const curve160 = new EC(p160 - 3n, 0x1c97befc54bd7a8b65acf89f81d4d4adc565fa45n, p160)
const base160 = new ECPoint(0x4a96b5688ef573284664698968c38bb913cbfc82n, 0x23a628553168947d59dcc912042351377ac5fb32n)
const p256 = 0xffffffff00000001000000000000000000000000ffffffffffffffffffffffffn
const b256 = 0x5ac635d8aa3a93e7b3ebbd55769886bc651d06b0cc53b0f63bce3c3e27d2604bn
const n256 = 0xffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551n
const curve256 = new EC(p256 - 3n, b256, p256)

const { BlockCipher, Digest } = crypt as unknown as {
  BlockCipher: new (
    algorithm: 'AES',
    key: ArrayBuffer,
  ) => Record<'encrypt' | 'decrypt', (input: ArrayBuffer) => ArrayBuffer>
  Digest: new (algorithm: 'SHA256') => { process(input: ArrayBuffer): ArrayBuffer }
}

function buffer(view: Uint8Array): ArrayBuffer {
  return view.byteOffset === 0 && view.byteLength === view.buffer.byteLength
    ? (view.buffer as ArrayBuffer)
    : view.slice().buffer
}

function ecb(key: Uint8Array, input: Uint8Array, operation: 'encrypt' | 'decrypt') {
  if ((key.length !== 16 && key.length !== 32) || input.length % 16 !== 0)
    throw new RangeError('Invalid AES key or block length')
  const cipher = new BlockCipher('AES', buffer(key))
  const result = new Uint8Array(input.length)
  for (let offset = 0; offset < input.length; offset += 16) {
    const block = cipher[operation](buffer(input.subarray(offset, offset + 16)))
    result.set(new Uint8Array(block), offset)
  }
  return result
}

const crypto: FindHubCrypto = {
  sha256(input) {
    return new Uint8Array(new Digest('SHA256').process(buffer(input)))
  },
  hmac(key, input) {
    return new Uint8Array(new HMAC(new Digest('SHA256'), buffer(key)).process(buffer(input)))
  },
  aesEncrypt(key, input) {
    return ecb(key, input, 'encrypt')
  },
  aesDecrypt(key, input) {
    return ecb(key, input, 'decrypt')
  },
  ecdh(privateKey, publicKey) {
    if (privateKey.length !== 32 || publicKey.length !== 64) throw new RangeError('Invalid P-256 key size')
    const scalar = integer(privateKey)
    const x = integer(publicKey.subarray(0, 32))
    const y = integer(publicKey.subarray(32))
    if (scalar === 0n || scalar >= n256 || x >= p256 || y >= p256 || (y * y - x * x * x + 3n * x - b256) % p256 !== 0n)
      throw new RangeError('Invalid P-256 key')
    return bigEndian(curve256.mul(new ECPoint(x, y), scalar).X, 32)
  },
  eid(key, clock) {
    return computeEid(key, clock, {
      aesEncrypt: crypto.aesEncrypt,
      sha256: crypto.sha256,
      generatorX: (scalar) => curve160.mul(base160, scalar).X,
    })
  },
}

export default crypto
