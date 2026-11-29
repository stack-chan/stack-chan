import BLEServer from 'bleserver'
import { uuid } from 'btutils'
import config from 'mc/config'
import { Application, Behavior, Column, Label, Skin, Style } from 'piu/MC'
import Preference from 'preference'
import Random from 'embedded:crypt/random'
import Time from 'time'
import Timer from 'timer'
import { BeaconActions } from 'beacon'
import { Dult } from 'dult'
import { FastPair, accountData } from 'pairing'
import { Rotation } from 'privacy'
import { OwnerStore } from 'findhub-store'
import { RingSpeaker } from 'findhub-speaker'
import crypto from 'find-hub/crypto-moddable'
import { encodeAdvertisement } from 'find-hub/crypto'
import { checkCryptoVectors } from 'find-hub/vectors'

const domain = 'findhub-poc'
const rng = new Random({})
const random = length => new Uint8Array(rng.read(length))
const fpUUID = uuid`FE2C`
const fhnUUID = uuid`FEAA`
const settings = config.findHub ?? {}
function fromHex(text, size) {
  if (typeof text !== 'string' || text.length !== size * 2 || /[^0-9a-f]/i.test(text)) return
  return Uint8Array.from(text.match(/../g), pair => parseInt(pair, 16))
}
const modelID = fromHex(settings.modelId, 3)
const privateKey = fromHex(settings.antiSpoofingKey, 32)
const power = settings.calibratedPower
const registered = !!(modelID && privateKey && settings.manufacturer && settings.model &&
  Number.isInteger(power) && power >= -100 && power <= 20)
const speaker = new RingSpeaker()
const store = new OwnerStore()
let vectorsPassed = false
try {
  checkCryptoVectors(crypto)
  vectorsPassed = true
} catch {
  trace('[Find Hub] Crypto self-test failed\n')
}
if (store.keys.length && !store.beacon) store.saveBeacon(undefined)
let elapsed = 0
let ticks = Time.ticks
function now() {
  const next = Time.ticks
  elapsed += Time.delta(ticks, next)
  ticks = next
  return elapsed
}
const clockBase = Preference.get(domain, 'clock') ?? 0
const clock = () => (clockBase + Math.floor(now() / 1000)) >>> 0
let checkpoint = clock()
let radio
let needsSync = !!store.beacon
let accountDeadline = 0
let recoveryUntil = 0
let status
let toggle
let stateText = vectorsPassed ? 'Crypto self-test passed / radio off' : 'Crypto self-test FAILED / radio off'

function show(text) {
  if (stateText !== text) trace('[Find Hub] ' + text + '\n')
  stateText = text
  if (status) status.string = text
  if (toggle) toggle.string = radio ? 'Disable radio' : 'Enable radio'
}

function disable() {
  Preference.set(domain, 'enabled', false)
  const active = radio
  radio = undefined
  active?.shutdown()
  recoveryUntil = 0
  speaker.stop()
  show('Radio off')
}

function resetOwner() {
  disable()
  store.saveBeacon(undefined)
  needsSync = false
  accountDeadline = 0
  show('Owner cleared / radio off')
}

class Accessory extends BLEServer {
  onReady() {
    if (radio !== this) return
    this.securityParameters = { bonding: false, encryption: false, mitm: false }
    this.subscriptions = {}
    this.privateRadio = typeof this.startPrivateAdvertising === 'function'
    this.rotation = new Rotation(random)
    this.fpRotation = new Rotation(random)
    this.pairUntil = now() + 300000
    this.identity = new Uint8Array(this.localAddress).reverse()
    this.dult = new Dult({
      modelId: modelID,
      manufacturer: new Uint8Array(ArrayBuffer.fromString(settings.manufacturer ?? '')),
      model: new Uint8Array(ArrayBuffer.fromString(settings.model ?? '')),
      firmwareVersion: 1,
      now, separated: () => store.beacon?.protection === true,
      identifier: () => {
        if (!store.beacon || !this.currentEid) return
        const derivation = new Uint8Array(33)
        derivation.set(store.beacon.eik)
        derivation[32] = 1
        const first = this.currentEid.identifier.slice(0, 10)
        const identifier = new Uint8Array(18)
        identifier.set(first)
        identifier.set(crypto.hmac(crypto.sha256(derivation).slice(0, 8), first).slice(0, 8), 10)
        return identifier
      },
      startSound: (ms, done) => speaker.start('dult', ms, done),
      stopSound: () => speaker.stop('dult'),
      indicate: (connection, bytes) => {
        if (connection === this.connection) this.send('nonOwner', bytes, true)
      },
    })
    this.beacon = new BeaconActions({
      crypto, now, clock, nonce: () => random(8),
      load: () => store.beacon,
      save: state => store.saveBeacon(state),
      accountKeys: () => store.keys, ready: () => this.canProvision(),
      recoveryConsent: () => now() < recoveryUntil,
      calibratedPower: power, eid: () => this.currentEid?.identifier ?? crypto.eid(store.beacon.eik, clock()).identifier,
      ring: (ds, done) => {
        if (!speaker.start('beacon', ds * 100, done)) throw new Error('Speaker unavailable')
      },
      silence: () => speaker.stop('beacon'), notify: bytes => this.send('beaconActions', bytes),
    })
    if (this.canProvision()) {
      this.pair = new FastPair({
        crypto, privateKey, now, random,
        addresses: () => [this.identity, this.address.slice().reverse()],
        pairingMode: () => !store.keys.length && now() < this.pairUntil,
        saveAccountKey: key => {
          store.addKey(key)
          if (!store.beacon && !accountDeadline) accountDeadline = now() + 300000
        },
      })
    }
    this.tryPublish(true)
  }

