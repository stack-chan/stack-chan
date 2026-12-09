import assert from 'node:assert/strict'
import { registerHooks } from 'node:module'
import { test } from 'node:test'
import type { MiniAppContext } from 'mini-app'
import type { LocalPeerCapability, LocalPeerSession } from '../../modules/connectivity/local-peer-types.js'
import type { ConversationEvent, VoiceSignal } from '../../modules/voice/contracts.js'
import type { StackchanContext } from '../capabilities.js'

const host = new URL('../../../../host/', import.meta.url)
const aliases: Record<string, string> = {
  'avatar-expression': 'modules/ui/state/avatar-expression.ts',
  'context-scope': 'app/context-scope.ts',
  'domain-values': 'modules/util/domain-values.ts',
  'effects/speech-balloon': 'app/__tests__/fakes/speech-balloon.ts',
  'experimental-mini-app-registration': 'app/experimental-mini-app-registration.ts',
  'face-state': 'modules/ui/state/face-state.ts',
  'gaze-tracking-state': 'modules/motion/internal/gaze-tracking-state.ts',
  'input-event': 'modules/input/input-event.ts',
  'local-peer-types': 'modules/connectivity/local-peer-types.ts',
  localization: 'modules/testing/fakes/localization.ts',
  'mac-address': 'modules/util/sim/mac-address.ts',
  modules: 'modules/testing/fakes/modules.ts',
  'mod-kit': 'app/mod-kit.ts',
  'mini-app': 'modules/ui/application/mini-app.ts',
  'motion-controller': 'modules/motion/motion-controller.ts',
  'owned-resources': 'app/owned-resources.ts',
  'realtime-qos': 'app/realtime-qos.ts',
  'runtime-audio': 'app/runtime-audio.ts',
  'runtime-camera': 'app/runtime-camera.ts',
  'runtime-input': 'app/runtime-input.ts',
  'runtime-lighting': 'app/runtime-lighting.ts',
  'runtime-ui': 'app/runtime-ui.ts',
  'screen-coordinator': 'modules/ui/application/screen-coordinator.ts',
  'stackchan-result': 'modules/util/result.ts',
  'stackchan-util': 'modules/util/stackchan-util.ts',
  'stackchan/voice/audio-arbiter': 'modules/voice/audio-arbiter.ts',
  'stackchan/voice/pipeline': 'modules/voice/pipeline.ts',
  'stackchan/voice/media': 'modules/voice/media.ts',
  'stackchan/voice/scope': 'modules/voice/scope.ts',
  time: 'modules/testing/fakes/time.ts',
  timer: 'modules/testing/fakes/timer.ts',
  'volume-model': 'modules/preferences/volume-model.ts',
}

class TestContainer {
  behavior = { setMain() {} }
}
class TestBehavior {}
const testModules = {
  'experimental-mini-app-piu': {},
  'piu/Timeline': {},
  'piu/MC': { Container: TestContainer, Application: TestContainer },
  'face-view': { FaceView: TestContainer, FaceMainTemplate: TestContainer },
  'mini-app-launcher': { MiniAppLauncher: TestContainer, createMiniAppViewport: (content: unknown) => content },
}
Object.assign(globalThis, { Behavior: TestBehavior, scopedContextTestModules: testModules })
const hooks = registerHooks({
  resolve(specifier, context, next) {
    if (Object.hasOwn(testModules, specifier)) {
      const exports = Object.keys(testModules[specifier])
        .map(
          (name) => `export const ${name} = globalThis.scopedContextTestModules[${JSON.stringify(specifier)}].${name};`,
        )
        .join('')
      return { url: 'data:text/javascript,' + encodeURIComponent(exports), shortCircuit: true }
    }
    return Object.hasOwn(aliases, specifier)
      ? { url: new URL(aliases[specifier], host).href, shortCircuit: true }
      : next(specifier, context)
  },
})
const { LocalPeerError } = await import(new URL(aliases['local-peer-types'], host).href)
const { default: TestTimer } = await import(new URL(aliases.timer, host).href)
const { resetModules } = await import(new URL(aliases.modules, host).href)
const { StackchanRuntimeInput } = await import('../runtime-input.js')
const { openModConversation } = await import(new URL('app/mod-conversation.ts', host).href)
const { StackchanRuntimeContext } = await import(new URL('app/runtime-context.ts', host).href)
const { AppController } = await import(new URL('modules/ui/application/app-controller.ts', host).href)
const { registerExperimentalMiniApps } = await import(new URL('app/experimental-mini-app-loader.ts', host).href)
const { defineMod } = await import(new URL('app/mod-kit.ts', host).href)
hooks.deregister()

function required<T>(value: T | undefined): T {
  assert.ok(value !== undefined)
  return value
}

function createContext(
  connectivity?: { localPeer?: LocalPeerCapability },
  overrides?: Partial<ConstructorParameters<typeof StackchanRuntimeContext>[0]>,
  options: {
    runtime?: object
    closeHandlers?: ReadonlyArray<() => void | Promise<void>>
    params?: Partial<ConstructorParameters<typeof StackchanRuntimeContext>[0]>
  } = {},
) {
  const { runtime = {}, closeHandlers = [], params = {} } = options
  return new StackchanRuntimeContext({
    driver: {},
    closeHandlers,
    ui: { isFaceForeground: false, showFace() {} },
    microphone: { stop() {} },
    speechPlayback: {},
    createVoiceRuntime: () => ({ microphone: { runtime }, speaker: { runtime } }),
    connectivity,
    ...overrides,
    ...params,
  })
}

test('audio exposes cancellation scopes and speech', () => {
  const { audio, conversation } = createContext()
  const scope = audio.createCancelScope()
  assert.equal(scope.signal.aborted, false)
  scope.abort()
  assert.equal(scope.signal.aborted, true)
  assert.equal('createScope' in audio, false)
  assert.equal(typeof audio.say, 'function')
  assert.equal('say' in conversation, false)
})

test('ui exposes drawer operations through drawer', () => {
  const { ui } = createContext()
  assert.equal(typeof ui.drawer.addDrawerButton, 'function')
  for (const method of [
    'update',
    'setDrawerButtons',
    'addDrawerButton',
    'removeDrawerButton',
    'setDrawerButtonState',
    'bindDrawerAction',
    'unbindDrawerAction',
  ]) {
    assert.equal(method in ui, false, `ui exposes ${method}`)
  }
})

function expectError(result: { ok: boolean; error?: { code: string } }, code: string) {
  assert.ok(!result.ok && result.error.code === code, `expected ${code}`)
}

function createMotionContext() {
  const torque: boolean[] = []
  const rotations: unknown[] = []
  const context = createContext(undefined, {
    driver: {
      setTorque(enabled: boolean, done?: () => void) {
        torque.push(enabled)
        done?.()
      },
      applyRotation(rotation: unknown, _time?: number, done?: () => void) {
        rotations.push(rotation)
        done?.()
      },
    },
  })
  return { context, torque, rotations }
}

const leasePose = { rotation: { y: 0.1, p: 0, r: 0 } }

test('await using releases temporary torque after applying a pose', async () => {
  const { context, torque, rotations } = createMotionContext()
  const scoped = context.createScopedContext()
  {
    const acquired = await scoped.motion.acquireTorque()
    assert.ok(acquired.ok)
    await using lease = acquired.value
    assert.equal((await lease.setPose(leasePose)).ok, true)
    assert.deepEqual(rotations, [leasePose.rotation])
    assert.deepEqual(torque, [true])
  }
  assert.deepEqual(torque, [true, false])
  assert.equal((await scoped.lifecycle.close()).ok, true)
  assert.deepEqual(torque, [true, false])
  await context.lifecycle.close()
})

test('a torque lease samples the driver and rejects feedback arriving after release', async () => {
  const rotation = { y: 0.3, p: -0.4, r: 0 }
  let respond: () => void
  const context = createContext(undefined, {
    driver: {
      setTorque(_enabled, done) {
        done?.()
      },
      applyRotation() {},
      getRotation(done) {
        respond = () => done({ success: true, value: rotation })
      },
    },
  })
  const acquired = await context.motion.acquireTorque()
  assert.ok(acquired.ok)
  const lease = acquired.value
  const first = lease.readRotation()
  respond()
  const sampled = await first
  assert.deepEqual(sampled, { ok: true, value: rotation })
  rotation.y = -0.5
  assert.equal(sampled.value.y, 0.3)
  const pending = lease.readRotation()
  await lease.close()
  respond()
  expectError(await pending, 'context-closed')
  await context.lifecycle.close()
})

