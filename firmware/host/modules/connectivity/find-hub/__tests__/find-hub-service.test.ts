import assert from 'node:assert/strict'
import { createCipheriv, createDecipheriv, createECDH, createHash, createHmac } from 'node:crypto'
import { registerHooks } from 'node:module'
import { test } from 'node:test'
import type { Result } from 'stackchan-result'
import { bigEndian, computeEid } from '../crypto.js'
import type { Advertising, RadioEvents } from '../find-hub-radio.js'
import type { FindHubCrypto } from '../protocol-types.js'

const hooks = registerHooks({
  resolve(specifier, context, next) {
    if (specifier.startsWith('find-hub/')) {
      return next(new URL(`../${specifier.slice('find-hub/'.length)}.js`, import.meta.url).href, context)
    }
    return next(
      specifier === 'stackchan-result' ? new URL('../../../util/result.js', import.meta.url).href : specifier,
      context,
    )
  },
})
const { createFindHubService } = await import('../find-hub-service.js')
hooks.deregister()

function aes(key: Uint8Array, data: Uint8Array, decrypt: boolean) {
  const factory = decrypt ? createDecipheriv : createCipheriv
  const cipher = factory(`aes-${key.length * 8}-ecb`, key, null)
  cipher.setAutoPadding(false)
  return Buffer.concat([cipher.update(data), cipher.final()])
}
const crypto: FindHubCrypto = {
  sha256: (data) => createHash('sha256').update(data).digest(),
  hmac: (key, data) => createHmac('sha256', key).update(data).digest(),
  aesEncrypt: (key, data) => aes(key, data, false),
  aesDecrypt: (key, data) => aes(key, data, true),
  ecdh(privateKey, publicKey) {
    const curve = createECDH('prime256v1')
    curve.setPrivateKey(privateKey)
    return curve.computeSecret(Buffer.concat([Buffer.of(4), publicKey]))
  },
  eid(eik, clock) {
    return computeEid(eik, clock, {
      ...crypto,
      generatorX(scalar) {
        const curve = createECDH('secp160r1')
        curve.setPrivateKey(bigEndian(scalar, 21))
        return BigInt(`0x${curve.getPublicKey().subarray(1, 21).toString('hex')}`)
      },
    })
  },
}
const eik = new Uint8Array(32).fill(3)
const account = new Uint8Array(16).fill(4)
const owner = JSON.stringify({
  keys: [Array.from(account)],
  beacon: { eik: Array.from(eik), protection: true, skipRingAuth: false },
})
function value<T>(result: Result<T, unknown>): T {
  assert.equal(result.ok, true, JSON.stringify(result))
  if (!result.ok) throw Error('Expected success')
  return result.value
}

function fixture({ record, brokenCrypto = false }: { record?: string; brokenCrypto?: boolean } = {}) {
  const saved = new Map<string, unknown>()
  if (record !== undefined) saved.set('owner-v1', record)
  let now = 0
  const tasks = new Set<{ callback: () => void; at: number; period?: number }>()
  const task = (callback: () => void, delay: number, period?: number) => {
    const entry = { callback, at: now + delay, period }
    tasks.add(entry)
    return () => {
      tasks.delete(entry)
    }
  }
  let events: RadioEvents | undefined
  let closes = 0
  const advertising: Advertising[] = []
  const capability = createFindHubService({
    deviceId: 'test-id',
    domain: 'test',
    preference: {
      get: (_domain, key) => saved.get(key),
      set: (_domain, key, data) => {
        saved.set(key, data)
      },
      delete: (_domain, key) => {
        saved.delete(key)
      },
    },
    crypto: brokenCrypto ? { ...crypto, sha256: () => new Uint8Array(32) } : crypto,
    random: (length) => new Uint8Array(length).fill(5),
    now: () => now,
    schedule: task,
    repeat: (callback, period) => task(callback, period, period),
    createRadio: (callbacks) => {
      events = callbacks
      return {
        localAddress: new Uint8Array(6).fill(6).buffer,
        writeAuthorizationEnabled: true,
        securityParameters: { bonding: false, encryption: false, mitm: false },
        startAdvertising: (options) => {
          advertising.push(options)
        },
        startPrivateAdvertising: (options) => {
          advertising.push(options)
        },
        stopAdvertising() {},
        disconnect() {},
        notifyValue() {},
        close() {
          closes++
        },
      }
    },
    fastPairUUID: new ArrayBuffer(2),
    beaconUUID: new ArrayBuffer(2),
    settings: {
      modelId: new Uint8Array(3).fill(1),
      privateKey: new Uint8Array(32).fill(2),
      model: Uint8Array.of(65),
      manufacturer: Uint8Array.of(66),
      calibratedPower: -5,
    },
  })
  return {
    saved,
    capability,
    advertising,
    get events() {
      assert.ok(events)
      return events
    },
    get closes() {
      return closes
    },
    get timerCount() {
      return tasks.size
    },
    async tick(ms: number) {
      const until = now + ms
      for (;;) {
        const next = [...tasks].sort((a, b) => a.at - b.at)[0]
        if (!next || next.at > until) break
        now = next.at
        if (next.period) next.at += next.period
        else tasks.delete(next)
        next.callback()
        for (let microtask = 0; microtask < 8; microtask++) await Promise.resolve()
      }
      now = until
    },
  }
}

