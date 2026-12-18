import assert from 'node:assert/strict'
import test from 'node:test'
import { LiveSession } from './session.js'

function deferred() {
  let resolve, reject
  const promise = new Promise((a, b) => {
    resolve = a
    reject = b
  })
  return { promise, resolve, reject }
}
function fixture(overrides = {}) {
  const states = [],
    events = [],
    instances = []
  let connecting, closing, mute
  class Conversation {
    constructor(options) {
      this.options = options
      instances.push(this)
    }
    setVolume(value) {
      this.volume = value
    }
    async start() {
      if (connecting) await connecting.promise
    }
    async close() {
      events.push('native closing')
      if (closing) await closing.promise
      connecting?.reject(new Error('cancelled'))
      events.push('native closed')
      return { remoteFinalization: 'confirmed' }
    }
    async setMicrophoneMuted(value) {
      if (mute) await mute.promise
      this.muted = value
    }
  }
  const session = new LiveSession({
    createConversation: (options) => options,
    createPipeline: (options) => new Conversation(options),
    networkReady: Promise.resolve({ status: 'connected' }),
    openRealtimePerformance() {
      events.push('radio acquired')
      return { close: () => events.push('radio released') }
    },
    settings: { apiKey: 'unit-test-only', volume: 0.1, model: 'gpt-live-1', voice: 'marin' },
    onState: (state) => states.push(state),
    ...overrides,
  })
  return {
    session,
    states,
    events,
    instances,
    connectPending() {
      connecting = deferred()
      return connecting
    },
    closePending() {
      closing = deferred()
      return closing
    },
    mutePending() {
      mute = deferred()
      return mute
    },
  }
}

test('empty key and unavailable network never acquire audio or create a session', async () => {
  for (const overrides of [{ settings: { apiKey: '' } }, { networkReady: Promise.resolve({ status: 'skipped' }) }]) {
    const f = fixture(overrides)
    assert.equal(await f.session.start(), false)
    assert.equal(f.instances.length, 0)
    assert.deepEqual(f.events, [])
    assert.equal(f.session.active, undefined)
  }
})
test('start, acknowledged mute and close reuse Conversation and release only after native close', async () => {
  const f = fixture()
  f.session.settings.backendModel = 'test-backend-model'
  assert.equal(await f.session.start(), true)
  assert.equal(f.instances[0].volume, 0.1)
  assert.equal(f.instances[0].options.model, 'gpt-live-1')
  assert.deepEqual(f.instances[0].options.delegation, {
    kind: 'hosted',
    model: f.session.settings.backendModel,
  })
  assert.equal(await f.session.setMicrophoneMuted(true), true)
  const closing = f.closePending()
  const stop = f.session.stop()
  assert.equal(stop, f.session.stop())
  assert.equal(f.session.start(), f.session.active.starting)
  assert.ok(!f.events.includes('radio released'))
  closing.resolve()
  await stop
  assert.deepEqual(f.events, ['radio acquired', 'native closing', 'native closed', 'radio released'])
  assert.equal(f.session.active, undefined)
  assert.equal(f.states.at(-1), 'idle')
  assert.equal(await f.session.start(), true)
  assert.equal(f.instances.length, 2)
  await f.session.stop()
})
test('cancellation while Wi-Fi is pending cannot create a paid session after restart', async () => {
  const ready = deferred(),
    f = fixture({ networkReady: ready.promise })
  const old = f.session.start()
  await f.session.stop()
  const current = f.session.start()
  ready.resolve({ status: 'connected' })
  assert.equal(await old, false)
  assert.equal(await current, true)
  assert.equal(f.instances.length, 1)
  await f.session.stop()
})
test('stop during connection waits for native shutdown before a fresh start', async () => {
  const f = fixture(),
    connecting = f.connectPending(),
    closing = f.closePending()
  const start = f.session.start()
  await Promise.resolve()
  const stop = f.session.stop()
  assert.ok(f.session.active)
  assert.ok(!f.events.includes('radio released'))
  closing.resolve()
  await stop
  assert.equal(await start, false)
  connecting.promise.catch(() => {})
  assert.equal(f.session.active, undefined)
})
test('transport errors and remote close release audio/radio and permit manual reconnect', async () => {
  for (const event of ['error', 'closed']) {
    const f = fixture()
    await f.session.start()
    if (event === 'error') f.instances[0].options.onError(new Error('private provider detail'))
    else f.instances[0].options.onStateChanged('closed')
    await f.session.stop()
    assert.equal(f.session.active, undefined)
    assert.equal(f.events.filter((e) => e === 'radio released').length, 1)
    assert.equal(f.states.at(-1), event === 'error' ? 'error' : 'idle')
    await f.session.start()
    await f.session.stop()
  }
})
test('failed radio acquisition leaves the pipeline unopened', async () => {
  const f = fixture({
    openRealtimePerformance() {
      throw new Error('radio')
    },
  })
  assert.equal(await f.session.start(), false)
  assert.equal(f.instances.length, 0)
  assert.equal(f.session.active, undefined)
})