test('yaw PWM commands require the owning torque lease and stop reaching the driver after release', async () => {
  const writes: (number[] | string)[] = []
  const context = createContext(undefined, {
    driver: {
      setTorque(_enable, done) {
        done?.()
      },
      applyRotation() {},
      getRotation() {},
      applyPitch(pitch, time, done) {
        writes.push([pitch, time])
        done()
      },
      restoreYawPWM(done) {
        writes.push('restore yaw mode')
        done()
      },
      writeYawPWM(velocity, done) {
        writes.push([velocity])
        done()
      },
    },
  })
  const acquired = await context.motion.acquireTorque()
  assert.ok(acquired.ok)
  const lease = acquired.value
  assert.ok((await lease.writeYawPWM(-1)).ok)
  assert.ok((await lease.setPitch(-0.5, 0.25)).ok)
  await lease.close()
  expectError(await lease.writeYawPWM(1), 'context-closed')
  expectError(await lease.setPitch(-0.5, 0.25), 'context-closed')
  assert.deepEqual(writes, [[-1], [-0.5, 0.25], 'restore yaw mode'])
  await context.lifecycle.close()
})

test('PWM ownership opens the free-yaw path and disables torque before any explicit restore', async () => {
  const operations: string[] = []
  const context = createContext(undefined, {
    driver: {
      applyRotation() {},
      getRotation() {},
      acquireYawPWM(done) {
        operations.push('free yaw')
        done()
      },
      restoreYawPWM(done) {
        operations.push('restore mode')
        done()
      },
      setTorque(on, done) {
        operations.push(on ? 'position on' : 'both off')
        done?.()
      },
    },
  })
  const scoped = context.createScopedContext()
  assert.ok((await context.motion.setTorque(true)).ok)
  const acquired = await scoped.motion.acquireTorque('yaw-pwm')
  assert.ok(acquired.ok)
  assert.deepEqual(operations, ['position on', 'free yaw'])
  assert.ok((await acquired.value.close()).ok)
  assert.deepEqual(operations, ['position on', 'free yaw', 'restore mode', 'both off'])
  await scoped.lifecycle.close()
  await context.lifecycle.close()
})

test('torque leases share motion ownership and close idempotently', async () => {
  const { context, torque, rotations } = createMotionContext()
  const [acquired, busy] = await Promise.all([context.motion.acquireTorque(), context.motion.acquireTorque()])
  assert.ok(acquired.ok)
  expectError(busy, 'motion-failed')
  assert.match(busy.ok ? '' : busy.error.message, /Motion is already owned/)
  const lease = acquired.value
  const closing = lease.close()
  assert.equal((await closing).ok, true)
  assert.equal((await lease.close()).ok, true)
  expectError(await lease.setPose(leasePose), 'context-closed')
  assert.deepEqual(rotations, [])
  assert.deepEqual(torque, [true, false])
  await context.lifecycle.close()
})

test('scope close releases temporary torque while the callback is still waiting', async () => {
  const { context, torque, rotations } = createMotionContext()
  const scope = context.createScopedContext()
  const entered = Promise.withResolvers<void>()
  const resume = Promise.withResolvers<void>()
  const moving = scope.motion.withTemporaryTorque(async (setPose) => {
    entered.resolve()
    await resume.promise
    return setPose(leasePose)
  })
  await entered.promise
  assert.deepEqual(torque, [true])
  assert.ok((await scope.lifecycle.close()).ok)
  assert.deepEqual(torque, [true, false])
  resume.resolve()
  expectError(await moving, 'context-closed')
  assert.deepEqual(rotations, [])
  assert.deepEqual(torque, [true, false])
  await context.lifecycle.close()
})

test('closing a scoped context releases its unclosed torque lease', async () => {
  const { context, torque } = createMotionContext()
  const scoped = context.createScopedContext()
  const acquired = await scoped.motion.acquireTorque()
  assert.ok(acquired.ok)
  assert.deepEqual(torque, [true])
  assert.equal((await scoped.lifecycle.close()).ok, true)
  assert.deepEqual(torque, [true, false])
  expectError(await acquired.value.setPose(leasePose), 'context-closed')
  await context.lifecycle.close()
})

for (const owner of ['root', 'scoped'] as const) {
  test(`closing the root releases an open ${owner} torque lease`, async () => {
    const { context, torque } = createMotionContext()
    const leaseContext = owner === 'root' ? context : context.createScopedContext()
    const acquired = await leaseContext.motion.acquireTorque()
    assert.ok(acquired.ok)
    assert.deepEqual(torque, [true])
    assert.deepEqual(await context.lifecycle.close(), { ok: true, value: undefined })
    assert.deepEqual(torque, [true, false])
    assert.equal((await acquired.value.close()).ok, true)
    assert.deepEqual(torque, [true, false])
  })
}

test('closing the root reports a driver failure releasing torque', async () => {
  const context = createContext(undefined, {
    driver: {
      setTorque(enabled: boolean, done?: (cause?: unknown) => void) {
        done?.(enabled ? undefined : new Error('Torque release failed'))
      },
    },
  })
  const acquired = await context.motion.acquireTorque()
  assert.ok(acquired.ok)
  expectError(await context.lifecycle.close(), 'lifecycle-failed')
  const released = await acquired.value.close()
  expectError(released, 'motion-failed')
  assert.match(released.ok ? '' : released.error.message, /Torque release failed/)
})

for (const owner of ['root', 'scoped'] as const) {
  test(`root shutdown waits for torque OFF during a pending ${owner} acquisition`, async () => {
    const enable = Promise.withResolvers<(cause?: unknown) => void>()
    const disable = Promise.withResolvers<(cause?: unknown) => void>()
    const context = createContext(undefined, {
      driver: {
        setTorque(value: boolean, done?: (cause?: unknown) => void) {
          assert.ok(done)
          ;(value ? enable : disable).resolve(done)
        },
      },
    })
    const leaseContext = owner === 'root' ? context : context.createScopedContext()
    const acquiring = leaseContext.motion.acquireTorque()
    const enabled = await enable.promise
    let closed = false
    const closing = context.lifecycle.close().then((result) => {
      closed = true
      return result
    })
    enabled()
    const disabled = await disable.promise
    await new Promise<void>((resolve) => setImmediate(resolve))
    assert.equal(closed, false)
    disabled(owner === 'scoped' ? new Error('Torque OFF failed') : undefined)
    expectError(await acquiring, 'context-closed')
    const result = await closing
    if (owner === 'scoped') {
      expectError(result, 'lifecycle-failed')
      assert.match(result.ok ? '' : result.error.message, /Torque OFF failed/)
    } else {
      assert.ok(result.ok)
    }
  })
}

test('a torque lease granted before context close is released if it has not reached the caller', async () => {
  const { context, torque } = createMotionContext()
  const acquiring = context.motion.acquireTorque()
  assert.deepEqual(torque, [true])
  const closing = context.lifecycle.close()
  expectError(await acquiring, 'context-closed')
  assert.deepEqual(torque, [true, false])
  await closing
})

test('local peer maps open failures and closes owned sessions', async () => {
  let closes = 0
  const device: LocalPeerSession = {
    async discover() {
      return []
    },
    async send() {
      throw new Error('unused')
    },
    async broadcast() {
      return { messageId: 'one' }
    },
    subscribe() {
      return () => {}
    },
    close() {
      closes++
    },
    [Symbol.dispose]() {
      this.close()
    },
  }
  const context = createContext({
    localPeer: {
      id: 'peer',
      async open({ service }) {
        if (service === 'unsupported') throw new LocalPeerError('not-supported', 'Transport unavailable')
        if (service === 'failed') throw new Error('Transport failed')
        return device
      },
    },
  })
  const peer = required(context.connectivity.localPeer)
  assert.equal(peer.id, 'peer')
  expectError(await peer.open({ service: 'unsupported' }), 'unsupported')
  expectError(await peer.open({ service: 'failed' }), 'connectivity-failed')
  const opened = await peer.open({ service: 'manual' })
  assert.ok(opened.ok)
  {
    using session = opened.value
    assert.deepEqual(await session.broadcast('message', null), { messageId: 'one' })
    assert.equal(closes, 0)
  }
  assert.equal(closes, 1)
  opened.value.close()
  assert.equal(closes, 1)
  let resolveOpen!: (session: LocalPeerSession) => void
  const delayed = createContext({
    localPeer: {
      id: 'delayed',
      open: () =>
        new Promise((resolve) => {
          resolveOpen = resolve
        }),
    },
  })
  const pending = required(delayed.connectivity.localPeer).open({ service: 'pending' })
  assert.equal((await delayed.lifecycle.close()).ok, true)
  resolveOpen(device)
  expectError(await pending, 'context-closed')
  assert.equal(closes, 2)
  expectError(await required(delayed.connectivity.localPeer).open({ service: 'after-close' }), 'context-closed')
})

test('camera is optional and context closure disposes an active session', async () => {
  const events: string[] = []
  const device = {
    start() {
      events.push('start')
    },
    stop() {
      events.push('stop')
    },
    close() {
      events.push('close')
    },
    async capture() {
      return undefined
    },
  }
  assert.equal(createContext().camera, undefined)
  assert.equal(createContext(undefined, { camera: { ...device, available: false } }).camera, undefined)
  const context = createContext(undefined, {
    camera: device,
    touchPanel: {
      start() {
        events.push('touch.start')
      },
      stop() {
        events.push('touch.stop')
      },
      close() {},
    },
  })
  const camera = required(context.camera)
  const opened = await camera.open()
  assert.ok(opened.ok)
  assert.equal((await context.lifecycle.close()).ok, true)
  expectError(await opened.value.capture(), 'lifecycle-failed')
  expectError(await camera.open(), 'context-closed')
  await opened.value.close()
  assert.deepEqual(events, ['touch.start', 'touch.stop', 'start', 'stop', 'touch.start', 'close'])
})

