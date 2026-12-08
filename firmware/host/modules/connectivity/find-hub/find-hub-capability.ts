import Random from 'embedded:crypt/random'
import BLEServer from 'bleserver'
import { uuid } from 'btutils'
import crypto from 'find-hub/crypto-moddable'
import { deriveFindHubDeviceId } from 'find-hub/device-id'
import { createFindHubService } from 'find-hub/find-hub-service'
import getMacAddress from 'mac-address'
import config from 'mc/config'
import Preference from 'preference'
import Time from 'time'
import Timer from 'timer'
import type { FindHubRadio, RadioEvents } from './find-hub-radio.js'
import type { FindHubCapability } from './find-hub-types.js'

const domain = 'findhub-poc'

function fromHex(text: unknown, size: number) {
  if (typeof text !== 'string' || text.length !== size * 2 || /[^0-9a-f]/i.test(text)) return
  return Uint8Array.from(text.match(/../g) ?? [], (pair) => Number.parseInt(pair, 16))
}

function utf8(text: unknown) {
  return new Uint8Array(ArrayBuffer.fromString(typeof text === 'string' ? text : ''))
}

// NRPAとATT書き込み承認はFind Hub実験用のSDKパッチが提供する
const NativeRadio = BLEServer as unknown as new (options: { authorizeWrite: string }) => FindHubRadio

class AccessoryRadio extends NativeRadio implements RadioEvents {
  constructor(private readonly events: RadioEvents) {
    super({ authorizeWrite: 'beaconActions' })
  }

  onReady() {
    this.events.onReady()
  }
  onConnected(...args: Parameters<RadioEvents['onConnected']>) {
    this.events.onConnected(...args)
  }
  onAuthenticated() {
    this.events.onAuthenticated()
  }
  onDisconnected() {
    this.events.onDisconnected()
  }
  onCharacteristicRead(...args: Parameters<RadioEvents['onCharacteristicRead']>) {
    return this.events.onCharacteristicRead(...args)
  }
  onCharacteristicNotifyEnabled(...args: Parameters<RadioEvents['onCharacteristicNotifyEnabled']>) {
    this.events.onCharacteristicNotifyEnabled(...args)
  }
  onCharacteristicNotifyDisabled(...args: Parameters<RadioEvents['onCharacteristicNotifyDisabled']>) {
    this.events.onCharacteristicNotifyDisabled(...args)
  }
  onCharacteristicWritten(...args: Parameters<RadioEvents['onCharacteristicWritten']>) {
    this.events.onCharacteristicWritten(...args)
  }
  onCharacteristicWriteRequest(...args: Parameters<RadioEvents['onCharacteristicWriteRequest']>) {
    return this.events.onCharacteristicWriteRequest(...args)
  }
}

export function createFindHubCapability(): FindHubCapability {
  const rng = new Random({})
  const random = (length: number) => new Uint8Array(rng.read(length))
  const settings = (config.findHub ?? {}) as Record<string, unknown>
  const deviceId = deriveFindHubDeviceId({
    getMacAddress,
    sha256: crypto.sha256,
    randomBytes: random,
    preference: Preference,
    domain,
  })
  let elapsed = 0
  let ticks = Time.ticks
  return createFindHubService({
    deviceId,
    domain,
    preference: Preference,
    crypto,
    random,
    now() {
      const next = Time.ticks
      elapsed += Time.delta(ticks, next)
      ticks = next
      return elapsed
    },
    schedule(callback, delay) {
      const timer = Timer.set(callback, delay)
      return () => Timer.clear(timer)
    },
    repeat(callback, period) {
      const timer = Timer.repeat(callback, period)
      return () => Timer.clear(timer)
    },
    createRadio: (events) => new AccessoryRadio(events),
    fastPairUUID: uuid`FE2C`,
    beaconUUID: uuid`FEAA`,
    settings: {
      modelId: fromHex(settings.modelId, 3),
      privateKey: fromHex(settings.antiSpoofingKey, 32),
      manufacturer: utf8(settings.manufacturer),
      model: utf8(settings.model),
      calibratedPower: typeof settings.calibratedPower === 'number' ? settings.calibratedPower : undefined,
    },
  })
}
