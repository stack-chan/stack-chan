import assert from 'node:assert/strict'
import { registerHooks } from 'node:module'
import test from 'node:test'

const modules = new Map()
const timers = new Map()
globalThis.phoneCallFixture = {
  modules: { has: (name) => modules.has(name), importNow: (name) => modules.get(name) },
  timer: {
    set(fn, delay) {
      timers.set(fn, delay)
      return fn
    },
    clear(fn) {
      timers.delete(fn)
    },
  },
}
const aliases = {
  'mod-kit': 'export const defineMod = spec => spec',
  modules: 'export default globalThis.phoneCallFixture.modules',
  timer: 'export default globalThis.phoneCallFixture.timer',
  time: 'export default { ticks: 0 }',
}
const hook = registerHooks({
  resolve(specifier, context, next) {
    if (Object.hasOwn(aliases, specifier))
      return next(`data:text/javascript,${encodeURIComponent(aliases[specifier])}`, context)
    return next(specifier, context)
  },
})
const { default: mod } = await import('./mod.js')
hook.deregister()
const settled = () => new Promise((resolve) => setImmediate(resolve))
const ok = (value) => ({ ok: true, value })
const closed = () => Promise.resolve(ok())

function signal(initial) {
  const listeners = new Set()
  let state = initial
  return {
    subscribe(fn) {
      listeners.add(fn)
      if (state !== undefined) fn(state)
      return () => listeners.delete(fn)
    },
    emit(value) {
      state = value
      for (const listener of [...listeners]) listener(value)
    },
  }
}

function createSession(id) {
  const status = signal({ state: 'connecting', neckControl: 'disabled' })
  const output = signal()
  let closedCount = 0
  return {
    id,
    subscribeState: status.subscribe,
    subscribePlaybackLevel: output.subscribe,
    status: status.emit,
    output: output.emit,
    close() {
      closedCount++
      status.emit({ state: 'closed', neckControl: 'disabled' })
      return closed()
    },
    get closedCount() {
      return closedCount
    },
  }
}

function createIncoming(id, options = {}) {
  const status = signal('ringing')
  const granted = []
  const cameraGrants = []
  const session = createSession(id)
  return {
    id,
    cameraAvailable: options.cameraAvailable,
    subscribeState: status.subscribe,
    status: status.emit,
    granted,
    cameraGrants,
    session,
    accept({ neckControl, camera }) {
      granted.push(neckControl)
      cameraGrants.push(camera)
      status.emit('accepting')
      return options.accept ? options.accept() : Promise.resolve(ok(session))
    },
  }
}

function fixture(overrides = {}) {
  modules.clear()
  timers.clear()
  const endpoint = { origin: 'https://demo.test', deviceToken: 'configured-token' }
  modules.set('mod/config', { phoneCall: endpoint })
  if (overrides.bench) modules.set('phone-call/bench-answer', overrides.bench)

  const uiEvents = []
  const traces = []
  const tones = []
  const mouth = []
  const buttons = new Map()
  const subscriptions = new Set()
  const listeners = []
  let cleanup
  globalThis.trace = (line) => traces.push(JSON.parse(line.slice('[phone-call] '.length)))
  const robot = {
    connectivity: {
      audioCall: {
        listen(options) {
          assert.deepEqual(options, { endpoint })
          const incoming = signal()
          const listener = {
            incoming: incoming.emit,
            subscribeIncoming(fn) {
              this.queuedIncoming = fn
              return incoming.subscribe(fn)
            },
            close() {
              uiEvents.push('listener-closed')
              return closed()
            },
          }
          listeners.push(listener)
          return ok(listener)
        },
      },
    },
    input: {
      touchPanel: {
        subscribe(fn) {
          subscriptions.add(fn)
          return () => subscriptions.delete(fn)
        },
      },
    },
    face: {
      setMouthOpen(value, immediate) {
        assert.equal(immediate, true)
        mouth.push(value)
      },
    },
    audio: {
      tone(frequency) {
        tones.push(frequency)
        return overrides.tone?.() ?? Promise.resolve(ok())
      },
    },
    ui: {
      showBalloon(message) {
        uiEvents.push(message)
        return { [Symbol.dispose]: () => uiEvents.push('balloon-dismissed') }
      },
      pauseFaceMotion() {
        uiEvents.push('face-paused')
        return () => uiEvents.push('face-resumed')
      },
      closeDrawer() {},
      drawer: {
        addDrawerButton({ key, label, callback }) {
          buttons.set(key, { label, callback })
          return { [Symbol.dispose]: () => buttons.delete(key) }
        },
      },
    },
    lifecycle: {
      onClose(fn) {
        cleanup = fn
      },
    },
  }
  if (overrides.unsupported) delete robot.connectivity.audioCall

  mod.setup(robot)
  return {
    listeners,
    uiEvents,
    traces,
    tones,
    button: (key) => buttons.get(`phone-call:${key}`),
    head: () => [...subscriptions][0],
    mouth,
    cleanup: () => cleanup?.(),
    async fire(delay) {
      const timer = [...timers].find(([, ms]) => ms === delay)?.[0]
      assert.ok(timer)
      timers.delete(timer)
      timer()
      await settled()
    },
  }
}

