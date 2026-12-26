import assert from 'node:assert/strict'
import { registerHooks } from 'node:module'
import test from 'node:test'

const load = {
  net: 'export default {get: () => globalThis.museFixture.ssid}',
  'muse-live':
    'export const createLiveAccount = () => globalThis.museFixture.account(); export const createMuseLive = () => ({})',
  'muse-host-session': 'export const createHostMuseConversation = () => ({})',
  'muse-pairing/peripheral': 'export const createPairingPeripheral = (args) => globalThis.museFixture.peripheral(args)',
  'muse-pairing-native': `export default class {
      close() { globalThis.museFixture.nativeClosed++ }
    }
    export class AccountSession {
      static restore() { return globalThis.museFixture.account() }
      constructor() { return globalThis.museFixture.pairingAccount() }
    }`,
  'muse-setup-metadata': 'export default () => globalThis.museFixture.identity',
  'network-manager': 'export const getNetworkConnection = () => globalThis.museFixture.network',
  'network-state': 'export const NetworkConnectionState = { CONNECTED: 4 }',
  preference: 'export default {get: () => globalThis.museFixture.key}',
  'stackchan/voice/pipeline':
    'export const createConversationPipeline = (options) => globalThis.museFixture.pipeline(options)',
  'stackchan/voice/scope':
    'export const createVoiceScope = () => { const scope = new AbortController(); return Object.assign(scope, {dispose() {}}) }',
  time: 'export default { ticks: 0 }',
}
registerHooks({
  resolve(specifier, context, next) {
    if (specifier === 'muse-pairing/framing')
      return next(new URL('../pairing/framing.js', import.meta.url).href, context)
    if (specifier === 'muse-pairing/network')
      return next(new URL('../pairing/network.js', import.meta.url).href, context)
    if (specifier === 'muse-setup/pairing-controller')
      return next(new URL('../setup/pairing-controller.js', import.meta.url).href, context)
    if (load[specifier]) return next(`data:text/javascript,${encodeURIComponent(load[specifier])}`, context)
    return next(specifier, context)
  },
})
globalThis.trace = () => {}
const { createMuseConversationControl } = await import('../host-control.js')

function setup(realtime = false) {
  const states = []
  const gates = []
  const closed = []
  const progress = []
  const pending = Promise.withResolvers()
  let emit
  const fixture = {
    network: { state: 4 },
    commits: 0,
    identity: { setupComplete: true, nodeId: 'node' },
    key: 'placeholder',
    account: () => ({
      generation: 1,
      connectApproved: () => pending.promise,
      close() {
        closed.push('account')
        pending.reject(new Error('closed'))
      },
    }),
    nativeClosed: 0,
    valid: true,
    pairingAccount() {
      if (fixture.claimError) throw new Error('claim failed')
      return {
        current: (generation) => fixture.valid && generation === 5,
        commitApproved() {
          if (fixture.storageError) throw new Error('store failed')
          fixture.commits++
          return { saved: true }
        },
        connectApproved: () => pending.promise,
        close: () => closed.push('account'),
      }
    },
    peripheral({ onReady, onConfirmation, onProvision, onState }) {
      if (fixture.startError) throw new Error('start failed')
      fixture.disconnect = () => onState('disconnected')
      onReady()
      return {
        advertise() {
          fixture.confirm = onConfirmation
        },
        async confirmPhysical() {
          onProvision({ provisionReady: true, generation: 5 })
          return true
        },
        reportProgress(value) {
          progress.push(value)
          if (fixture.disconnectOn === value) fixture.disconnect()
          if (fixture.notifyError === value) throw new Error('notify failed')
          return true
        },
        close() {
          closed.push('pairing')
        },
      }
    },
    pipeline(options) {
      emit = options.onEvent
      return {
        setVolume(volume) {
          assert.equal(volume, 0.3)
        },
        async start() {
          assert.equal(options.microphoneMuted, true)
        },
        async setMicrophoneMuted(muted) {
          gates.push(muted)
          if (fixture.failMute === muted) throw new Error('audio unavailable')
        },
        async close() {
          closed.push('pipeline')
        },
      }
    },
  }
  globalThis.museFixture = fixture
  const control = createMuseConversationControl({
    realtime,
    microphone: {},
    speaker: {},
    volume: 0.3,
    onState(state) {
      states.push(state.phase)
    },
  })
  return {
    control,
    fixture,
    states,
    gates,
    closed,
    progress,
    resolve: () => pending.resolve({ prepared: true }),
    emit: (event) => emit(event),
  }
}