test('using closes and unregisters an HTTP listener', async () => {
  let listening = false
  let closes = 0
  resetModules({
    'http-server-service': {
      HttpServerService: class {
        port = 8080
        constructor() {
          assert.equal(listening, false)
          listening = true
        }
        close() {
          closes++
          listening = false
        }
      },
    },
  })
  const context = createContext()
  const prepared = context.connectivity.HttpServer.create({ routes: [] })
  assert.ok(prepared.ok)
  for (let i = 0; i < 2; i++) {
    const opened = prepared.value.start()
    assert.ok(opened.ok)
    using listener = opened.value
    assert.equal(listener.port, 8080)
    assert.equal(listening, true)
  }
  assert.equal(listening, false)
  assert.ok((await context.lifecycle.close()).ok)
  assert.equal(closes, 2)
})

test('await using releases a conversation audio lease', async () => {
  let leased = false
  let closes = 0
  const runtime = {
    async acquire() {
      assert.equal(leased, false)
      leased = true
      return {
        setInputEnabled() {},
        async close() {
          leased = false
        },
      }
    },
  }
  const provider = {
    async open() {
      return {
        setInputEnabled() {},
        async close() {
          closes++
          return { reason: 'aborted', remoteFinalization: 'not-required' }
        },
      }
    },
  }
  resetModules({
    'stackchan/voice': { CascadedConversation: { create: () => provider } },
    'mod-conversation': { openModConversation },
  })
  const context = createContext(undefined, {
    createVoiceRuntime: () => ({ microphone: { runtime }, speaker: { runtime } }),
  })
  const prepared = context.conversation.CascadedConversation.create({ provider: {} })
  assert.ok(prepared.ok)
  for (let i = 0; i < 2; i++) {
    const opened = await prepared.value.start()
    assert.ok(opened.ok)
    await using _session = opened.value
    assert.equal(leased, true)
  }
  assert.equal(leased, false)
  assert.ok((await context.lifecycle.close()).ok)
  assert.equal(closes, 2)
})

for (const mode of ['live', 'finite', 'web-radio', 'standalone-radio'] as const) {
  test(`await using releases ${mode} playback`, async () => {
    let playing = false
    let stops = 0
    const start = () => {
      assert.equal(playing, false)
      playing = true
    }
    const stop = async () => {
      if (playing) stops++
      playing = false
    }
    const media = {
      stop,
      async open() {
        start()
        return {
          state: 'playing' as const,
          progress: { position: 0, estimated: false, seekable: false },
          done: Promise.resolve('stopped' as const),
          setVolume() {},
          async pause() {},
          async resume() {},
          async seek() {},
          stop,
        }
      },
    }
    const webRadio = { state: 'playing' as const, start, setVolume() {}, stop }
    const context = createContext(undefined, mode === 'standalone-radio' ? { webRadio } : { media })
    const url = 'https://example.com/audio'
    const options = { signal: context.audio.createCancelScope().signal }
    for (let i = 0; i < 2; i++) {
      const opened =
        mode === 'live'
          ? await required(context.audio.media).open({ mode, url }, options)
          : mode === 'finite'
            ? await required(context.audio.media).open({ mode, url }, options)
            : await required(context.audio.webRadio).open({ url })
      assert.ok(opened.ok)
      await using session = opened.value
      assert.equal(session.state, 'playing')
      assert.equal(playing, true)
    }
    assert.equal(playing, false)
    assert.ok((await context.lifecycle.close()).ok)
    assert.equal(stops, 2)
  })
}

function captureConversation<Provider>(resolveProvider: (provider: Provider) => unknown = (provider) => provider) {
  const factory = { create: resolveProvider }
  resetModules({
    'stackchan/voice': { CascadedConversation: factory, getLiveConversation: () => factory },
    'mod-conversation': {
      async openModConversation({ conversation: provider, ...session }) {
        return { ok: true, value: { provider, ...session } }
      },
    },
  })
}

for (const name of ['CascadedConversation', 'LiveConversation']) {
  test(`${name}.create snapshots options and preserves adapter identities and accessors`, async () => {
    captureConversation()
    const stt = {}
    const signaling = {}
    let getterCalls = 0
    const provider = {
      voice: 'original',
      stt,
      signaling,
      get currentVoice() {
        return this.voice
      },
      set currentVoice(value: string) {
        this.voice = value
      },
      get agent() {
        getterCalls++
        throw new Error('provider getter accessed')
      },
    }
    const mediaBudget = { maxBufferedBytes: 4096, maxBufferedMs: 100 }
    const prepared = createContext().conversation[name].create({ provider, mediaBudget })
    assert.ok(prepared.ok && getterCalls === 0, 'create must defer provider getters')
    provider.voice = 'changed'
    provider.stt = {}
    provider.signaling = {}
    mediaBudget.maxBufferedBytes = 8192
    mediaBudget.maxBufferedMs = 200

    const started = await prepared.value.start()
    assert.ok(started.ok, 'conversation must start')
    const captured = started.value
    assert.ok(captured.provider.voice === 'original', 'start must use the original voice')
    assert.ok(
      captured.provider.stt === stt && captured.provider.signaling === signaling,
      'adapter identities must survive',
    )
    assert.ok(
      captured.mediaBudget.maxBufferedBytes === 4096 && captured.mediaBudget.maxBufferedMs === 100,
      'start must use the original media budget',
    )
    assert.ok(
      getterCalls === 0 && Object.getOwnPropertyDescriptor(captured.provider, 'agent')?.get,
      'provider getters must be preserved without evaluation',
    )
    assert.equal(captured.provider.currentVoice, 'changed')
    captured.provider.currentVoice = 'updated through setter'
    assert.equal(provider.voice, 'updated through setter')
  })
}

test('CascadedConversation.create preserves callable STT adapters', async () => {
  captureConversation()
  const stt = Object.assign(() => {}, { open() {} })
  const prepared = createContext().conversation.CascadedConversation.create({ provider: { stt } })
  assert.ok(prepared.ok)

  const started = await prepared.value.start()
  assert.ok(started.ok)
  assert.equal(started.value.provider.stt, stt)
  assert.equal(started.value.provider.stt.open, stt.open)
})

test('LiveConversation.create snapshots callable providers', async () => {
  captureConversation()
  const provider = Object.assign(() => {}, { apiKey: 'test', voice: 'before' })
  const prepared = createContext().conversation.LiveConversation.create({ provider })
  assert.ok(prepared.ok)
  provider.voice = 'after'

  const started = await prepared.value.start()
  assert.ok(started.ok)
  assert.equal(started.value.provider.voice, 'before')
  for (const key of ['call', 'apply', 'bind']) {
    assert.equal(started.value.provider[key], undefined)
  }
})

test('LiveConversation.create isolates the prepared provider from later Object.prototype additions', async () => {
  captureConversation()
  const prepared = createContext().conversation.LiveConversation.create({ provider: {} })
  assert.ok(prepared.ok)
  const key = Symbol('late provider property')
  try {
    Object.defineProperty(Object.prototype, key, { value: 'late addition', configurable: true })
    const started = await prepared.value.start()
    assert.ok(started.ok)
    assert.equal(started.value.provider[key], undefined)
  } finally {
    Reflect.deleteProperty(Object.prototype, key)
  }
})

test('CascadedConversation.create preserves unrelated provider triggers', async () => {
  captureConversation()
  const triggers = ['wake']
  const prepared = createContext().conversation.CascadedConversation.create({ provider: { triggers } })
  assert.ok(prepared.ok)

  const started = await prepared.value.start()
  assert.ok(started.ok)
  assert.equal(started.value.provider.triggers, triggers)
})

test('LiveConversation.create snapshots delegation and trigger settings', async () => {
  captureConversation()
  const tools = {}
  const provider = {
    apiKey: 'test',
    delegation: { kind: 'hosted', model: 'original model', instructions: 'original instructions', tools },
    triggers: [
      {
        type: 'decisions',
        event_type: 'session.input_transcript.delta',
        decisions: {
          questions: [
            {
              type: 'choice',
              name: 'action',
              instructions: 'Choose an action',
              choices: [{ value: 'original choice' }],
            },
          ],
        },
      },
    ],
  }
  const prepared = createContext().conversation.LiveConversation.create({ provider })
  assert.ok(prepared.ok)
  provider.delegation.model = 'changed model'
  provider.triggers[0].decisions.questions[0].choices[0].value = 'changed choice'

  const started = await prepared.value.start()
  assert.ok(started.ok)
  const captured = started.value.provider
  assert.equal(captured.delegation.model, 'original model')
  assert.equal(captured.delegation.tools, tools)
  assert.equal(captured.triggers[0].decisions.questions[0].choices[0].value, 'original choice')
})

