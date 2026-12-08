import { BeaconActions } from 'find-hub/beacon'
import { encodeAdvertisement } from 'find-hub/crypto'
import { Dult, DultMotion } from 'find-hub/dult'
import { OwnerStore } from 'find-hub/owner-store'
import { accountData, FastPair } from 'find-hub/pairing'
import { Rotation } from 'find-hub/privacy'
import { checkCryptoVectors } from 'find-hub/vectors'
import { err, ok, type Result } from 'stackchan-result'
import type { ModOperationError } from '../../util/mod-operation-error.js'
import type { Advertising, Characteristic, FindHubRadio, RadioEvents } from './find-hub-radio.js'
import type {
  FindHubCapability,
  FindHubHostPorts,
  FindHubOpenOptions,
  FindHubRadioState,
  FindHubRingSource,
  FindHubSession,
  FindHubSnapshot,
} from './find-hub-types.js'
import type { EphemeralId, FindHubCrypto, FindHubPreference, RandomBytes } from './protocol-types.js'

type Settings = {
  modelId?: Uint8Array
  privateKey?: Uint8Array
  manufacturer: Uint8Array
  model: Uint8Array
  calibratedPower?: number
}
type TimerCancel = () => void
type ServicePorts = {
  deviceId: string
  domain: string
  preference: FindHubPreference
  crypto: FindHubCrypto
  random: RandomBytes
  now(): number
  schedule(callback: () => void, delay: number): TimerCancel
  repeat(callback: () => void, period: number): TimerCancel
  createRadio(events: RadioEvents): FindHubRadio
  fastPairUUID: ArrayBuffer
  beaconUUID: ArrayBuffer
  settings: Settings
}

const unavailable = (message: string) => err<ModOperationError>({ code: 'connectivity-failed', message })
const sessionClosed = () => err<ModOperationError>({ code: 'context-closed', message: 'Find Hub session is closed' })

export function createFindHubService(ports: ServicePorts): FindHubCapability {
  let leased = false
  return Object.freeze({
    deviceId: ports.deviceId,
    async open(options: FindHubOpenOptions = {}, hostPorts: FindHubHostPorts = {}) {
      if (leased) return unavailable('Find Hub session is already open')
      leased = true
      try {
        const session = createSession(ports, hostPorts, () => {
          leased = false
        })
        try {
          if (
            options.autoResume !== false &&
            session.getSnapshot().provisioned &&
            ports.preference.get(ports.domain, 'enabled')
          ) {
            const resumed = session.enableRadio()
            if (resumed.ok === false) {
              session.close()
              return err(resumed.error)
            }
          }
          return ok(session)
        } catch {
          session.close()
          return unavailable('Find Hub session could not be opened')
        }
      } catch {
        leased = false
        return unavailable('Find Hub session could not be opened')
      }
    },
  })
}