test('old Hosts without audioCall show an availability message', () => {
  const f = fixture({ unsupported: true })
  assert.deepEqual(f.uiEvents, ['双方向通話に対応したHostが必要です'])
  assert.equal(f.listeners.length, 0)
  assert.equal(timers.size, 0)
})

test('ringing needs an explicit local answer before permitting neck control and starting mouth motion', async () => {
  const f = fixture()
  const incoming = createIncoming('test')
  f.listeners[0].incoming(incoming)
  await settled()
  assert.equal(f.button('answer').label, '首操作を許可して応答')
  assert.ok(f.uiEvents.some((message) => message.includes('頭をタップすると通話と首操作を許可')))
  await f.fire(65)
  await f.fire(900)
  assert.deepEqual(f.tones, [660, 880, 660])
  assert.deepEqual(incoming.granted, [])

  const touch = f.head()
  touch({ gesture: 'release', tap: true })
  touch({ gesture: 'press' })
  touch({ gesture: 'release' })
  assert.deepEqual(incoming.granted, [])
  touch({ gesture: 'press' })
  touch({ gesture: 'release', tap: true })
  await settled()
  assert.deepEqual(incoming.granted, [true])
  assert.deepEqual(incoming.cameraGrants, [undefined])
  assert.ok(f.traces.some((entry) => entry.event === 'answer-input' && entry.source === 'head'))
  assert.equal(f.head(), undefined)
  assert.equal(timers.size, 0)

  incoming.session.output(0.5)
  assert.deepEqual(f.mouth, [])
  incoming.session.status({ state: 'connected', neckControl: 'active' })
  incoming.session.output(100 / 32768)
  incoming.session.output(1)
  await f.button('end').callback()
  assert.equal(incoming.session.closedCount, 1)
  incoming.session.output(1)
  assert.deepEqual(f.mouth, [0.5, 1, 0])
  assert.ok(f.uiEvents.includes('face-resumed'))
  assert.equal(f.button('end'), undefined)
  await f.cleanup()
  assert.equal(f.uiEvents.at(-1), 'listener-closed')
})

test('the supported camera is disclosed before answering with sharing permission', async () => {
  const f = fixture()
  const incoming = createIncoming('test', { cameraAvailable: true })
  f.listeners[0].incoming(incoming)
  await settled()
  assert.equal(f.button('answer').label, '首操作とカメラ共有を許可して応答')
  assert.ok(f.uiEvents.some((message) => message.includes('カメラ共有を許可')))
  assert.deepEqual(incoming.cameraGrants, [])
  await f.button('answer').callback()
  assert.deepEqual(incoming.cameraGrants, [true])
  await f.cleanup()
})