test('LiveConversation.create snapshots class provider delegation and preserves private getters', async () => {
  class Provider {
    #voice = 'original voice'
    delegation = { kind: 'hosted', model: 'original model' }

    get voice() {
      return this.#voice
    }
  }
  const provider = new Provider()
  captureConversation()
  const prepared = createContext().conversation.LiveConversation.create({ provider })
  assert.ok(prepared.ok)
  provider.delegation.model = 'changed model'

  const started = await prepared.value.start()
  assert.ok(started.ok, started.error?.message)
  const captured = started.value
  assert.equal(captured.provider.delegation.model, 'original model')
  assert.equal(captured.provider.voice, 'original voice')
})

test('LiveConversation.create snapshots inherited provider data properties', async () => {
  const proto = { voice: 'original', delegation: { kind: 'hosted', model: 'original' } }
  captureConversation()
  const prepared = createContext().conversation.LiveConversation.create({ provider: Object.create(proto) })
  assert.ok(prepared.ok)
  proto.voice = 'changed'
  proto.delegation.model = 'changed'

  const started = await prepared.value.start()
  assert.ok(started.ok, started.error?.message)
  assert.equal(started.value.provider.voice, 'original')
  assert.equal(started.value.provider.delegation.model, 'original')
})

test('LiveConversation.create ignores delegation added to the provider prototype after create', async () => {
  const proto: { delegation?: { kind: string; model: string } } = {}
  captureConversation()
  const prepared = createContext().conversation.LiveConversation.create({ provider: Object.create(proto) })
  assert.ok(prepared.ok)
  proto.delegation = { kind: 'hosted', model: 'late' }

  const started = await prepared.value.start()
  assert.ok(started.ok, started.error?.message)
  assert.equal(started.value.provider.delegation, undefined)
})

test('LiveConversation.create preserves the receiver of an own provider callback', async () => {
  class Provider {
    #count = 0
    onTranscript = function (this: Provider) {
      return ++this.#count
    }
  }
  captureConversation()
  const prepared = createContext().conversation.LiveConversation.create({ provider: new Provider() })
  assert.ok(prepared.ok)

  const started = await prepared.value.start()
  assert.ok(started.ok, started.error?.message)
  assert.equal(started.value.provider.onTranscript(), 1)
  assert.equal(started.value.provider.onTranscript(), 2)
})

test('LiveConversation.create exposes non-enumerable own Live options when spread', async () => {
  class Provider {
    get internalPrototype() {
      return 'prototype'
    }
  }
  const onToolResult = () => 'callback result'
  const provider = Object.defineProperties(new Provider(), {
    instructions: { get: () => 'original instructions' },
    onToolResult: { value: onToolResult },
    internalOwn: { value: 'own' },
  })
  captureConversation((options: object) => ({ ...options }))
  const prepared = createContext().conversation.LiveConversation.create({ provider })
  assert.ok(prepared.ok)

  const started = await prepared.value.start()
  assert.ok(started.ok)
  const settings = started.value.provider
  assert.equal(settings.instructions, 'original instructions')
  assert.equal(settings.onToolResult(), 'callback result')
  assert.equal(Object.hasOwn(settings, 'internalOwn'), false)
  assert.equal(Object.hasOwn(settings, 'internalPrototype'), false)
})

test('LiveConversation.create snapshots the client delegation kind from a prototype getter', async () => {
  const delegate = {
    async run() {
      return []
    },
  }
  class ClientDelegation {
    delegate = delegate

    get kind() {
      return 'client' as const
    }
  }
  captureConversation()
  const provider = { delegation: new ClientDelegation() }
  const prepared = createContext().conversation.LiveConversation.create({ provider })
  assert.ok(prepared.ok)

  const started = await prepared.value.start()
  assert.ok(started.ok, started.error?.message)
  const captured = started.value.provider.delegation
  assert.deepEqual(captured, { kind: 'client', delegate })
  assert.equal(captured.delegate, delegate)
})

test('LiveConversation.create snapshots media budget limits from prototype getters', async () => {
  captureConversation()
  class MediaBudget {
    milliseconds = 100
    bytes = 4096
    get maxBufferedMs() {
      return this.milliseconds
    }
    get maxBufferedBytes() {
      return this.bytes
    }
  }
  const mediaBudget = new MediaBudget()
  const prepared = createContext().conversation.LiveConversation.create({ provider: {}, mediaBudget })
  assert.ok(prepared.ok)
  mediaBudget.milliseconds = 200
  mediaBudget.bytes = 8192

  const started = await prepared.value.start()
  assert.ok(started.ok)
  assert.deepEqual(started.value.mediaBudget, { maxBufferedMs: 100, maxBufferedBytes: 4096 })
})

test('LiveConversation.create returns an error when a media budget getter throws an unstringifiable value', () => {
  const { LiveConversation } = createContext().conversation
  const result = LiveConversation.create({
    provider: {},
    get mediaBudget() {
      throw Object.create(null)
    },
  })
  expectError(result, 'conversation-failed')
})

test('LiveConversation.create returns errors for invalid options and checks closure first', async () => {
  const context = createContext()
  const { LiveConversation } = context.conversation
  const unreadable = {
    get mediaBudget() {
      throw new Error('media budget unavailable')
    },
  }
  expectError(LiveConversation.create(undefined), 'conversation-failed')
  expectError(LiveConversation.create(null), 'conversation-failed')
  expectError(LiveConversation.create(unreadable), 'conversation-failed')
  expectError(LiveConversation.create({ provider: {}, mediaBudget: 100 }), 'conversation-failed')
  expectError(
    LiveConversation.create({
      provider: {},
      mediaBudget: {
        get maxBufferedMs() {
          throw new Error('media budget limit unavailable')
        },
      },
    }),
    'conversation-failed',
  )

  const closed = await context.lifecycle.close()
  assert.equal(closed.ok, true, closed.error?.message)
  expectError(LiveConversation.create(undefined), 'context-closed')
  expectError(LiveConversation.create(unreadable), 'context-closed')
})

for (const [method, path] of [
  ['constructor', '/'],
  ['GET', { startsWith: () => true }],
]) {
  test(`HttpServer.create rejects ${method} ${path} before constructing a server`, () => {
    let constructed = 0
    resetModules({
      'http-server-service': {
        HttpServerService: class {
          constructor() {
            constructed++
          }
        },
      },
    })
    const created = createContext().connectivity.HttpServer.create({ routes: [{ method, path, handle() {} }] })
    expectError(created, 'http-invalid-options')
    assert.equal(constructed, 0)
  })
}

function createButtonInput() {
  const rawButton = {
    pressed: false,
    read() {
      return Number(this.pressed)
    },
    onChanged() {},
    emit(pressed: boolean) {
      this.pressed = pressed
      this.onChanged()
    },
  }
  const input = new StackchanRuntimeInput({ button: { a: rawButton } })
  const button = input.button?.a
  assert.ok(button)
  return { input, button, rawButton }
}

test('button registrations run in order and can be removed independently', () => {
  const { button, rawButton } = createButtonInput()
  const calls: string[] = []
  const first = button.subscribe((event) => calls.push(`first:${event.kind}:${event.name}:${event.pressed}`))
  const sibling = () => calls.push('sibling')
  const second = button.subscribe(sibling)
  button.subscribe(sibling)

  rawButton.emit(true)
  assert.deepEqual(calls, ['first:button:a:true', 'sibling', 'sibling'])

  calls.length = 0
  second()
  second()
  rawButton.emit(false)
  assert.deepEqual(calls, ['first:button:a:false', 'sibling'])

  calls.length = 0
  first()
  rawButton.emit(true)
  assert.deepEqual(calls, ['sibling'])
})

test('button dispatch uses the registrations present when the event started', () => {
  const { button, rawButton } = createButtonInput()
  const calls: string[] = []
  button.subscribe(() => {
    calls.push('first')
    unsubscribeSibling()
  })
  const unsubscribeSibling = button.subscribe(() => calls.push('sibling'))
  button.subscribe(() => calls.push('last'))

  rawButton.emit(true)
  rawButton.emit(false)
  assert.deepEqual(calls, ['first', 'sibling', 'last', 'first', 'last'])
})

test('closing input clears button registrations', () => {
  const { input, button, rawButton } = createButtonInput()
  let events = 0
  const unsubscribe = button.subscribe(() => events++)
  rawButton.emit(true)
  assert.equal(events, 1)

  input.close()
  rawButton.emit(false)
  unsubscribe()
  button.subscribe(() => events++)
  rawButton.emit(true)
  assert.equal(events, 1)
})

