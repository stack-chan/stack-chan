import type { FindHubCrypto } from './protocol-types.js'

function bytes(hex: string) {
  return Uint8Array.from(hex.match(/../g) ?? [], (octet) => Number.parseInt(octet, 16))
}

function check(label: string, actual: Uint8Array, expected: string) {
  const reference = bytes(expected)
  if (actual.length !== reference.length || !actual.every((byte, index) => byte === reference[index]))
    throw new Error(`Find Hub crypto self-test: ${label}`)
}

export function checkCryptoVectors(crypto: FindHubCrypto) {
  // Google Fast Pair, Cryptographic Test Cases (public fixture keys only).
  // https://developers.google.com/nearby/fast-pair/specifications/appendix/cryptotestcases
  check(
    'SHA-256',
    crypto.sha256(bytes('112233445566')),
    'bb000ddd92a0a2a346f0b531f278af06e370f86932ccafccc892d68d350f80f8',
  )
  // Exercise nonzero byte offsets, as in values parsed directly from GATT.
  const key = bytes('00a0baf0bb951ff7b6cf5e3f4561c3321dff').subarray(1, 17)
  const plain = 'f30f4e786c59a7bbf3873b5a49ba97ea'
  const cipher = 'ac9a16f0953a3f223dd10cf536e09e9c'
  check('AES encrypt', crypto.aesEncrypt(key, bytes(plain)), cipher)
  check('AES decrypt', crypto.aesDecrypt(key, bytes(cipher)), plain)
  check(
    'HMAC',
    crypto.hmac(
      bytes('0123456789abcdef0123456789abcdef'),
      bytes('0001020304050607ee4a2483738052e44e9b2a145e5ddfaa44b9e5536af438e1e5c6'),
    ),
    '55ec5e6055af6e92618b7d8710d4413709ab5da27ca26a66f52e5ad4e8209052',
  )
  const shared = crypto.ecdh(
    bytes('02b437b0edd6bbd429064a4e529fcbf1c48d0d624924d592274b7ed81193d763'),
    bytes(
      '36ac682c508215668fbefe247d01d5eb96e6318e855b2d64b5195d38ee7e37be1838c0b948c3f75520e07e70f07291419ace2d28143c5adb2dbd98ee3c8e4fbf',
    ),
  )
  check('ECDH', shared, '9dade4f86ac3488bbac2ac34b5fe68a0ee5a6706f543d9061ad57889498ae6ba')
  check('Fast Pair AES key', crypto.sha256(shared).subarray(0, 16), 'b07f1f17c236cbd33523c515f350ae57')
  let rejected = false
  try {
    crypto.ecdh(shared, new Uint8Array(64))
  } catch {
    rejected = true
  }
  if (!rejected) throw new Error('Find Hub crypto self-test: invalid peer point')

  // Separate fixtures generated using OpenSSL secp160r1 with the test EIK 00..1f.
  const eik = Uint8Array.from({ length: 32 }, (_, i) => i)
  for (const [clock, identifier, mask] of [
    [0, 'e6cec9ca5505f86e82781bcbe75984acb3ce5e03', 150],
    [1023, 'e6cec9ca5505f86e82781bcbe75984acb3ce5e03', 150],
    [1024, '3a19ac7db9a3a9140c0faceae210ec57a127fb31', 112],
    [0xffffffff, 'd0875fc34ce1d99baf8e3d4ae56c043641a8c667', 66],
  ] as const) {
    const result = crypto.eid(eik, clock)
    check('EID', result.identifier, identifier)
    if (result.flagMask !== mask) throw new Error('Find Hub crypto self-test: flags')
  }
}