test('a late failed mute from a closed session cannot close its replacement', async () => {
  const f = fixture()
  await f.session.start()
  const pending = f.mutePending(),
    muting = f.session.setMicrophoneMuted(true)
  await f.session.stop()
  await f.session.start()
  pending.reject(new Error('old mute timeout'))
  assert.equal(await muting, false)
  assert.equal(f.session.active.pipeline, f.instances[1])
  await f.session.stop()
})

test('late error/closed callbacks from an old session cannot stop its replacement', async () => {
  const f = fixture()
  await f.session.start()
  const old = f.instances[0]
  await f.session.stop()
  await f.session.start()
  old.options.onError(new Error('late hangup failure'))
  old.options.onStateChanged('closed')
  assert.equal(f.session.active.pipeline, f.instances[1])
  assert.equal(f.states.at(-1), 'connected')
  await f.session.stop()
})

test('owned start returns a handle immediately and cancels pending network without owning audio', async () => {
  const ready = deferred()
  const f = fixture({ networkReady: ready.promise })
  const outcome = []
  const owned = f.session.startOwned((reason) => outcome.push(reason))
  await owned.close()
  ready.resolve({ status: 'connected' })
  await Promise.resolve()
  assert.deepEqual(f.events, [])
  assert.deepEqual(outcome, ['completed'])
  assert.equal(f.instances.length, 0)
})

test('owned close confirms local release and separately reports provider failures', async () => {
  const f = fixture()
  const outcome = []
  const owned = f.session.startOwned((reason) => outcome.push(reason))
  assert.equal(await f.session.active.starting, true)
  const pending = f.closePending()
  f.instances[0].options.onError(new Error('provider disconnected'))
  const closing = owned.close()
  assert.deepEqual(outcome, [])
  pending.resolve()
  await closing
  assert.deepEqual(outcome, ['error'])
  assert.deepEqual(f.events, ['radio acquired', 'native closing', 'native closed', 'radio released'])
})

test('owned close never certifies local audio release when the real pipeline close rejects', async () => {
  const f = fixture()
  const outcome = []
  const owned = f.session.startOwned((reason) => outcome.push(reason))
  await f.session.active.starting
  const pending = f.closePending()
  const closing = owned.close()
  pending.reject(new Error('native release failure'))
  await assert.rejects(closing, /release unconfirmed/)
  assert.deepEqual(outcome, ['error'])
  assert.ok(!f.events.includes('native closed'))
})

test('standby changes preserve mute and never reset lifecycle or act on a stale conversation', async () => {
  const readiness = [],
    connection = [],
    f = fixture({
      onState: (state, standby) => connection.push([state, standby]),
      onStandbyChanged: (standby) => readiness.push(standby),
    }),
    connecting = f.connectPending()
  const starting = f.session.start()
  await Promise.resolve()
  const old = f.instances[0].options
  old.onStandbyChanged(true)
  assert.deepEqual(readiness, [])
  connecting.resolve()
  assert.equal(await starting, true)
  assert.deepEqual(connection, [
    ['connecting', undefined],
    ['connected', true],
  ])
  assert.equal(await f.session.setMicrophoneMuted(true), true)
  old.onStandbyChanged(false)
  assert.deepEqual(readiness, [false])
  assert.equal(f.session.active.muted, true)
  assert.equal(f.instances.length, 1)
  const stopping = f.session.stop()
  old.onStandbyChanged(true)
  await stopping
  assert.equal(await f.session.start(), true)
  old.onStandbyChanged(true)
  assert.deepEqual(readiness, [false])
  assert.equal(f.session.active.standby, undefined)
  await f.session.stop()
})