test('using reports an HTTP listener close failure while close returns an Err', async () => {
  let failClose = true
  resetModules({
    'http-server-service': {
      HttpServerService: class {
        port = 8080
        close() {
          if (failClose) throw new Error('HTTP close failed')
        }
      },
    },
  })
  const context = createContext()
  const prepared = context.connectivity.HttpServer.create({ routes: [] })
  assert.ok(prepared.ok)
  const opened = prepared.value.start()
  assert.ok(opened.ok)
  assert.throws(
    () => {
      using listener = opened.value
      assert.equal(listener.port, 8080)
    },
    { message: /HTTP close failed/, code: 'lifecycle-failed' },
  )
  expectError(opened.value.close(), 'lifecycle-failed')
  failClose = false
  assert.ok((await context.lifecycle.close()).ok)
})

function scopedFixture() {
  const events: string[] = []
  const effects = new Set<unknown>()
  const buttons = new Set<string>()
  const actions = new Map<string, (value?: string) => void>()
  const { rawButton } = createButtonInput()
  resetModules({
    'http-server-service': {
      HttpServerService: class {
        close() {
          events.push('http')
        }
      },
    },
  })
  const root = createContext(undefined, {
    button: { a: rawButton },
    ui: {
      isFaceForeground: false,
      showFace() {},
      addDrawerButton: ({ key }) => buttons.add(key),
      removeDrawerButton: (key) => {
        buttons.delete(key)
        events.push(key)
      },
      bindDrawerAction: (key, callback) => !!actions.set(key, callback),
      unbindDrawerAction: (key) => actions.delete(key),
      addEffect: (effect) => effects.add(effect),
      removeEffect: (effect) => {
        effects.delete(effect)
        events.push('balloon')
      },
    },
    camera: {
      start() {},
      stop() {
        events.push('camera')
      },
      close() {},
      async capture() {
        return undefined
      },
    },
  })
  return { root, events, buttons, actions, effects, rawButton }
}

for (const mode of ['close', 'throw', 'reject'] as const) {
  test(`scoped MOD cleans up acquired resources in LIFO order on ${mode}`, async () => {
    const { root, events, buttons, actions, effects, rawButton } = scopedFixture()
    let scoped!: StackchanContext
    let presses = 0
    const setup = (context: StackchanContext) => {
      scoped = context
      context.lifecycle.signal.addEventListener('abort', () => {
        assert.equal(context.lifecycle.closed, true)
        events.push('abort')
      })
      context.ui.drawer.addDrawerButton({
        key: 'drawer',
        label: 'Drawer',
        callback: (value) => events.push(required(value)),
      })
      actions.get('drawer')?.('choice')
      context.ui.showBalloon('Scoped')
      required(context.input.button?.a).subscribe(() => presses++)
      const prepared = context.connectivity.HttpServer.create({ routes: [] })
      assert.ok(prepared.ok)
      assert.ok(prepared.value.start().ok)
      context.lifecycle.onClose(() => {
        events.push('cleanup')
      })
      rawButton.emit(true)
      if (mode === 'throw') throw new Error('setup failed')
    }
    const mod = defineMod({
      setup(context) {
        setup(context)
        return required(context.camera)
          .open()
          .then((opened) => {
            assert.ok(opened.ok)
            if (mode === 'reject') throw new Error('setup failed')
          })
      },
    })
    const start = async () => mod.onContextCreated?.(root, { config: {} as never })
    if (mode === 'close') {
      await start()
      assert.deepEqual([...buttons], ['drawer'])
      assert.equal(effects.size, 1)
      assert.equal(scoped.lifecycle.closed, false)
      assert.equal(scoped.lifecycle.signal.aborted, false)
      await mod.onClose?.()
      await mod.onClose?.()
    } else {
      await assert.rejects(start, /setup failed/)
    }
    assert.equal(scoped.lifecycle.closed, true)
    assert.equal(scoped.lifecycle.signal.aborted, true)
    assert.equal(buttons.size, 0)
    assert.equal(effects.size, 0)
    rawButton.emit(false)
    assert.equal(presses, 1)
    assert.deepEqual(events, [
      'choice',
      'abort',
      ...(mode === 'throw' ? [] : ['camera']),
      'cleanup',
      'http',
      'balloon',
      'drawer',
    ])
    assert.ok((await root.lifecycle.close()).ok)
  })
}

test('scoped UI handles preserve newer drawers and balloons, and release an early removal once', async () => {
  const { root, events, buttons, effects } = scopedFixture()
  const first = root.createScopedContext()
  const second = root.createScopedContext()
  const oldButton = first.ui.drawer.addDrawerButton({ key: 'same', label: 'Old', callback() {} })
  const oldBalloon = first.ui.showBalloon('Old')
  second.ui.drawer.addDrawerButton({ key: 'same', label: 'New', callback() {} })
  const balloon = second.ui.showBalloon('New')
  const currentEffect = [...effects][0]
  oldButton[Symbol.dispose]()
  oldBalloon[Symbol.dispose]()
  assert.ok((await first.lifecycle.close()).ok)
  assert.deepEqual([...buttons], ['same'])
  assert.deepEqual([...effects], [currentEffect])
  balloon[Symbol.dispose]()
  assert.ok((await second.lifecycle.close()).ok)
  assert.deepEqual(events, ['balloon', 'same'])
  assert.ok((await root.lifecycle.close()).ok)
})

test('closing the runtime closes child contexts before runtime callbacks', async () => {
  const root = createContext()
  const first = root.createScopedContext()
  const events: string[] = []
  first.lifecycle.onClose(() => {
    events.push('child')
  })
  root.lifecycle.onClose(() => {
    events.push('root')
  })
  assert.ok((await root.lifecycle.close()).ok)
  assert.deepEqual(events, ['child', 'root'])
})

test('a scoped context logs through newline-terminated trace calls', async (t) => {
  const original = globalThis.trace
  const events: string[] = []
  globalThis.trace = ((message: string) => {
    events.push(message)
  }) as typeof trace
  t.after(() => {
    globalThis.trace = original
  })
  const root = createContext()
  const { log } = root.createScopedContext()
  log.info('information')
  log.warn('warning')
  log.error('failure\n')
  log.debug('details')
  assert.deepEqual(events, ['information\n', '[warn] warning\n', '[error] failure\n', '[debug] details\n'])
  await root.lifecycle.close()
})

test('Mini-App exit, create failure, and synchronous close release only the Mini-App resources', async (t) => {
  const original = globalThis.trace
  globalThis.trace = (() => {}) as typeof trace
  t.after(() => {
    globalThis.trace = original
  })
  const controller = new AppController()
  controller.onCreate({ width: 320, height: 240, empty() {}, add() {} } as never, {} as never)
  const { rawButton } = createButtonInput()
  const root = createContext(undefined, { button: { a: rawButton }, ui: controller })
  const parent = root.createScopedContext()
  let parentPresses = 0
  let miniPresses = 0
  required(parent.input.button?.a).subscribe(() => parentPresses++)
  for (const exit of ['normal', 'throw', 'sync'] as const) {
    let mini!: StackchanContext
    const owner = exit === 'normal' ? root : parent
    const unregister = owner.ui.miniApps.register({
      id: exit,
      title: exit,
      create(app) {
        assert.ok(app.context)
        mini = app.context
        required(mini.input.button?.a).subscribe(() => miniPresses++)
        rawButton.emit(true)
        if (exit === 'throw') throw new Error('create failed')
        if (exit === 'sync') {
          app.close()
          assert.ok(mini.lifecycle.closed)
        }
        return new TestContainer() as never
      },
    })
    assert.equal(controller.launchMiniApp(exit), exit !== 'throw')
    if (exit === 'normal') controller.exitMiniApp()
    assert.ok(mini.lifecycle.closed)
    assert.ok(mini.lifecycle.signal.aborted)
    assert.ok((await mini.lifecycle.close()).ok)
    rawButton.emit(false)
    if (owner === root) unregister()
  }
  assert.equal(miniPresses, 3)
  assert.equal(parentPresses, 6)
  assert.equal(parent.lifecycle.closed, false)
  assert.ok((await parent.lifecycle.close()).ok)
  assert.equal(controller.launchMiniApp('throw'), false)
  assert.equal(controller.launchMiniApp('sync'), false)
  await root.lifecycle.close()
})

test('scope close stops a pending camera and drains earlier cleanups before permission settles', {
  timeout: 1000,
}, async () => {
  const events: string[] = []
  const { promise: starting, resolve: finishStart } = Promise.withResolvers<void>()
  const root = createContext(undefined, {
    camera: {
      start: () => starting,
      stop() {
        events.push('stop')
      },
      close() {},
      async capture() {
        return undefined
      },
    },
  })
  const scope = root.createScopedContext()
  scope.lifecycle.onClose(() => {
    events.push('cleanup')
  })
  const opening = required(scope.camera).open()
  await Promise.resolve()
  try {
    assert.ok((await scope.lifecycle.close()).ok)
    expectError(await opening, 'context-closed')
    assert.deepEqual(events, ['stop', 'cleanup'])
  } finally {
    finishStart()
  }
  assert.ok((await root.lifecycle.close()).ok)
  assert.deepEqual(events, ['stop', 'cleanup'])
})