  tryPublish(force = false) {
    try { this.publish(force) } catch {
      disable()
      show('BLE advertising failed')
    }
  }

  canProvision() {
    return registered && this.privateRadio && this.writeAuthorizationEnabled && this.dult.ready
  }

  publish(force = false) {
    if (radio !== this || !this.beacon || this.connection !== undefined) return
    if (!this.canProvision()) {
      if (store.beacon) {
        disable()
        show('Provisioned / radio unavailable')
        return
      }
      if (now() >= this.pairUntil) { disable(); return }
      if (!force) return
      // Deliberate local GATT smoke window. No model, account filter or location frame.
      this.stopAdvertising()
      this.startAdvertising({ advertisingData: { flags: 6 } })
      show('Local GATT test / no beacon')
      return
    }

    const state = store.beacon
    const sync = state && needsSync
    if (!state && !store.keys.length && now() >= this.pairUntil) { disable(); return }
    // Keep the address fixed while an unprovisioned Seeker writes the EIK.
    if (!state && store.keys.length && this.address && this.mode === 'account' && !force) return
    const current = (sync ? this.fpRotation : this.rotation).update(clock(), !!state?.protection && !sync,
      !sync && state?.protection ? store.address : undefined)
    const mode = state && !sync ? 'beacon' : store.keys.length ? 'account' : 'discoverable'
    if (!force && !current.changed && this.mode === mode) return
    this.stopAdvertising()
    let data
    let uuid = fpUUID
    if (mode === 'beacon') {
      uuid = fhnUUID
      this.currentEid = crypto.eid(state.eik, current.eidTime)
      data = encodeAdvertisement(this.currentEid, state.protection).subarray(7)
      if (state.protection && (!store.address || current.addressSince !== store.address.addressSince ||
          !current.address.every((byte, i) => byte === store.address.address[i]))) {
        store.saveAddress(current)
      }
    } else if (mode === 'account') {
      data = accountData(store.keys, random(2), crypto)
    } else {
      data = modelID
    }
    if (!(mode === 'account' && !state && this.address)) this.address = current.address
    this.startPrivateAdvertising({
      advertisingData: { flags: 6, serviceDataUUID16: { uuid, data } },
      interval: mode === 'discoverable' ? { min: 160, max: 160 } : { min: 256, max: 256 },
    }, this.address.buffer)
    this.mode = mode
    show(mode === 'beacon' ? 'Find Hub beacon active' : mode === 'account' ? 'Waiting for owner' : 'Fast Pair discoverable')
  }

  onConnected({ connection }) {
    if (radio !== this) return
    this.connection = connection
    this.stopAdvertising()
    show('BLE connected')
  }

  onDisconnected() {
    this.pair?.disconnect()
    this.beacon?.disconnect()
    this.dult?.disconnect(this.connection)
    this.connection = undefined
    this.subscriptions = {}
    if (radio === this) this.tryPublish(true)
  }

  onCharacteristicRead({ name }) {
    if (radio !== this) return
    
    if (name === 'beaconActions') return this.beacon.read().buffer
  }

  onCharacteristicNotifyEnabled(characteristic) {
    this.subscriptions[characteristic.name] = characteristic
  }

