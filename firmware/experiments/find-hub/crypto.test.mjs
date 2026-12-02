import assert from 'node:assert/strict'
import { createCipheriv, createDecipheriv, createECDH, createHash, createHmac } from 'node:crypto'
import test from 'node:test'
import { bigEndian, computeEid, encodeAdvertisement, integer } from './crypto.js'
import { checkCryptoVectors } from './vectors.js'

function ecb(factory, key, input) {
  const cipher = factory(`aes-${key.length * 8}-ecb`, key, null)
  cipher.setAutoPadding(false)
  return Buffer.concat([cipher.update(input), cipher.final()])
}

const openssl = {
  aesEncrypt: (key, data) => ecb(createCipheriv, key, data),
  aesDecrypt: (key, data) => ecb(createDecipheriv, key, data),
  sha256: data => createHash('sha256').update(data).digest(),
  hmac: (key, data) => createHmac('sha256', key).update(data).digest(),
  generatorX(scalar) {
    const ec = createECDH('secp160r1')
    ec.setPrivateKey(bigEndian(scalar, 21))
    return integer(ec.getPublicKey().subarray(1, 21))
  },
  eid(key, clock) {
    return computeEid(key, clock, openssl)
  },
  ecdh(privateKey, publicKey) {
    const ec = createECDH('prime256v1')
    ec.setPrivateKey(privateKey)
    return ec.computeSecret(Buffer.concat([Uint8Array.of(4), publicKey]))
  },
}

test('Google Fast Pair crypto vectors and OpenSSL EID fixtures', () => {
  checkCryptoVectors(openssl)
})

test('both legacy advertisements parse as Flags and FEAA service data', () => {
  const eid = openssl.eid(new Uint8Array(32), 123)
  for (const protection of [false, true]) {
    for (let battery = 0; battery <= 3; battery++) {
      const packet = encodeAdvertisement(eid, protection, battery)
      const fields = []
      for (let i = 0; i < packet.length; i += packet[i] + 1) {
        assert.ok(packet[i] > 0 && i + packet[i] < packet.length)
        fields.push(packet.slice(i + 1, i + packet[i] + 1))
      }
      assert.equal(fields.length, 2)
      assert.deepEqual(fields[0], Uint8Array.of(1, 6))
      const [type, uuidLow, uuidHigh, frame] = fields[1]
      assert.deepEqual([type, uuidLow | (uuidHigh << 8), frame], [0x16, 0xfeaa, protection ? 0x41 : 0x40])
      assert.deepEqual(fields[1].slice(4, -1), eid.identifier)
      assert.equal(fields[1].at(-1) ^ eid.flagMask, (battery << 1) | Number(protection))
    }
  }
})

test('rejects malformed inputs before deriving an identity', () => {
  assert.throws(() => openssl.eid(new Uint8Array(31), 0), RangeError)
  assert.throws(() => openssl.eid(new Uint8Array(32), -1), RangeError)
  assert.throws(() => openssl.eid(new Uint8Array(32), 2 ** 32), RangeError)
})