test('after a recoverable TTS failure another press can start a turn in the same call', async () => {
  const f = setup()
  const running = f.control.start()
  f.resolve()
  assert.equal(await running, true)
  assert.equal(await f.control.setTalking(true), true)
  assert.equal(await f.control.setTalking(false), true)
  assert.equal(await f.control.setTalking(true), false)
  f.emit({ type: 'error', code: 'provider_failed', fatal: false })
  assert.equal(await f.control.setTalking(true), true)
  assert.equal(await f.control.setTalking(false), true)
  f.emit({ type: 'output.level', value: 0.2 })
  f.emit({ type: 'turn.ended', status: 'completed' })
  assert.deepEqual(f.gates, [false, true, false, true])
  assert.deepEqual(f.states, [
    'connecting',
    'ready',
    'listening',
    'thinking',
    'ready',
    'listening',
    'thinking',
    'speaking',
    'ready',
  ])
  await f.control.end()
  assert.deepEqual(f.closed, ['pipeline', 'account'])
  assert.equal(f.control.snapshot().phase, 'idle')
})

test('ending before Muse account authentication closes the account and ignores its late result', async () => {
  const f = setup()
  const starting = f.control.start()
  await f.control.end()
  assert.equal(await starting, false)
  assert.deepEqual(f.closed, ['account'])
  assert.equal(f.control.snapshot().phase, 'idle')
})

test('a failed remote turn closes the audio lease and permits a fresh call', async () => {
  const f = setup()
  const starting = f.control.start()
  f.resolve()
  assert.equal(await starting, true)
  f.emit({ type: 'error', code: 'cancelled_unconfirmed', fatal: true })
  await f.control.end()
  assert.deepEqual(f.closed, ['pipeline', 'account'])
  assert.deepEqual(f.control.snapshot(), { phase: 'failed', error: 'cancelled_unconfirmed' })
  assert.equal(await f.control.start(), true)
  await f.control.close()
  assert.deepEqual(f.closed, ['pipeline', 'account', 'pipeline', 'account'])
})

test('Muse pairing reports authentication before closing BLE', async () => {
  const f = setup()
  f.fixture.identity = { setupComplete: false, sdkReady: true, nodeId: 'homelink-abcdef' }
  assert.equal(await f.control.startPairing(), true)
  f.fixture.confirm()
  assert.equal(await f.control.confirmPairing(), true)
  const saving = f.control.savePairing()
  assert.equal(f.control.snapshot().phase, 'pairing')
  assert.deepEqual(f.progress, ['wifi_connected'])
  assert.deepEqual(f.closed, [])
  f.resolve()
  assert.equal(await saving, true)
  assert.deepEqual(f.progress, ['wifi_connected', 'auth_ok'])
  assert.deepEqual(f.closed, ['account', 'pairing'])
  assert.equal(f.control.snapshot().phase, 'idle')
})

test('Muse rechecks host connectivity before committing and allows a fresh attempt', async () => {
  const f = setup()
  f.fixture.identity = { setupComplete: false, sdkReady: true, nodeId: 'homelink-abcdef' }
  for (const network of [undefined, { state: 5 }]) {
    assert.equal(await f.control.startPairing(), true)
    f.fixture.confirm()
    assert.equal(await f.control.confirmPairing(), true)
    f.fixture.network = network
    assert.equal(await f.control.savePairing(), false)
    assert.equal(f.control.snapshot().error, 'pairing_wifi_unavailable')
    assert.equal(f.fixture.commits, 0)
  }
  assert.deepEqual(f.progress, ['wifi_failed', 'wifi_failed'])
  assert.deepEqual(f.closed, ['account', 'pairing', 'account', 'pairing'])
  f.fixture.network = { state: 4 }
  await f.control.startPairing()
  f.fixture.confirm()
  await f.control.confirmPairing()
  f.resolve()
  assert.equal(await f.control.savePairing(), true)
  assert.equal(f.fixture.commits, 1)
})