test('a dismissed incoming call and its held touch cannot answer a later call', async () => {
  const f = fixture()
  const first = createIncoming('first')
  const next = createIncoming('next')
  f.listeners[0].incoming(first)
  const touch = f.head()
  const { callback: answer } = f.button('answer')
  touch({ gesture: 'press' })
  first.status('closed')
  f.listeners[0].incoming(next)
  touch({ gesture: 'release', tap: true })
  await answer()
  assert.deepEqual(first.granted, [])
  assert.deepEqual(next.granted, [])
  await f.button('answer').callback()
  assert.deepEqual(next.granted, [true])
  next.session.status({ state: 'closed', neckControl: 'disabled' })
  assert.equal(f.button('end'), undefined)
  assert.ok(f.uiEvents.includes('face-resumed'))
  await f.cleanup()
})

test('the answer waits for the current note and scope closure prevents late acceptance', async () => {
  const bell = Promise.withResolvers()
  const f = fixture({ tone: () => bell.promise })
  const incoming = createIncoming('waiting-for-tone')
  f.listeners[0].incoming(incoming)
  const answering = f.button('answer').callback()
  assert.deepEqual(incoming.granted, [])
  await f.cleanup()
  bell.resolve(ok())
  await answering
  assert.deepEqual(incoming.granted, [])
  assert.equal(f.button('end'), undefined)
  assert.equal(timers.size, 0)
})

test('ending pending acceptance closes its listener, resumes listening and ignores the late session', async () => {
  const f = fixture()
  const pending = Promise.withResolvers()
  const incoming = createIncoming('slow', { accept: () => pending.promise })
  f.listeners[0].incoming(incoming)
  const answering = f.button('answer').callback()
  await settled()
  assert.deepEqual(incoming.granted, [true])
  await f.button('end').callback()
  assert.equal(f.listeners.length, 2)
  f.listeners[0].queuedIncoming(createIncoming('queued-on-old-listener'))
  assert.equal(f.button('answer'), undefined)
  pending.resolve(ok(incoming.session))
  await answering
  assert.equal(incoming.session.closedCount, 1)
  assert.equal(f.button('end'), undefined)
  const next = createIncoming('next')
  f.listeners[1].incoming(next)
  await f.button('answer').callback()
  assert.deepEqual(next.granted, [true])
  await f.cleanup()
})

test('an acceptance failure logs the result code and dismisses the UI', async () => {
  const f = fixture()
  const incoming = createIncoming('failed', {
    accept: async () => ({ ok: false, error: { code: 'audio-busy', message: 'private data' } }),
  })
  f.listeners[0].incoming(incoming)
  await f.button('answer').callback()
  assert.equal(f.button('end'), undefined)
  assert.ok(f.uiEvents.includes('face-resumed'))
  assert.ok(f.traces.some((entry) => entry.event === 'answer-error' && entry.code === 'audio-busy'))
  assert.ok(!JSON.stringify(f.traces).includes('private data'))
  await f.cleanup()
})

test('the private bench answer uses the same consent and is cancelled if ringing ends', async () => {
  const bench = await import('./bench/answer.js')
  let f = fixture({ bench })
  let incoming = createIncoming('cancelled')
  f.listeners[0].incoming(incoming)
  const autoAnswer = [...timers].find(([, delay]) => delay === 1500)?.[0]
  assert.ok(autoAnswer)
  incoming.status('closed')
  autoAnswer()
  await settled()
  assert.deepEqual(incoming.granted, [])
  await f.cleanup()

  f = fixture({ bench })
  incoming = createIncoming('bench')
  f.listeners[0].incoming(incoming)
  await f.fire(1500)
  assert.deepEqual(incoming.granted, [true])
  assert.ok(f.traces.some((entry) => entry.event === 'bench-auto-answer'))
  assert.ok(f.traces.some((entry) => entry.event === 'answer-input' && entry.source === 'bench'))
  await f.cleanup()
})