test('experimental archive mini-apps launch without access to the host context', async (t) => {
  const original = globalThis.trace
  globalThis.trace = (() => {}) as typeof trace
  t.after(() => {
    globalThis.trace = original
  })
  const controller = new AppController()
  controller.onCreate({ width: 320, height: 240, empty() {}, add() {} } as never, {} as never)
  const root = createContext(undefined, { ui: controller })
  let received: StackchanContext | undefined
  let cleaned = false
  registerExperimentalMiniApps(
    {
      definitions: [
        {
          id: 'archive',
          title: 'Archive',
          create(app: MiniAppContext) {
            received = app.context
            app.scope.own(() => {
              cleaned = true
            })
            return new TestContainer() as never
          },
        },
      ],
    },
    root.ui.miniApps,
  )
  assert.equal(controller.launchMiniApp('archive'), true)
  controller.exitMiniApp()
  assert.equal(received, undefined)
  assert.equal(cleaned, true)
  await root.lifecycle.close()
})

test('mini-app replacement drains synchronous cleanup before creating the next app', async () => {
  const controller = new AppController()
  controller.onCreate({ width: 320, height: 240, empty() {}, add() {} } as never, {} as never)
  const root = createContext(undefined, { ui: controller })
  const parent = root.createScopedContext()
  const events: string[] = []
  parent.ui.miniApps.register({
    id: 'first',
    title: 'First',
    create(app) {
      assert.ok(app.context)
      app.context.lifecycle.signal.addEventListener('abort', () => events.push('abort'))
      app.scope.own(() => events.push('first cleanup'))
      app.scope.own(() => events.push('second cleanup'))
      return new TestContainer() as never
    },
  })
  parent.ui.miniApps.register({
    id: 'second',
    title: 'Second',
    create() {
      events.push('create')
      return new TestContainer() as never
    },
  })
  assert.equal(controller.launchMiniApp('first'), true)
  assert.equal(controller.launchMiniApp('second'), true)
  assert.deepEqual(events, ['abort', 'second cleanup', 'first cleanup', 'create'])
  await root.lifecycle.close()
})

test('conversation startup releases the audio lease when the scope closes before handoff', async () => {
  let leased = false
  let closes = 0
  const runtime = {
    async acquire() {
      leased = true
      return {
        setInputEnabled() {},
        async close() {
          leased = false
        },
      }
    },
  }
  const provider = {
    async open() {
      return {
        setInputEnabled() {},
        async close() {
          closes++
          return { reason: 'aborted', remoteFinalization: 'not-required' }
        },
      }
    },
  }
  const root = createContext(undefined, {
    createVoiceRuntime: () => ({ microphone: { runtime }, speaker: { runtime } }),
  })
  const scope = root.createScopedContext()
  resetModules({
    'stackchan/voice': { CascadedConversation: { create: () => provider } },
    'mod-conversation': {
      async openModConversation(...args: Parameters<typeof openModConversation>) {
        const result = await openModConversation(...args)
        assert.ok(result.ok)
        assert.equal(leased, true)
        void scope.lifecycle.close()
        return result
      },
    },
  })
  const prepared = scope.conversation.CascadedConversation.create({ provider: {} })
  assert.ok(prepared.ok)
  expectError(await prepared.value.start(), 'context-closed')
  assert.ok((await scope.lifecycle.close()).ok)
  assert.equal(leased, false)
  assert.equal(closes, 1)
  await root.lifecycle.close()
})

test('settled media sessions detach from the scope while active sessions are closed', async () => {
  const stopCalls: number[] = []
  const playbacks = Array.from({ length: 3 }, () => Promise.withResolvers<'ended'>())
  let next = 0
  const root = createContext(undefined, {
    media: {
      async open() {
        const index = next++
        return {
          state: 'playing' as const,
          progress: { position: 0, estimated: false, seekable: false },
          done: playbacks[index].promise,
          setVolume() {},
          async stop() {
            stopCalls.push(index)
          },
        }
      },
      async stop() {},
    },
  })
  const scope = root.createScopedContext()
  for (const playback of playbacks) {
    const opened = await required(scope.audio.media).open(
      { mode: 'live', url: 'https://example.com/audio' },
      {
        signal: scope.lifecycle.signal,
      },
    )
    assert.ok(opened.ok)
    if (playback === playbacks[0]) {
      playback.resolve('ended')
      await opened.value.done
    } else if (playback === playbacks[1]) {
      playback.reject(new Error('playback failed'))
      await assert.rejects(opened.value.done, /playback failed/)
    }
  }
  assert.ok((await scope.lifecycle.close()).ok)
  assert.deepEqual(stopCalls, [2])
  await root.lifecycle.close()
})

test('scoped touch-panel close removes only its own callbacks', async () => {
  const listeners = new Set<() => void>()
  let hardwareCloses = 0
  const panel = {
    onEvent: undefined as (() => void) | undefined,
    start() {},
    close() {
      hardwareCloses++
      listeners.clear()
      this.onEvent = undefined
    },
    subscribe(listener: () => void) {
      listeners.add(listener)
      return () => {
        listeners.delete(listener)
      }
    },
  }
  const root = createContext(undefined, { touchPanel: panel })
  const first = root.createScopedContext()
  const second = root.createScopedContext()
  const departing = required(first.input.touchPanel)
  const replacement = required(second.input.touchPanel)
  const events: string[] = []
  const shared = () => events.push('onEvent')
  departing.onEvent = shared
  departing.subscribe(() => events.push('departing'))
  replacement.onEvent = shared
  replacement.subscribe(() => events.push('replacement'))

  departing.close()
  assert.ok((await first.lifecycle.close()).ok)
  departing.close()
  departing.onEvent = () => events.push('stale assignment')
  panel.onEvent?.()
  for (const listener of listeners) listener()
  assert.deepEqual(events, ['onEvent', 'replacement'])
  assert.equal(hardwareCloses, 0)

  assert.ok((await second.lifecycle.close()).ok)
  assert.equal(panel.onEvent, undefined)
  assert.equal(listeners.size, 0)
  await root.lifecycle.close()
})

test('scoped input delivery stops as soon as close begins', async () => {
  const { rawButton } = createButtonInput()
  const panelListeners = new Set<() => void>()
  const root = createContext(undefined, {
    button: { a: rawButton },
    touchPanel: {
      start() {},
      close() {},
      subscribe(listener: () => void) {
        panelListeners.add(listener)
        return () => panelListeners.delete(listener)
      },
    },
  })
  const scope = root.createScopedContext()
  const events: string[] = []
  const parentButton = root.input.button?.a
  const parentPanel = root.input.touchPanel
  assert.ok(parentButton && parentPanel)
  parentButton.subscribe(() => events.push('parent button'))
  parentPanel.subscribe(() => events.push('parent touch'))
  const scopedButton = scope.input.button?.a
  const scopedPanel = scope.input.touchPanel
  assert.ok(scopedButton && scopedPanel)
  let unsubscribe = () => {}
  scopedButton.subscribe(() => {
    events.push('scope first')
    unsubscribe()
  })
  unsubscribe = scopedButton.subscribe(() => events.push('scope second'))
  scopedPanel.subscribe(() => events.push('scope touch'))
  const emit = (pressed: boolean) => {
    rawButton.emit(pressed)
    for (const listener of [...panelListeners]) listener()
  }
  emit(true)
  assert.deepEqual(events.splice(0), ['parent button', 'scope first', 'scope second', 'parent touch', 'scope touch'])

  const drain = Promise.withResolvers<void>()
  scope.lifecycle.onClose(() => drain.promise)
  const closing = scope.lifecycle.close()
  emit(false)
  assert.deepEqual(events, ['parent button', 'parent touch'])
  drain.resolve()
  assert.ok((await closing).ok)
  await root.lifecycle.close()
})

test('scoped motion rejects work during cleanup and cannot disable a replacement torque lease', async () => {
  const torque: boolean[] = []
  const rotations: unknown[] = []
  let poseReads = 0
  const context = createContext(undefined, {
    driver: {
      setTorque(enabled: boolean, done?: () => void) {
        torque.push(enabled)
        done?.()
      },
      applyRotation(rotation: unknown, _time?: number, done?: () => void) {
        rotations.push(rotation)
        done?.()
      },
      getRotation(done: (result: { success: false }) => void) {
        poseReads++
        done({ success: false })
      },
    },
  })
  const scope = context.createScopedContext()
  const drain = Promise.withResolvers<void>()
  scope.lifecycle.onClose(() => drain.promise)
  const closing = scope.lifecycle.close()
  expectError(await scope.motion.setPose(leasePose), 'context-closed')
  expectError(await scope.motion.setTorque(true), 'context-closed')
  expectError(await scope.motion.withTemporaryTorque(() => assert.fail('unexpected motion')), 'context-closed')
  scope.motion.lookAt({ x: 1, y: 0, z: 0 })
  assert.equal(poseReads, 0)
  context.motion.lookAt({ x: 1, y: 0, z: 0 })
  assert.equal(poseReads, 1)
  scope.motion.lookAway()
  TestTimer.advance(100)
  assert.equal(poseReads, 2)
  expectError(await scope.motion.setTorque(false), 'context-closed')
  assert.deepEqual(rotations, [])
  assert.deepEqual(torque, [])
  drain.resolve()
  assert.ok((await closing).ok)
  const replacement = context.createScopedContext()
  const acquired = await replacement.motion.acquireTorque()
  assert.ok(acquired.ok)
  expectError(await scope.motion.setTorque(false), 'context-closed')
  assert.deepEqual(torque, [true])
  assert.ok((await replacement.lifecycle.close()).ok)
  assert.deepEqual(torque, [true, false])
  await context.lifecycle.close()
})