async function review(f) {
  f.fixture.identity = { setupComplete: false, sdkReady: true, nodeId: 'homelink-abcdef' }
  assert.equal(await f.control.startPairing(), true)
  f.fixture.confirm()
  await f.control.confirmPairing()
  assert.equal(f.control.snapshot().phase, 'review')
}

test('Muse releases an invalid or disconnected BLE session before save and permits a retry', async () => {
  for (const disconnected of [true, false]) {
    const f = setup()
    await review(f)
    if (disconnected) f.fixture.disconnect()
    else f.fixture.valid = false
    assert.equal(await f.control.savePairing(), false)
    assert.equal(f.control.snapshot().error, 'pairing_failed')
    assert.equal(f.fixture.commits, 0)
    f.fixture.valid = true
    await review(f)
    assert.equal(f.fixture.nativeClosed, 1)
    assert.deepEqual(f.closed, ['account', 'pairing'])
    await f.control.close()
  }
})

test('Muse releases BLE on startup, claim and storage failures', async () => {
  const f = setup()
  f.fixture.identity = { sdkReady: true, nodeId: 'bad' }
  assert.equal(await f.control.startPairing(), false)
  f.fixture.identity.nodeId = 'homelink-abcdef'
  f.fixture.startError = true
  assert.equal(await f.control.startPairing(), false)
  assert.equal(f.fixture.nativeClosed, 1)
  f.fixture.startError = false
  f.fixture.claimError = true
  await f.control.startPairing()
  f.fixture.confirm()
  await f.control.confirmPairing()
  assert.equal(f.control.snapshot().error, 'pairing_failed')
  f.fixture.claimError = false
  await review(f)
  f.fixture.storageError = true
  f.fixture.notifyError = 'error_storage'
  assert.equal(await f.control.savePairing(), false)
  assert.equal(f.control.snapshot().error, 'pairing_save_failed')
  assert.equal(f.fixture.nativeClosed, 3)
  assert.deepEqual(f.closed, ['pairing', 'account', 'pairing'])
  assert.equal(f.fixture.commits, 0)
})

test('Muse preserves the saved account but distinguishes phone notification failure from completion', async () => {
  for (const failure of ['wifi_connected', 'auth_ok', 'disconnect']) {
    const f = setup()
    await review(f)
    f.fixture.notifyError = failure
    const saving = f.control.savePairing()
    if (failure === 'disconnect') f.fixture.disconnect()
    assert.equal(await f.control.savePairing(), false)
    f.resolve()
    assert.equal(await saving, false)
    assert.equal(f.control.snapshot().error, 'pairing_notify_failed')
    assert.equal(f.fixture.commits, 1)
    assert.deepEqual(f.closed, ['account', 'pairing'])
  }
})

