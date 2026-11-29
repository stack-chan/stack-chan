import assert from 'node:assert/strict'
import { createCipheriv, createDecipheriv, createECDH, createHash, randomBytes } from 'node:crypto'
import { test } from 'node:test'
import { FastPair, accountData } from './pairing.js'

const hex = (s) => Uint8Array.from(Buffer.from(s, 'hex'))
function aes(make, key, block) {
  const cipher = make('aes-128-ecb', key, null)
  cipher.setAutoPadding(false)
  return Uint8Array.from(Buffer.concat([cipher.update(block), cipher.final()]))
}
const crypto = {
  aesEncrypt: (key, block) => aes(createCipheriv, key, block),
  aesDecrypt: (key, block) => aes(createDecipheriv, key, block),
  sha256: (input) => Uint8Array.from(createHash('sha256').update(input).digest()),
  ecdh(privateKey, publicKey) {
    const key = createECDH('prime256v1')
    key.setPrivateKey(privateKey)
    return Uint8Array.from(key.computeSecret(Buffer.concat([Buffer.of(4), publicKey])))
  }
}

test('Google Fast Pair example filters use hidden UI, big-endian words and two-byte salt', () => {
  const keys = [hex('11223344556677889900aabbccddeeff')]
  const salt = hex('c7c8')
  assert.deepEqual(accountData(keys, salt, crypto), hex('0042020c802a21c7c8'))
  keys.push(hex('11112222333344445555666677778888'))
  assert.deepEqual(accountData(keys, salt, crypto), hex('0052844a62208b21c7c8'))
})

function fixture() {
  const identity = hex('01523456789a')
  const address = hex('111122223333')
  const model = createECDH('prime256v1')
  model.generateKeys()
  const seeker = createECDH('prime256v1')
  const pub = seeker.generateKeys().subarray(1)
  const shared = crypto.sha256(seeker.computeSecret(model.getPublicKey())).slice(0, 16)
  const keys = []
  const local = { time: 0, discoverable: true }
  const pair = new FastPair({
    crypto, random: randomBytes, privateKey: model.getPrivateKey(), addresses: () => [identity, address],
    saveAccountKey: key => keys.push(key), now: () => local.time,
    pairingMode: () => local.discoverable
  })
  function request({ key = shared, addr = address, salt = randomBytes(8), initial = true } = {}) {
    const raw = Buffer.concat([Buffer.of(0, 8), addr, salt])
    const block = crypto.aesEncrypt(key, raw)
    return initial ? Buffer.concat([block, pub]) : block
  }
  const account = hex('041234567890abcdef123456789abcde')
  return { pair, shared, identity, keys, local, request, account, write: crypto.aesEncrypt(shared, account) }
}

test('non-bonding initial handshake authenticates the address and accepts a one-shot account key', () => {
  const { pair, shared, identity, keys, request, account, write } = fixture()
  assert.equal(pair.accountKey(write), false)
  const packet = request()
  const response = pair.begin(packet)
  const clear = crypto.aesDecrypt(shared, response)
  assert.deepEqual(clear.slice(0, 9), Uint8Array.from([2, 0xc0, 1, ...identity]))
  assert.equal(pair.accountKey(write), true)
  assert.deepEqual(keys, [account])
  assert.equal(pair.accountKey(write), false)
  pair.disconnect()
  assert.equal(pair.begin(packet), undefined)
})

test('link loss, expiry and invalid account writes each invalidate the session', () => {
  const { pair, local, keys, request, write } = fixture()
  pair.begin(request())
  pair.disconnect()
  assert.equal(pair.accountKey(write), false)
  pair.begin(request())
  local.time += 10000
  assert.equal(pair.accountKey(write), false)
  pair.begin(request())
  assert.equal(pair.accountKey(new Uint8Array()), false)
  assert.equal(pair.accountKey(write), false)
  assert.deepEqual(keys, [])
})

test('ECDH requires physical pairing mode and ten failures lock out new requests across reconnects', () => {
  const { pair, local, request } = fixture()
  local.discoverable = false
  assert.equal(pair.begin(request()), undefined)
  local.discoverable = true
  for (let i = 0; i < 10; i++) {
    assert.equal(pair.begin(request({ addr: new Uint8Array(6) })), undefined)
    pair.disconnect()
  }
  assert.equal(pair.begin(request()), undefined)
  local.time += 300000
  assert.ok(pair.begin(request()))
})

test('a locator does not perform subsequent Fast Pair with an account key', () => {
  const { pair, local, request, account, write } = fixture()
  pair.begin(request())
  assert.equal(pair.accountKey(write), true)
  local.discoverable = false
  assert.equal(pair.begin(request({ initial: false, key: account })), undefined)
  local.discoverable = true
  assert.equal(pair.begin(request({ initial: false, key: account })), undefined)
})