for (const replacement of ['mini-app', 'main screen'] as const) {
  test(`asynchronous mini-app cleanup cannot close its replacement ${replacement}`, async () => {
    const controller = new AppController()
    controller.onCreate({ width: 320, height: 240, empty() {}, add() {} } as never, {} as never)
    const root = createContext(undefined, { ui: controller })
    const parent = root.createScopedContext()
    const drain = Promise.withResolvers<void>()
    let departing!: StackchanContext
    let replacementClosed = false
    parent.ui.miniApps.register({
      id: 'departing',
      title: 'Departing',
      create(app) {
        assert.ok(app.context)
        departing = app.context
        app.scope.own(async () => {
          await drain.promise
          departing.ui.showFace()
        })
        return new TestContainer() as never
      },
    })
    parent.ui.miniApps.register({
      id: 'replacement',
      title: 'Replacement',
      create(app) {
        app.scope.own(() => {
          replacementClosed = true
        })
        return new TestContainer() as never
      },
    })
    assert.equal(controller.launchMiniApp('departing'), true)
    if (replacement === 'mini-app') assert.equal(controller.launchMiniApp('replacement'), true)
    else
      controller.setMain(new TestContainer() as never, () => {
        replacementClosed = true
      })
    drain.resolve()
    assert.ok((await departing.lifecycle.close()).ok)
    assert.equal(replacementClosed, false)
    await root.lifecycle.close()
    assert.equal(replacementClosed, true)
  })
}

test('root shutdown cancels a camera start pending in a child scope', async () => {
  const started = Promise.withResolvers<void>()
  const permission = Promise.withResolvers<void>()
  let stops = 0
  const root = createContext(undefined, {
    camera: {
      start() {
        started.resolve()
        return permission.promise
      },
      stop() {
        stops++
      },
      async capture() {
        return undefined
      },
    },
  })
  const scope = root.createScopedContext()
  assert.ok(scope.camera)
  const opening = scope.camera.open()
  await started.promise
  const closing = root.lifecycle.close()
  try {
    await new Promise<void>((resolve) => setImmediate(resolve))
    assert.equal(stops, 1)
    assert.ok((await closing).ok)
    expectError(await opening, 'context-closed')
  } finally {
    permission.resolve()
  }
})

test('context close aborts a conversation startup awaited by MOD cleanup', { timeout: 1000 }, async () => {
  const entered = Promise.withResolvers<void>()
  let aborted = false
  const conversation = {
    open({ signal }) {
      return new Promise((_, reject) => {
        signal.addEventListener('abort', () => {
          aborted = true
          reject(signal.reason)
        })
        entered.resolve()
      })
    },
  }
  resetModules({
    'stackchan/voice': { CascadedConversation: { create: () => conversation } },
    'mod-conversation': { openModConversation },
  })
  let startup: Promise<{ ok: boolean; error?: { code: string } }>
  let cleaned = false
  const context = createContext(undefined, undefined, {
    runtime: {
      async acquire() {
        return { close() {} }
      },
    },
    closeHandlers: [
      async () => {
        expectError(await startup, 'context-closed')
        cleaned = true
      },
    ],
  })
  const prepared = context.conversation.CascadedConversation.create({ provider: {} })
  assert.ok(prepared.ok)
  startup = prepared.value.start()
  await entered.promise
  assert.equal((await context.lifecycle.close()).ok, true)
  assert.equal(aborted, true)
  assert.equal(cleaned, true)
})

test('context close reports a failed automatic conversation close', async () => {
  const closing = Promise.withResolvers<void>()
  let emit: ((event: ConversationEvent) => void) | undefined
  let released = false
  let closeCalls = 0
  resetModules({
    'stackchan/voice': {
      CascadedConversation: {
        create: () => ({
          async open({ onEvent }) {
            emit = onEvent
            return {
              async setInputEnabled() {},
              close() {
                closeCalls++
                return closing.promise
              },
            }
          },
        }),
      },
    },
    'mod-conversation': { openModConversation },
  })
  const context = createContext(undefined, undefined, {
    runtime: {
      async acquire() {
        return {
          async setInputEnabled() {},
          close() {
            released = true
          },
        }
      },
    },
  })
  const prepared = context.conversation.CascadedConversation.create({ provider: {} })
  assert.ok(prepared.ok)
  assert.ok((await prepared.value.start()).ok)
  assert.ok(emit)
  emit({ type: 'error', code: 'test-failure', fatal: true })
  await Promise.resolve()
  closing.reject(new Error('provider could not stop'))
  await new Promise<void>((resolve) => setImmediate(resolve))

  const result = await context.lifecycle.close()
  expectError(result, 'lifecycle-failed')
  assert.equal(result.error.message, 'provider could not stop')
  assert.equal(closeCalls, 1)
  assert.equal(released, false)
})

for (const lateCloseFails of [false, true]) {
  test(`context shutdown reflects late conversation cleanup that ${lateCloseFails ? 'fails' : 'succeeds'}`, async () => {
    const stopping = Promise.withResolvers<void>()
    let released = false
    resetModules({
      'stackchan/voice': {
        CascadedConversation: {
          create: () => ({
            async open() {
              return { async setInputEnabled() {}, close: () => stopping.promise }
            },
          }),
        },
      },
      'mod-conversation': { openModConversation },
    })
    const context = createContext(undefined, undefined, {
      runtime: {
        async acquire() {
          return {
            async setInputEnabled() {},
            close() {
              released = true
            },
          }
        },
      },
    })
    const prepared = context.conversation.CascadedConversation.create({ provider: {}, shutdownTimeoutMs: 5 })
    assert.ok(prepared.ok)
    const started = await prepared.value.start()
    assert.ok(started.ok)
    const closing = started.value.close()
    TestTimer.advance(5)
    const timedOut = await closing
    expectError(timedOut, 'conversation-failed')
    assert.match(timedOut.error.message, /conversation cleanup timed out/)
    assert.equal(released, false)

    if (lateCloseFails) stopping.reject(new Error('late adapter close failed'))
    else stopping.resolve()
    await new Promise<void>((resolve) => setImmediate(resolve))
    const result = await context.lifecycle.close()
    assert.equal(released, !lateCloseFails)
    if (lateCloseFails) {
      expectError(result, 'lifecycle-failed')
      assert.equal(result.error.message, 'late adapter close failed')
    } else {
      assert.equal(result.ok, true)
    }
  })
}

for (const lateCloseFails of [false, true]) {
  test(`context shutdown survives stalled startup when late adapter close ${lateCloseFails ? 'fails' : 'succeeds'}`, {
    timeout: 1000,
  }, async () => {
    const entered = Promise.withResolvers<void>()
    const opening = Promise.withResolvers<unknown>()
    const stopping = Promise.withResolvers<void>()
    const calls: string[] = []
    let signal: VoiceSignal | undefined
    resetModules({
      'stackchan/voice': {
        CascadedConversation: {
          create: () => ({
            open(options) {
              signal = options.signal
              entered.resolve()
              return opening.promise
            },
          }),
        },
      },
      'mod-conversation': { openModConversation },
    })
    let startup: Promise<{ ok: boolean; error?: { code: string } }>
    const context = createContext(undefined, undefined, {
      runtime: {
        async acquire() {
          return { close: () => calls.push('lease') }
        },
      },
      params: {
        camera: { start() {}, stop: () => calls.push('camera') },
        touch: { close: () => calls.push('input') },
        microphone: { stop: () => calls.push('audio') },
        led: { test: { off: () => calls.push('lighting') } },
      },
      closeHandlers: [async () => expectError(await startup, 'context-closed')],
    })
    assert.ok((await context.camera?.open())?.ok)
    const prepared = context.conversation.CascadedConversation.create({ provider: {}, shutdownTimeoutMs: 5 })
    assert.ok(prepared.ok)
    startup = prepared.value.start()
    await entered.promise
    const closing = context.lifecycle.close()
    await new Promise<void>((resolve) => setImmediate(resolve))
    assert.equal(signal?.aborted, true)
    assert.deepEqual(calls, [])

    TestTimer.advance(5)
    const result = await closing
    expectError(result, 'lifecycle-failed')
    assert.match(result.error.message, /conversation cleanup timed out/)
    assert.deepEqual(calls, ['camera', 'input', 'audio', 'lighting'])

    opening.resolve({
      close() {
        calls.push('adapter')
        return stopping.promise
      },
    })
    await new Promise<void>((resolve) => setImmediate(resolve))
    assert.equal(calls.at(-1), 'adapter')
    assert.ok(!calls.includes('lease'))
    if (lateCloseFails) stopping.reject(new Error('late adapter close failed'))
    else stopping.resolve()
    await new Promise<void>((resolve) => setImmediate(resolve))
    assert.equal(calls.includes('lease'), !lateCloseFails)
  })
}