test('BLE setup offers only the active connection without a password prompt after confirmation', async () => {
  const { createPairingSession } = await import('../pairing/session.js')
  const { frameRecord, createReceiver } = await import('../pairing/framing.js')
  const { fixture } = setup()
  const receiver = createReceiver()
  const replies = []
  let confirmed = false
  const session = createPairingSession({
    encode: (text) => new TextEncoder().encode(text),
    decode: (bytes) => new TextDecoder().decode(bytes),
    delay: async () => {},
    transport: {
      notify(buffer) {
        const record = receiver.push(buffer)
        if (record) replies.push(JSON.parse(new TextDecoder().decode(record)))
      },
    },
    native: {
      info: (ready) => JSON.stringify({ network_ready: ready }),
      hello: () => '{}',
      generation: () => 1,
      receive: () =>
        confirmed
          ? { kind: 'wifi_scan', generation: 1 }
          : { kind: 'finished', generation: 1, confirmationRequired: true },
      arm: () => 42,
      confirm(sequence) {
        assert.equal(sequence, 42)
        confirmed = true
        return 1
      },
      status: () => '{}',
      current: (generation) => generation === 1,
      scanResult: (_, json) => json,
    },
  })
  async function request(action) {
    const bytes = new TextEncoder().encode(JSON.stringify({ action }))
    for (const frame of frameRecord(bytes)) await session.receive(frame.buffer)
    return replies.pop()
  }
  const connected = fixture.network
  fixture.network = undefined
  assert.deepEqual(await request('get_device_info'), { network_ready: false })
  fixture.network = connected
  assert.deepEqual(await request('get_device_info'), { network_ready: true })
  await request('pairing_client_hello')
  await request('pairing_encrypted')
  assert.equal(await session.confirmPhysical(), true)
  fixture.ssid = 'Home'
  assert.deepEqual(await request('pairing_encrypted'), [{ ssid: 'Home', rssi: -40, secure: false }])
  fixture.ssid = undefined
  assert.deepEqual(await request('pairing_encrypted'), [{ ssid: 'Use current connection', rssi: -40, secure: false }])
  fixture.network = undefined
  assert.deepEqual(await request('pairing_encrypted'), [])
})

test('a disconnect during failure reporting releases BLE before save returns', async () => {
  for (const status of ['wifi_failed', 'error_storage']) {
    const f = setup()
    await review(f)
    f.fixture.disconnectOn = status
    if (status === 'wifi_failed') f.fixture.network = undefined
    else f.fixture.storageError = true
    assert.equal(await f.control.savePairing(), false)
    assert.equal(f.fixture.nativeClosed, 1)
    assert.deepEqual(f.closed, ['account', 'pairing'])
    assert.equal(f.fixture.commits, 0)
    await f.control.close()
  }
})

for (const muted of [false, true]) {
  test(`live Muse ends the call on microphone ${muted ? 'stop' : 'start'} failure and can redial`, async () => {
    const f = setup(true)
    f.resolve()
    assert.equal(await f.control.start(), true)
    if (muted) await f.control.setTalking(true)
    f.fixture.failMute = muted
    assert.equal(await f.control.setTalking(!muted), false)
    assert.deepEqual(f.closed, ['pipeline', 'account'])
    assert.equal(f.control.snapshot().phase, 'failed')
    f.fixture.failMute = undefined
    assert.equal(await f.control.start(), true)
    assert.equal(await f.control.setTalking(true), true)
    await f.control.end()
  })
}

test('late playback completion cannot swallow the release of a new press', async () => {
  const f = setup(true)
  f.resolve()
  await f.control.start()
  await f.control.setTalking(true)
  f.emit({ type: 'turn.started', turnId: 'one' })
  await f.control.setTalking(false)
  const next = f.control.setTalking(true)
  f.emit({ type: 'turn.ended', turnId: 'one', status: 'completed' })
  assert.equal(f.control.snapshot().phase, 'listening')
  await next
  assert.equal(await f.control.setTalking(false), true)
  assert.deepEqual(f.gates, [false, true, false, true])
  await f.control.end()
})

test('live Muse allows a press while speaking without a Gemini key or a second session', async () => {
  const f = setup(true)
  f.fixture.key = undefined
  const starting = f.control.start()
  f.resolve()
  assert.equal(await starting, true)
  await f.control.setTalking(true)
  f.emit({ type: 'turn.started' })
  assert.equal(f.control.snapshot().phase, 'listening')
  await f.control.setTalking(false)
  f.emit({ type: 'output.level', value: 0.5 })
  assert.equal(f.control.snapshot().phase, 'speaking')
  assert.equal(await f.control.setTalking(true), true)
  f.emit({ type: 'turn.ended', status: 'interrupted' })
  assert.equal(f.control.snapshot().phase, 'listening')
  await f.control.setTalking(false)
  assert.deepEqual(f.gates, [false, true, false, true])
  await f.control.end()
  assert.deepEqual(f.closed, ['pipeline', 'account'])
})