  onCharacteristicNotifyDisabled({ name }) {
    delete this.subscriptions[name]
  }

  send(name, bytes, indication = false) {
    const handle = this.subscriptions[name]
    if (handle && radio === this && this.connection !== undefined)
      this.notifyValue(indication ? { ...handle, notify: 0 } : handle, bytes.slice().buffer)
  }

  onCharacteristicWriteRequest({ name }, value) {
    if (name !== 'beaconActions' || radio !== this || this.connection === undefined) return 0x80
    if (!this.subscriptions[name]) {
      this.beacon.challenge = undefined
      return 0xfd
    }
    const bytes = new Uint8Array(value)
    try {
      const reply = this.beacon.write(bytes)
      if (bytes[0] === 0) needsSync = false
      if (bytes[0] === 2) {
        accountDeadline = 0
        needsSync = false
        this.currentEid = undefined
      }
      if (bytes[0] === 3) {
        Preference.set(domain, 'enabled', false)
        Timer.set(() => { if (radio === this) resetOwner() }, 50)
      }
      return reply.buffer
    } catch (error) {
      return error.att ?? 0x0e
    }
  }
  onCharacteristicWritten({ name }, value) {
    if (radio !== this || this.connection === undefined) return
    const bytes = new Uint8Array(value)
    try {
      switch (name) {
        case 'keyBasedPairing': {
          if (!this.subscriptions[name]) break
          const reply = this.pair?.begin(bytes)
          if (reply) this.send(name, reply)
          break
        }
        case 'accountKey':
          this.pair?.accountKey(bytes)
          break
        case 'nonOwner':
          if (this.subscriptions[name]) this.dult.write(this.connection, bytes)
          break
      }
    } catch (error) {
      // Never print a GATT payload, key, EID or private address.
      trace('[Find Hub] Rejected write ' + name + (error.att ? ' ATT ' + error.att : '') + '\n')
    }
  }

  shutdown() {
    this.beacon?.disconnect()
    this.pair?.disconnect()
    this.dult?.reset()
    this.stopAdvertising()
    if (this.connection !== undefined) this.disconnect()
    this.close()
  }
}

function enable() {
  if (radio) return
  if (!vectorsPassed) { show('Crypto self-test FAILED / radio off'); return }
  radio = new Accessory({ authorizeWrite: 'beaconActions' })
  Preference.set(domain, 'enabled', true)
  show('Starting BLE')
}

const style = new Style({ font: '16px Open Sans', color: 'white', horizontal: 'center' })
function row(title, action, hold = 0) {
  return new Label(null, {
    left: 0, right: 0, height: 38, style, string: title, active: true,
    skin: new Skin({ fill: '#19426b' }),
    Behavior: class extends Behavior {
      onTouchBegan(label, id, x, y, ticks) { this.start = now(); label.captureTouch(id, x, y, ticks) }
      onTouchEnded(label, id, x, y) {
        if (label.hit(x, y) && now() - this.start >= hold) action()
      }
    },
  })
}

status = new Label(null, { height: 38, left: 0, right: 0, style, string: stateText })
toggle = row('Enable radio', () => radio ? disable() : enable())
export default new Application(null, {
  skin: new Skin({ fill: 'black' }),
  contents: [new Column(null, {
    top: 0, left: 0, right: 0,
    contents: [
      status, toggle,
      row('Test / stop sound', () => {
        if (!speaker.audio) { speaker.start('local', 1000); return }
        radio?.beacon?.stopRing()
        radio?.dult?.reset()
        speaker.stop()
      }),
      row('Hold 2s: identify', () => {
        if (store.beacon && radio?.dult) { radio.dult.identify(); show('Identify mode / 5 minutes') }
      }, 2000),
      row('Hold 3s: allow key recovery', () => {
        if (store.beacon && radio) { recoveryUntil = now() + 60000; show('Key recovery / 60 seconds') }
      }, 3000),
      row('Hold 5s: erase owner', resetOwner, 5000),
    ],
  })],
})
Timer.repeat(() => {
  if (radio?.beacon && !store.keys.length && now() >= radio.pairUntil) { disable(); return }
  if (accountDeadline && now() >= accountDeadline && !store.beacon) { resetOwner(); return }
  if (store.beacon && clock() - checkpoint >= 3600) {
    checkpoint = clock()
    Preference.set(domain, 'clock', checkpoint)
  }
  radio?.tryPublish()
}, 1000)
if (Preference.get(domain, 'enabled') && store.beacon) enable()