test('Find Hub holds one lease and closes radio, subscriptions, and timers once', async () => {
  const fx = fixture()
  const session = value(await fx.capability.open())
  assert.equal(session.getSnapshot().cryptoSelfTestPassed, true)
  assert.ok(Object.isFrozen(session.getSnapshot()))
  assert.deepEqual(await fx.capability.open(), {
    ok: false,
    error: { code: 'connectivity-failed', message: 'Find Hub session is already open' },
  })
  const states: string[] = []
  session.subscribe((snapshot) => states.push(snapshot.radioState))
  assert.equal(value(session.enableRadio()).radioState, 'starting')
  fx.events.onReady()
  assert.equal(session.getSnapshot().radioState, 'local-test')
  fx.events.onConnected({ connection: 1 })
  fx.events.onDisconnected()
  assert.equal(value(session.disableRadio()).radioState, 'off')
  assert.deepEqual(states, ['starting', 'local-test', 'connected', 'local-test', 'off'])
  assert.equal(value(session.enableRadio()).radioState, 'starting')
  session[Symbol.dispose]()
  session[Symbol.dispose]()
  value(session.close())
  assert.equal(fx.closes, 2)
  assert.equal(fx.timerCount, 0)
  for (const mutate of [
    session.enableRadio,
    session.disableRadio,
    session.allowIdentify,
    session.allowKeyRecovery,
    session.eraseOwner,
    session.stopSound,
  ]) {
    assert.deepEqual(mutate(), { ok: false, error: { code: 'context-closed', message: 'Find Hub session is closed' } })
  }
  value(await fx.capability.open()).close()
})

test('provisioned radio resumes, expires consent, rings through Host audio, and clears the owner', async () => {
  const fx = fixture({ record: owner })
  fx.saved.set('enabled', true)
  const tones: number[][] = []
  const session = value(
    await fx.capability.open(undefined, {
      motionReady: () => true,
      sampleAccelerometer: () => ({ x: 0, y: 0, z: 1 }),
      async startTone(hz, duration) {
        tones.push([hz, duration])
      },
    }),
  )
  assert.equal(session.getSnapshot().radioState, 'starting')
  fx.events.onReady()
  assert.equal(session.getSnapshot().radioState, 'beaconing')
  assert.equal(value(session.allowIdentify()).identifyActive, true)
  assert.equal(value(session.allowKeyRecovery()).recoveryActive, true)
  fx.events.onConnected({ connection: 1 })
  const characteristic = { name: 'beaconActions', handle: 1 }
  const challengeBytes = fx.events.onCharacteristicRead(characteristic)
  assert.ok(challengeBytes)
  const challenge = new Uint8Array(challengeBytes)
  const data = Uint8Array.of(1, 0, 20, 0)
  const header = Uint8Array.of(5, 12)
  const ringKey = crypto.sha256(Uint8Array.of(...eik, 2)).slice(0, 8)
  const tag = crypto.hmac(ringKey, Uint8Array.of(...challenge, ...header, ...data)).slice(0, 8)
  const request = Uint8Array.of(...header, ...tag, ...data).buffer
  assert.equal(fx.events.onCharacteristicWriteRequest(characteristic, request), 0xfd)
  fx.events.onCharacteristicNotifyEnabled(characteristic)
  assert.equal(fx.events.onCharacteristicWriteRequest(characteristic, request), 0x80)
  fx.events.onCharacteristicRead(characteristic)
  const ringStates: string[] = []
  session.subscribe((snapshot) => ringStates.push(snapshot.ringing))
  assert.ok(fx.events.onCharacteristicWriteRequest(characteristic, request) instanceof ArrayBuffer)
  assert.deepEqual(ringStates, [])
  await fx.tick(300)
  assert.equal(session.getSnapshot().ringing, 'beacon')
  assert.deepEqual(ringStates, ['beacon'])
  assert.deepEqual(tones, [
    [1500, 250],
    [1500, 250],
  ])
  assert.equal(value(session.stopSound()).ringing, 'none')
  await fx.tick(300000)
  assert.equal(tones.length, 2)
  assert.equal(session.getSnapshot().identifyActive, false)
  assert.equal(session.getSnapshot().recoveryActive, false)
  assert.equal(value(session.eraseOwner()).provisioned, false)
  assert.equal(session.getSnapshot().radioState, 'off')
  assert.equal(fx.saved.has('owner-v1'), false)
  assert.equal(fx.saved.get('enabled'), false)
  value(session.close())
})

test('crypto and corrupt owner failures block radio and explicit erase unlocks the record', async () => {
  const broken = fixture({ brokenCrypto: true })
  const session = value(await broken.capability.open())
  assert.equal(session.getSnapshot().cryptoSelfTestPassed, false)
  assert.equal(session.enableRadio().ok, false)
  assert.equal(session.getSnapshot().radioState, 'fault')
  value(session.close())

  const corrupt = fixture({ record: '{' })
  const locked = value(await corrupt.capability.open())
  assert.equal(locked.getSnapshot().ownerRecordLocked, true)
  assert.equal(locked.enableRadio().ok, false)
  assert.equal(locked.allowIdentify().ok, false)
  assert.equal(locked.allowKeyRecovery().ok, false)
  assert.equal(value(locked.eraseOwner()).ownerRecordLocked, false)
  assert.equal(value(locked.enableRadio()).radioState, 'starting')
  value(locked.close())
})

test('closing preserves radio preference and autoResume can be disabled for one lease', async () => {
  const fx = fixture({ record: owner })
  fx.saved.set('enabled', true)
  const paused = value(await fx.capability.open({ autoResume: false }))
  assert.equal(paused.getSnapshot().radioState, 'off')
  value(paused.close())
  const resumed = value(await fx.capability.open())
  assert.equal(resumed.getSnapshot().radioState, 'starting')
  value(resumed.close())
  assert.equal(fx.saved.get('enabled'), true)
})