for (const name of ['CascadedConversation', 'LiveConversation']) {
  test(`${name}.create reads prototype session options and binds the event handler`, async () => {
    captureConversation()
    class Options {
      #event: unknown
      get provider() {
        return { voice: 'configured' }
      }
      get microphoneMuted() {
        return true
      }
      get event() {
        return this.#event
      }
      onEvent(event: unknown) {
        this.#event = event
      }
    }
    const options = new Options()
    const prepared = createContext().conversation[name].create(options)
    assert.ok(prepared.ok)
    const started = await prepared.value.start()
    assert.ok(started.ok)
    assert.equal(started.value.microphoneMuted, true)
    assert.equal(started.value.provider.voice, 'configured')
    started.value.onEvent('started')
    assert.equal(options.event, 'started')
  })
}

test('LiveConversation provider getters survive the settings spread', async () => {
  const signaling = { createSession() {}, hangup() {} }
  class ApiKeyProvider {
    #apiKey = 'configured'
    get apiKey() {
      return this.#apiKey
    }
    get voice() {
      return 'configured voice'
    }
  }
  class SignalingProvider {
    get signaling() {
      return signaling
    }
  }
  captureConversation((provider: object) => ({ ...provider }))
  const { LiveConversation } = createContext().conversation
  for (const [provider, expected] of [
    [new ApiKeyProvider(), { apiKey: 'configured', voice: 'configured voice' }],
    [new SignalingProvider(), { signaling }],
  ]) {
    const prepared = LiveConversation.create({ provider })
    assert.ok(prepared.ok)
    const started = await prepared.value.start()
    assert.ok(started.ok)
    assert.deepEqual(started.value.provider, expected)
  }
})

test('LiveConversation settings spread includes bound prototype callbacks and skips unrelated getters', async () => {
  class Provider {
    apiKey = 'test'
    #result: unknown
    get unrelated() {
      throw new Error('unrelated getter was evaluated')
    }
    get result() {
      return this.#result
    }
    onToolResult(result: unknown) {
      this.#result = result
    }
  }
  captureConversation((provider: object) => ({ ...provider }))
  const provider = new Provider()
  const prepared = createContext().conversation.LiveConversation.create({ provider })
  assert.ok(prepared.ok)
  const started = await prepared.value.start()
  assert.ok(started.ok)
  started.value.provider.onToolResult('tool output')
  assert.equal(provider.result, 'tool output')
  assert.equal(Object.hasOwn(started.value.provider, 'unrelated'), false)
})

test('prepared history owns messages, content, and image bytes', async () => {
  captureConversation()
  const text = { type: 'input_text', text: 'original' }
  const image = { format: 'jpeg', data: new Uint8Array([1, 2]) }
  const message = { type: 'message', role: 'user', content: [text, { type: 'input_image', image }] }
  const history = [message]
  const prepared = createContext().conversation.CascadedConversation.create({ provider: {}, history })
  assert.ok(prepared.ok)
  text.text = 'changed'
  image.data[0] = 3
  message.content.pop()
  message.role = 'system'
  history.pop()
  const started = await prepared.value.start()
  assert.ok(started.ok)
  assert.deepEqual(started.value.history, [
    {
      type: 'message',
      role: 'user',
      content: [
        { type: 'input_text', text: 'original' },
        { type: 'input_image', image: { format: 'jpeg', data: new Uint8Array([1, 2]) } },
      ],
    },
  ])
})

test('prepared history snapshots nested provider item values', async () => {
  captureConversation()
  const value = { entries: [{ text: 'original' }] }
  const prepared = createContext().conversation.CascadedConversation.create({
    provider: {},
    history: [{ type: 'provider_item', id: 'item', provider: 'test', value }],
  })
  assert.ok(prepared.ok)
  value.entries[0].text = 'changed'
  value.entries.push({ text: 'new' })
  const started = await prepared.value.start()
  assert.ok(started.ok)
  assert.deepEqual(started.value.history, [
    { type: 'provider_item', id: 'item', provider: 'test', value: { entries: [{ text: 'original' }] } },
  ])
})

test('prepared provider history copies buffers and the byte ranges of their views', async () => {
  captureConversation()
  const bytes = new Uint8Array([1, 2, 3, 4, 5, 6])
  const value = {
    buffer: bytes.buffer,
    bytes: bytes.subarray(1, 3),
    words: new Uint16Array(bytes.buffer, 2, 1),
    view: new DataView(bytes.buffer, 3, 2),
  }
  const expectedWord = value.words[0]
  const prepared = createContext().conversation.CascadedConversation.create({
    provider: {},
    history: [{ type: 'provider_item', id: 'item', provider: 'test', value }],
  })
  assert.ok(prepared.ok)
  bytes.fill(0)
  const started = await prepared.value.start()
  assert.ok(started.ok)
  const snapshot = started.value.history[0].value
  assert.deepEqual(new Uint8Array(snapshot.buffer), new Uint8Array([1, 2, 3, 4, 5, 6]))
  assert.deepEqual(snapshot.bytes, new Uint8Array([2, 3]))
  assert.deepEqual(snapshot.words, new Uint16Array([expectedWord]))
  assert.ok(snapshot.view instanceof DataView)
  assert.equal(snapshot.view.byteLength, 2)
  assert.equal(snapshot.view.getUint16(0), 0x0405)
})

test('HttpServer.create validates and forwards inherited HTTP options', () => {
  let received: unknown
  const routes: string[] = []
  resetModules({
    'http-server-service': {
      HttpServerService: class {
        port: number
        constructor(options: { port: number }) {
          received = options
          this.port = options.port
        }
        get(path: string) {
          routes.push(path)
        }
      },
    },
  })
  class Options {
    get port() {
      return 8080
    }
    get maxRequestBodyBytes() {
      return 256
    }
    get routes() {
      return [{ method: 'GET', path: '/health', handle() {} }]
    }
  }
  class InvalidOptions extends Options {
    get maxRequestBodyBytes() {
      return -1
    }
  }
  const { HttpServer } = createContext().connectivity
  expectError(HttpServer.create(new InvalidOptions()), 'http-invalid-options')
  const created = HttpServer.create(new Options())
  assert.ok(created.ok)
  const started = created.value.start()
  assert.ok(started.ok)
  assert.equal(started.value.port, 8080)
  assert.deepEqual(received, { port: 8080, maxRequestBodyBytes: 256, onNotFound: undefined })
  assert.deepEqual(routes, ['/health'])
})

test('audioCall is optional and each context closes its own listener', async () => {
  resetModules()
  const oldHost = createContext()
  assert.equal(Object.hasOwn(oldHost.connectivity, 'audioCall'), false)
  assert.equal(Object.hasOwn(oldHost.createScopedContext().connectivity, 'audioCall'), false)
  await oldHost.lifecycle.close()

  const events: string[] = []
  const fake = {
    createAudioCall() {
      return {
        listen({ endpoint }: { endpoint: { origin: string } }) {
          const origin = endpoint.origin
          events.push(`listen ${origin}`)
          return {
            ok: true,
            value: {
              subscribeIncoming() {
                return () => {}
              },
              async close() {
                await Promise.resolve()
                events.push(`close ${origin}`)
                return { ok: true, value: undefined }
              },
            },
          }
        },
      }
    },
  }
  resetModules({ 'realtimeConversation/audioCall': fake })
  const host = createContext()
  const first = host.createScopedContext()
  const second = host.createScopedContext()
  const endpoint = (origin: string) => ({ endpoint: { origin, deviceToken: 'fixture-token' } })

  try {
    const rootListener = required(host.connectivity.audioCall).listen(endpoint('https://root.test'))
    assert.ok(rootListener.ok)
    assert.ok(required(first.connectivity.audioCall).listen(endpoint('https://first.test')).ok)
    assert.ok(required(second.connectivity.audioCall).listen(endpoint('https://second.test')).ok)

    assert.ok((await first.lifecycle.close()).ok)
    assert.deepEqual(events, [
      'listen https://root.test',
      'listen https://first.test',
      'listen https://second.test',
      'close https://first.test',
    ])
    expectError(required(first.connectivity.audioCall).listen(endpoint('https://late.test')), 'context-closed')

    assert.ok((await host.lifecycle.close()).ok)
    assert.deepEqual(events.filter((event) => event.startsWith('close ')).sort(), [
      'close https://first.test',
      'close https://root.test',
      'close https://second.test',
    ])
  } finally {
    await host.lifecycle.close()
    resetModules()
  }
})
