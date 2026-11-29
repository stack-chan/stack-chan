import assert from 'node:assert/strict'
import { createCipheriv, createDecipheriv, createHash, createHmac, randomBytes } from 'node:crypto'
import test from 'node:test'
import { BeaconActions } from './beacon.js'

const cat = (...parts) => Buffer.concat(parts)
const hash = (...parts) => createHash('sha256').update(cat(...parts)).digest()
const hmac = (key, ...parts) => createHmac('sha256', key).update(cat(...parts)).digest()
const octets = (...bytes) => Buffer.from(bytes)
function aes(create, key, data) {
  const cipher = create('aes-128-ecb', key, null).setAutoPadding(false)
  return cat(cipher.update(data), cipher.final())
}

function fixture() {
  const owner = randomBytes(16)
  const guest = randomBytes(16)
  const eik = randomBytes(32)
  const eid = randomBytes(20)
  let accounts = [owner, guest]
  const io = {
    accountKeys: () => accounts, nonce: () => randomBytes(8),
    load: () => io.stored, save: (record) => {
      io.stored = structuredClone(record)
      if (!record) accounts = []
    },
    crypto: { sha256: hash, hmac, aesEncrypt: aes.bind(null, createCipheriv), aesDecrypt: aes.bind(null, createDecipheriv) },
    clock: () => 0x12345678, calibratedPower: -15, recoveryConsent: () => false, ready: () => true,
    now: () => 1000, eid: () => eid,
    ring: (duration, onTimeout) => { io.timeout = onTimeout }, silence: () => { io.timeout = null },
    notify: (bytes) => { io.notification = bytes },
  }
  const fixture = {
    owner, guest, eik, eid, io, beacon: new BeaconActions(io),
    key: (purpose) => hash(eik, octets(purpose)).subarray(0, 8),
    encrypted: io.crypto.aesEncrypt(owner, eik),
    sign(id, key, data = octets()) {
      const challenge = fixture.beacon.read()
      if (typeof data === 'function') data = data(challenge.subarray(1))
      const header = octets(id, 8 + data.length)
      const mac = hmac(key, challenge, header, data).subarray(0, 8)
      return { challenge, packet: cat(header, mac, data) }
    },
    send(id, key, data, responseKey = key) {
      const { packet, challenge } = fixture.sign(id, key, data)
      const result = Buffer.from(fixture.beacon.write(packet))
      assert.equal(result[0], id)
      assert.equal(result[1], result.length - 2)
      assert.deepEqual(result.subarray(2, 10), hmac(responseKey, challenge,
        result.subarray(0, 2), result.subarray(10), octets(1)).subarray(0, 8))
      return result.subarray(10)
    },
    proof: (nonce) => hash(eik, nonce).subarray(0, 8),
  }
  return fixture
}

test('owner controls provisioning, persists across restart and clears owner state', () => {
  const f = fixture()
  const params = f.io.crypto.aesDecrypt(f.guest, f.send(0, f.guest))
  assert.equal(params.readInt8(0), -15)
  assert.equal(params.readUInt32BE(1), 0x12345678)
  assert.equal(params[6], 1)
  assert.deepEqual(f.send(1, f.owner), octets(2))
  assert.throws(() => f.send(2, f.guest, f.encrypted), {att: 0x80})
  f.io.ready = () => false
  assert.throws(() => f.send(2, f.owner, f.encrypted), {att: 0x80})
  f.io.ready = () => true
  f.send(2, f.owner, f.encrypted)
  f.beacon = new BeaconActions(f.io)
  assert.deepEqual(f.send(1, f.owner), cat(octets(3), f.eid))
  assert.deepEqual(f.send(1, f.guest), cat(octets(1), f.eid))
  assert.throws(() => f.send(2, f.owner, f.encrypted), {att: 0x80})
  f.send(2, f.owner, nonce => cat(f.encrypted, f.proof(nonce)))
  assert.throws(() => f.send(4, f.key(1)), {att: 0x82})
  f.io.recoveryConsent = () => true
  assert.deepEqual(f.send(4, f.key(1)), f.encrypted)
  assert.throws(() => f.send(3, f.owner, Buffer.alloc(8)), {att: 0x80})
  f.send(3, f.owner, f.proof)
  f.beacon = new BeaconActions(f.io)
  assert.throws(() => f.send(1, f.owner), {att: 0x80})
})

test('failed writes, later reads and disconnect each invalidate the previous challenge', () => {
  const f = fixture()
  const old = f.sign(1, f.owner)
  f.beacon.read()
  assert.throws(() => f.beacon.write(old.packet), {att: 0x80})
  const valid = f.sign(1, f.owner)
  assert.throws(() => f.beacon.write(valid.packet.subarray(0, 5)), {att: 0x81})
  assert.throws(() => f.beacon.write(valid.packet), {att: 0x80})
  const disconnected = f.sign(0, f.owner)
  f.beacon.disconnect()
  assert.throws(() => f.beacon.write(disconnected.packet), {att: 0x80})
})

test('ring auth exemption is confined to active UTP ring command, physical stop and expiry notify', () => {
  const f = fixture()
  const ring = f.key(2)
  const utp = f.key(3)
  const start = octets(255, 0, 50, 0)
  f.send(2, f.owner, f.encrypted)
  assert.throws(() => f.send(5, f.guest, start), {att: 0x80})
  f.send(7, utp, octets(1))
  f.beacon = new BeaconActions(f.io)
  assert.deepEqual(f.send(5, f.guest, start, ring), octets(0, 1, 0, 50))
  assert.throws(() => f.send(6, f.guest), {att: 0x80})
  f.io.now = () => 3001
  assert.deepEqual(f.send(6, ring), octets(1, 0, 30))
  f.beacon.stopRing()
  assert.equal(f.io.notification[10], 3)
  f.send(8, utp, f.proof)
  assert.throws(() => f.send(5, f.guest, start), {att: 0x80})
  assert.throws(() => f.send(5, ring, octets(1, 0x17, 0x71, 0)), {att: 0x81})
  f.send(5, ring, start)
  f.io.timeout()
  assert.equal(f.io.notification[10], 2)
  f.send(5, ring, start)
  f.beacon.disconnect()
  f.io.notification = undefined
  assert.equal(typeof f.io.timeout, 'function')
  f.io.timeout()
  assert.equal(f.io.notification, undefined)
  assert.deepEqual(f.send(6, ring), octets(0, 0, 0))
  f.beacon.reset()
  assert.equal(f.io.stored, undefined)
})