function createSession(ports: ServicePorts, hostPorts: FindHubHostPorts, release: () => void): FindHubSession {
  const { deviceId, domain, preference, crypto, random, now, settings } = ports
  const { modelId, privateKey, calibratedPower, manufacturer, model } = settings
  const power = calibratedPower ?? 0
  const registered = !!(
    modelId?.length === 3 &&
    privateKey?.length === 32 &&
    manufacturer.length &&
    model.length &&
    Number.isInteger(calibratedPower) &&
    power >= -100 &&
    power <= 20
  )
  const store = new OwnerStore(preference, domain)
  let vectorsPassed = false
  try {
    checkCryptoVectors(crypto)
    vectorsPassed = true
  } catch {}
  if (store.keys.length && !store.beacon) store.saveBeacon()
  const startTime = now()
  const elapsed = () => now() - startTime
  const savedClock = preference.get(domain, 'clock')
  const clockBase = typeof savedClock === 'number' ? savedClock : 0
  const clock = () => (clockBase + Math.floor(elapsed() / 1000)) >>> 0
  let checkpoint = clock()
  let active: Accessory | undefined
  let needsSync = !!store.beacon
  let accountDeadline = 0
  let recoveryUntil = 0
  const savedDue = preference.get(domain, 'motionDue')
  let motionDue = typeof savedDue === 'number' ? savedDue : undefined
  let closed = false
  let radioState: FindHubRadioState = 'off'
  let statusText = 'Radio off'
  if (!vectorsPassed || store.locked) {
    radioState = 'fault'
    statusText = store.locked ? 'Owner record unreadable' : 'Crypto self-test failed'
  }
  let ring: { source: FindHubRingSource; cancel?: TimerCancel } | undefined
  let pendingPulse: Promise<void> | undefined
  const listeners = new Set<(snapshot: FindHubSnapshot) => void>()
  const readSnapshot = (): FindHubSnapshot =>
    Object.freeze({
      deviceId,
      radioState,
      statusText,
      registered,
      provisioned: !!store.beacon,
      separated: store.beacon?.protection === true,
      ownerRecordLocked: store.locked,
      cryptoSelfTestPassed: vectorsPassed,
      ringing: ring?.source ?? 'none',
      identifyActive: active?.dult?.identifyActive ?? false,
      recoveryActive: now() < recoveryUntil,
    })
  let snapshot = readSnapshot()
  function publishSnapshot() {
    const next = readSnapshot()
    if ((Object.keys(next) as (keyof FindHubSnapshot)[]).every((key) => next[key] === snapshot[key])) return
    snapshot = next
    for (const listener of [...listeners]) {
      if (!listeners.has(listener)) continue
      try {
        listener(next)
      } catch {}
      if (snapshot !== next) break
    }
  }
  function show(state: FindHubRadioState, text: string) {
    radioState = state
    statusText = text
    publishSnapshot()
  }
  function silence(source?: FindHubRingSource) {
    if (!ring || (source && ring.source !== source)) return
    const stopped = ring
    ring = undefined
    stopped.cancel?.()
  }
  function startSound(source: FindHubRingSource, ms: number, done?: () => void): boolean {
    const tone = hostPorts.startTone
    if (!tone || ring) return false
    const sound: NonNullable<typeof ring> & { played?: boolean } = { source }
    const until = now() + ms
    ring = sound
    const pulse = async () => {
      if (pendingPulse) await pendingPulse
      if (ring !== sound) return
      const remaining = until - now()
      if (remaining <= 0) {
        silence(source)
        try {
          if (sound.played) done?.()
        } finally {
          publishSnapshot()
        }
        return
      }
      const duration = Math.min(250, remaining)
      const playing = Promise.resolve()
        .then(async () => {
          if (ring !== sound) return
          await tone(1500, duration)
          sound.played = true
        })
        .catch(() => {})
      pendingPulse = playing
      await playing
      if (pendingPulse === playing) pendingPulse = undefined
      if (ring === sound) sound.cancel = ports.schedule(play, Math.min(250, Math.max(0, until - now())))
    }
    const play = () => {
      sound.cancel = undefined
      void pulse().catch(() => {
        if (ring === sound) silence(source)
        publishSnapshot()
      })
    }
    try {
      sound.cancel = ports.schedule(play, 0)
    } catch {
      ring = undefined
      return false
    }
    return true
  }
  function stopRadio() {
    const radio = active
    active = undefined
    recoveryUntil = 0
    try {
      silence()
    } finally {
      radio?.shutdown()
    }
  }
  function disable() {
    try {
      try {
        preference.set(domain, 'enabled', false)
      } finally {
        stopRadio()
      }
      radioState = 'off'
      statusText = 'Radio off'
    } catch {
      show('fault', 'Find Hub radio could not be disabled')
      throw new Error('Find Hub radio could not be disabled')
    }
  }
  function resetOwner() {
    disable()
    store.saveBeacon()
    needsSync = false
    accountDeadline = 0
    motionDue = undefined
    preference.delete(domain, 'motionDue')
    show('off', 'Owner cleared / radio off')
  }
  function fault(message: string) {
    try {
      stopRadio()
    } catch {}
    show('fault', message)
  }

  class Accessory implements RadioEvents {
    radio?: FindHubRadio
    subscriptions: Partial<Record<string, Characteristic>> = {}
    rotation = new Rotation(random)
    fpRotation = new Rotation(random)
    pairUntil = 0
    motion?: DultMotion
    dult?: Dult
    beacon?: BeaconActions
    pair?: FastPair
    connection?: number
    address?: Uint8Array
    mode?: 'beacon' | 'account' | 'discoverable'
    currentEid?: EphemeralId
    eidTime?: number
    eidKey?: Uint8Array
    filter?: Uint8Array
    filterAddress?: Uint8Array
    filterKeys?: Uint8Array[]
    cancelReset?: TimerCancel
    cancelSnapshot?: TimerCancel

    onReady() {
      if (active !== this) return
      const radio = this.radio
      if (!radio) return
      try {
        radio.securityParameters = { bonding: false, encryption: false, mitm: false }
        this.subscriptions = {}
        this.pairUntil = now() + 300000
        const identity = new Uint8Array(radio.localAddress).reverse()
        const motionReady = () => !!hostPorts.sampleAccelerometer && !!hostPorts.motionReady?.()
        this.motion = new DultMotion({
          random: () => new DataView(random(4).slice().buffer).getUint32(0) / 0x100000000,
          sample: () => hostPorts.sampleAccelerometer?.(),
          ring: () => {
            if (ring) return true
            if (!startSound('motion', 1000)) throw new Error('Motion alert sound unavailable')
            return true
          },
          saveDue: (seconds) => {
            if (seconds === undefined) preference.delete(domain, 'motionDue')
            else preference.set(domain, 'motionDue', seconds)
            motionDue = seconds
          },
        })
        this.dult = new Dult({
          motionReady,
          modelId,
          manufacturer,
          model,
          firmwareVersion: 1,
          now,
          separated: () => store.beacon?.protection === true,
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
          startSound: (ms, done) => {
            silence('motion')
            return startSound('dult', ms, done)
          },
          stopSound: () => silence('dult'),
          indicate: (connection, bytes) => {
            if (connection === this.connection) this.send('nonOwner', bytes, true)
          },
        })
        this.beacon = new BeaconActions({
          crypto,
          now,
          clock,
          nonce: () => random(8),
          load: () => store.beacon,
          save: (state) => {
            if (state && !store.beacon) {
              checkpoint = clock()
              preference.set(domain, 'clock', checkpoint)
            }
            store.saveBeacon(state)
          },
          accountKeys: () => store.keys,
          ready: () => this.canProvision() && (!!store.beacon || now() < accountDeadline),
          recoveryConsent: () => now() < recoveryUntil,
          calibratedPower: power,
          eid: () => {
            if (!store.beacon) throw new Error('Find Hub owner unavailable')
            return this.currentEid?.identifier ?? crypto.eid(store.beacon.eik, clock()).identifier
          },
          ring: (ds, done) => {
            if (!startSound('beacon', ds * 100, done)) throw new Error('Speaker unavailable')
          },
          silence: () => silence('beacon'),
          notify: (bytes) => this.send('beaconActions', bytes),
        })
        if (privateKey && this.canProvision()) {
          this.pair = new FastPair({
            crypto,
            privateKey,
            now,
            random,
            addresses: () => (this.address ? [identity, this.address.slice().reverse()] : [identity]),
            pairingMode: () => !store.keys.length && now() < this.pairUntil,
            saveAccountKey: (key) => {
              store.addKey(key)
              if (!store.beacon && !accountDeadline) accountDeadline = now() + 300000
            },
          })
        }
        this.tryPublish(true)
      } catch {
        fault('BLE initialization failed')
      }
    }

    tryPublish(force = false) {
      try {
        this.publish(force)
      } catch {
        fault('BLE advertising failed')
      }
    }

    canProvision() {
      return (
        registered &&
        !!this.radio?.startPrivateAdvertising &&
        this.radio.writeAuthorizationEnabled &&
        this.dult?.ready &&
        !!hostPorts.startTone
      )
    }

    publish(force = false) {
      const radio = this.radio
      if (active !== this || !radio || !this.beacon || this.connection !== undefined) return
      const advertisePrivately = radio.startPrivateAdvertising
      if (!advertisePrivately || !this.canProvision()) {
        if (store.beacon) {
          fault('Provisioned / radio unavailable')
          return
        }
        if (now() >= this.pairUntil) {
          disable()
          publishSnapshot()
          return
        }
        if (!force) return
        // Deliberate local GATT smoke window. No model, account filter or location frame.
        radio.stopAdvertising()
        radio.startAdvertising({ advertisingData: { flags: 6 } })
        show('local-test', 'Local GATT test / no beacon')
        return
      }

      const state = store.beacon
      // The owner may be out of range when a lost tracker reboots. Keep sending
      // location frames while also advertising the owner's clock-sync filter.
      const sync = !!state && needsSync && Math.floor(now() / 1000) % 5 === 4
      if (!state && !store.keys.length && now() >= this.pairUntil) {
        disable()
        return
      }
      // Keep the same address throughout discovery and while the Seeker writes the EIK.
      if (!state && this.address && this.mode === (store.keys.length ? 'account' : 'discoverable') && !force) return
      const current = (sync && state?.protection ? this.fpRotation : this.rotation).update(
        clock(),
        !!state?.protection && !sync,
        !sync && state?.protection ? store.address : undefined,
      )
      const mode = state && !sync ? 'beacon' : store.keys.length ? 'account' : 'discoverable'
      if (!force && !current.changed && this.mode === mode) return
      radio.stopAdvertising()
      let data: Uint8Array | undefined
      let uuid = ports.fastPairUUID
      if (mode === 'beacon' && state) {
        uuid = ports.beaconUUID
        if (!this.currentEid || this.eidTime !== current.eidTime || this.eidKey !== state.eik) {
          this.currentEid = crypto.eid(state.eik, current.eidTime)
          this.eidTime = current.eidTime
          this.eidKey = state.eik
        }
        data = encodeAdvertisement(this.currentEid, state?.protection).subarray(7)
        if (
          state?.protection &&
          (!store.address ||
            current.addressSince !== store.address.addressSince ||
            !current.address.every((byte, i) => byte === store.address?.address[i]))
        ) {
          store.saveAddress(current)
        }
      } else if (mode === 'account') {
        if (this.filterAddress !== current.address || this.filterKeys !== store.keys) {
          this.filter = accountData(store.keys, random(2), crypto)
          this.filterAddress = current.address
          this.filterKeys = store.keys
        }
        data = this.filter
      } else {
        data = modelId
      }
      if (state || !this.address) this.address = current.address
      if (!data) throw new Error('Find Hub advertisement data unavailable')
      const advertisingData: Advertising['advertisingData'] = { flags: 6, serviceDataUUID16: { uuid, data } }
      if (mode !== 'beacon') advertisingData.txPowerLevel = power
      advertisePrivately.call(
        radio,
        {
          advertisingData,
          interval: mode === 'discoverable' ? { min: 160, max: 160 } : { min: 256, max: 256 },
        },
        this.address.slice().buffer,
      )
      this.mode = mode
      show(
        mode === 'beacon' ? 'beaconing' : mode === 'account' ? 'waiting-owner' : 'discoverable',
        mode === 'beacon'
          ? 'Find Hub beacon active'
          : mode === 'account'
            ? 'Waiting for owner'
            : 'Fast Pair discoverable',
      )
    }

    onConnected({ connection }: { connection: number }) {
      if (active !== this) return
      this.connection = connection
      this.radio?.stopAdvertising()
      show('connected', 'BLE connected')
    }

    onAuthenticated() {
      // This locator performs only application-layer Fast Pair. End unsolicited SMP sessions.
      if (active === this) this.radio?.disconnect()
    }

    onDisconnected() {
      this.pair?.disconnect()
      this.beacon?.disconnect()
      this.dult?.disconnect(this.connection)
      this.connection = undefined
      this.subscriptions = {}
      if (active === this) this.tryPublish(true)
    }

    onCharacteristicRead({ name }: Characteristic) {
      if (active !== this) return

      if (name === 'beaconActions') return this.beacon?.read().slice().buffer
    }

    onCharacteristicNotifyEnabled(characteristic: Characteristic) {
      this.subscriptions[characteristic.name] = characteristic
    }

    onCharacteristicNotifyDisabled({ name }: Characteristic) {
      delete this.subscriptions[name]
    }

    send(name: string, bytes: Uint8Array, indication = false) {
      const handle = this.subscriptions[name]
      if (handle && active === this && this.connection !== undefined)
        this.radio?.notifyValue(indication ? { ...handle, notify: 0 } : handle, bytes.slice().buffer)
    }

    onCharacteristicWriteRequest({ name }: Characteristic, value: ArrayBuffer) {
      if (name !== 'beaconActions' || active !== this || this.connection === undefined || !this.beacon) return 0x80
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
          preference.set(domain, 'enabled', false)
          this.cancelReset?.()
          this.cancelReset = ports.schedule(() => {
            if (active !== this) return
            try {
              resetOwner()
            } catch {
              fault('Owner reset failed')
            }
          }, 50)
        }
        // NimBLEがATT応答を待つ間にMODの購読処理から無線を閉じられないようにする
        this.cancelSnapshot ??= ports.schedule(() => {
          this.cancelSnapshot = undefined
          if (active === this) publishSnapshot()
        }, 0)
        return reply.slice().buffer
      } catch (error) {
        return typeof error === 'object' && error !== null && 'att' in error && typeof error.att === 'number'
          ? error.att
          : 0x0e
      }
    }
    onCharacteristicWritten({ name }: Characteristic, value: ArrayBuffer) {
      if (active !== this || this.connection === undefined) return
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
            if (this.subscriptions[name]) this.dult?.write(this.connection, bytes)
            break
        }
      } catch {}
      publishSnapshot()
    }

    shutdown() {
      this.cancelReset?.()
      this.cancelSnapshot?.()
      this.beacon?.disconnect()
      this.beacon?.stopRing(null)
      this.pair?.disconnect()
      this.dult?.reset()
      this.motion?.suspend()
      const radio = this.radio
      if (!radio) return
      try {
        radio.stopAdvertising()
        if (this.connection !== undefined) radio.disconnect()
      } finally {
        radio.close()
      }
    }
  }

  function enable() {
    if (active) return
    if (store.locked) throw new Error('Owner record unreadable')
    if (!vectorsPassed) throw new Error('Crypto self-test failed')
    const accessory = new Accessory()
    active = accessory
    try {
      accessory.radio = ports.createRadio(accessory)
      preference.set(domain, 'enabled', true)
    } catch {
      fault('BLE initialization failed')
      throw new Error('BLE initialization failed')
    }
    show('starting', 'Starting BLE')
  }

  const cancelTick = ports.repeat(() => {
    try {
      if (accountDeadline && now() >= accountDeadline && !store.beacon) {
        resetOwner()
        return
      }
      if (active?.beacon && !store.keys.length && now() >= active.pairUntil) {
        disable()
        publishSnapshot()
        return
      }
      if (store.beacon && (clock() - checkpoint) >>> 0 >= 3600) {
        checkpoint = clock()
        preference.set(domain, 'clock', checkpoint)
      }
      if (hostPorts.motionReady?.()) {
        try {
          active?.motion?.tick(clockBase * 1000 + elapsed(), !!store.beacon?.protection, motionDue)
        } catch {}
      }
      active?.tryPublish()
      publishSnapshot()
    } catch {
      fault('Find Hub radio maintenance failed')
    }
  }, 500)
  function mutate(action: () => void, message: string): Result<FindHubSnapshot, ModOperationError> {
    if (closed) return sessionClosed()
    try {
      action()
      publishSnapshot()
      return ok(snapshot)
    } catch {
      publishSnapshot()
      return unavailable(message)
    }
  }
  function close(): Result<void, ModOperationError> {
    if (closed) return ok(undefined)
    closed = true
    listeners.clear()
    try {
      try {
        cancelTick()
      } finally {
        stopRadio()
      }
      if (store.beacon && clock() !== checkpoint) preference.set(domain, 'clock', clock())
      show('off', 'Radio off')
      return ok(undefined)
    } catch {
      show('fault', 'Find Hub shutdown failed')
      return unavailable('Find Hub shutdown failed')
    } finally {
      release()
    }
  }
  return {
    deviceId,
    getSnapshot: () => snapshot,
    subscribe(listener) {
      const entry = (value: FindHubSnapshot) => listener(value)
      if (!closed) listeners.add(entry)
      return () => {
        listeners.delete(entry)
      }
    },
    enableRadio: () =>
      mutate(
        enable,
        store.locked
          ? 'Owner record unreadable'
          : !vectorsPassed
            ? 'Crypto self-test failed'
            : 'Find Hub radio could not be enabled',
      ),
    disableRadio: () => mutate(disable, 'Find Hub radio could not be disabled'),
    allowIdentify: () =>
      mutate(() => {
        if (!store.beacon || !active?.dult?.ready) throw new Error('Identify unavailable')
        active.dult.identify()
      }, 'Find Hub identify requires an active provisioned radio'),
    allowKeyRecovery: () =>
      mutate(() => {
        if (!store.beacon || !active?.beacon || !active.canProvision()) throw new Error('Key recovery unavailable')
        recoveryUntil = now() + 60000
      }, 'Find Hub key recovery requires an active provisioned radio'),
    eraseOwner: () => mutate(resetOwner, 'Find Hub owner could not be erased'),
    stopSound: () =>
      mutate(() => {
        try {
          active?.beacon?.stopRing()
          active?.dult?.stopByUser()
        } finally {
          silence()
        }
      }, 'Find Hub sound could not be stopped'),
    close,
    [Symbol.dispose]() {
      const result = this.close()
      if (!result.ok) throw new Error(result.error.message)
    },
  }
}
