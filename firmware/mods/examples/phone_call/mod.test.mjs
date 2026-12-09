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
    clear(id) {
      timers.delete(id)
    },
  },
}
globalThis.trace = () => {}
const aliases = {
  'mod-kit': 'export const defineMod = spec => spec',
  modules: 'export default globalThis.phoneCallFixture.modules',
  timer: 'export default globalThis.phoneCallFixture.timer',
  time: 'export default {ticks:0,delta:(a,b)=>b-a}',
}
const hook = registerHooks({
  resolve(specifier, context, next) {
    if (specifier === 'phone-call/neck') return next(new URL('./neck.js', import.meta.url).href, context)
    if (Object.hasOwn(aliases, specifier))
      return next(`data:text/javascript,${encodeURIComponent(aliases[specifier])}`, context)
    return next(specifier, context)
  },
})
const { default: mod } = await import('./mod.js')
hook.deregister()
const settled = () => new Promise((resolve) => setImmediate(resolve))

test('local answer is required per call, and hanging up during audio acquisition never starts the late peer', async () => {
  let state = { id: 'first', state: 'ringing' }
  const acquired = Promise.withResolvers()
  const ringing = Promise.withResolvers()
  const connecting = []
  const dismissed = [],
    unsubscribed = []
  let head
  const tones = []
  const events = [],
    buttons = new Map()
  let cleanup
  modules.set('mod/config', { phoneCall: { deviceToken: 'test', origin: 'https://demo.test' } })
  modules.set('realtimeConversation/audioLease', {
    fullDuplexAudioRequirements: { duplex: 'full' },
    borrowLiveAudio() {},
  })
  modules.set('realtimeConversation/transport', {
    default: class {
      constructor() {
        events.push('peer')
      }
    },
  })
  modules.set('realtimeConversation/http', {
    async default(url, options) {
      const path = new URL(url).pathname
      assert.equal(options.headers.Authorization, 'Bearer test')
      events.push(path)
      return { ok: true, text: () => JSON.stringify(path === '/api/poll' ? state : {}) }
    },
  })
  mod.setup(
    {
      conversation: {
        openRealtimePerformance() {
          connecting.push('connecting')
          return { connected: () => connecting.push('connected'), close: () => connecting.push('released') }
        },
      },
      input: {
        touchPanel: {
          subscribe(fn) {
            head = fn
            const id = state.id
            return () => unsubscribed.push(id)
          },
        },
      },
      ui: {
        pauseFaceMotion() {
          connecting.push('face-paused')
          return () => connecting.push('face-resumed')
        },
        showBalloon() {
          const id = state.id
          return { [Symbol.dispose]: () => dismissed.push(id) }
        },
        closeDrawer() {},
        drawer: {
          addDrawerButton({ key, callback }) {
            buttons.set(key, callback)
            return {
              [Symbol.dispose]() {
                buttons.delete(key)
              },
            }
          },
        },
      },
      audio: {
        tone: async (frequency) => {
          tones.push(frequency)
          return state.id === 'first' ? { ok: true } : ringing.promise
        },
        microphone: {
          runtime: {
            acquire(_mic, _speaker, requirements) {
              assert.equal(requirements.duplex, 'full')
              events.push('acquire')
              return acquired.promise
            },
          },
        },
        speaker: {},
      },
      lifecycle: {
        signal: {},
        onClose(fn) {
          cleanup = fn
        },
      },
    },
    { config: { driver: { type: 'm5stackchan' } } },
  )
  await settled()
  assert.deepEqual(events, ['/api/poll'])
  for (const delay of [65, 900]) {
    const [nextNote] = [...timers].find(([, ms]) => ms === delay)
    timers.delete(nextNote)
    nextNote()
    await settled()
  }
  assert.deepEqual(tones, [660, 880, 660])
  assert.deepEqual(connecting, [])
  const oldHead = head
  const oldButton = buttons.get('phone-call:answer')
  state = { id: 'second', state: 'ringing' }
  const next = [...timers].find(([, ms]) => ms === 1000)[0]
  await next()
  assert.deepEqual(dismissed, ['first'])
  assert.deepEqual(unsubscribed, ['first'])
  oldHead({ gesture: 'press' })
  oldHead({ gesture: 'release', tap: {} })
  oldButton()
  assert.deepEqual(events, ['/api/poll', '/api/poll'])
  head({ gesture: 'release', tap: {} })
  head({ gesture: 'press' })
  head({ gesture: 'release' })
  assert.ok(!events.some((path) => path.endsWith('/accept')))
  head({ gesture: 'press' })
  head({ gesture: 'release', tap: {} })
  assert.deepEqual(dismissed, ['first', 'second'])
  assert.deepEqual(unsubscribed, ['first', 'second'])
  await settled()
  assert.equal(events.at(-1), '/api/call/second/accept')
  assert.ok(!events.includes('acquire'))
  ringing.resolve({ ok: true })
  await settled()
  assert.deepEqual(tones, [660, 880, 660, 660])
  assert.deepEqual(events.slice(-2), ['/api/call/second/accept', 'acquire'])
  const closing = buttons.get('phone-call:end')()
  acquired.resolve({
    close() {
      events.push('lease closed')
    },
  })
  await closing
  assert.ok(!events.includes('peer'))
  assert.ok(events.includes('/api/call/second/end'))
  assert.deepEqual(events.slice(-2), ['lease closed', '/api/call/second/end'])
  assert.deepEqual(connecting, ['face-paused', 'connecting', 'released', 'face-resumed'])
  await cleanup()
})

test('answered sessions replace HTTPS polling with call-scoped heartbeats and resume polling on every exit', async () => {
  for (const reason of ['ping-timeout', 'control-disconnected', 'peer-disconnected', 'caller-end', 'local-end', 'mod-close']) {
    timers.clear()
    const traces = [],
      requests = [],
      sent = [],
      operations = [],
      buttons = new Map()
    const performance = []
    let state = { id: reason, state: 'ringing' },
      cleanup,
      emit,
      levels
    const stats = { renderedSamples: 0 }
    const mouth = []
    globalThis.trace = (line) => traces.push(JSON.parse(line.slice('[phone-call] '.length)))
    modules.set('mod/config', { phoneCall: { deviceToken: 'test', origin: 'https://demo.test' } })
    modules.set('realtimeConversation/audioLease', { fullDuplexAudioRequirements: {}, borrowLiveAudio() {} })
    modules.set('realtimeConversation/transport', {
      default: class {
        get stats() { return stats }
        constructor(callback) {
          emit = callback
        }
        start() {}
        acceptAnswer(sdp) {
          assert.equal(sdp, 'answer')
        }
        send(data) {
          sent.push(JSON.parse(data))
        }
        close() {
          operations.push('close-peer')
        }
      },
    })
    modules.set('realtimeConversation/http', {
      async default(url) {
        requests.push(new URL(url).pathname)
        return { ok: true, text: () => JSON.stringify(state) }
      },
    })
    const lease = {
      setVolume() {},
      async setInputEnabled(enabled) {
        operations.push(enabled ? 'unmute' : 'mute')
      },
      close() {
        operations.push('release-audio')
      },
    }
    mod.setup(
      {
        conversation: {
          openRealtimePerformance() {
            performance.push('connecting')
            return { connected: () => performance.push('connected'), close: () => performance.push('released') }
          },
        },
        face: {
          setMouthOpen(value, immediate) {
            assert.equal(immediate, true)
            mouth.push(value)
          },
        },
        audio: {
          tone: async () => ({ ok: true }),
          microphone: {
            runtime: {
              acquire: (_mic, _speaker, _req, setup) => {
                levels = setup.onLevel
                return lease
              },
            },
          },
          speaker: {},
        },
        ui: {
          pauseFaceMotion() {
            performance.push('face-paused')
            return () => performance.push('face-resumed')
          },
          showBalloon() {},
          closeDrawer() {},
          drawer: {
            addDrawerButton({ key, callback }) {
              buttons.set(key, callback)
              return { [Symbol.dispose]: () => buttons.delete(key) }
            },
          },
        },
        lifecycle: {
          signal: {},
          onClose(fn) {
            cleanup = fn
          },
        },
      },
      { config: { driver: { type: 'm5stackchan' } } },
    )
    const fire = async (delay) => {
      const entry = [...timers].find(([, ms]) => ms === delay)
      assert.ok(entry)
      timers.delete(entry[0])
      await entry[0]()
      await settled()
    }
    await settled()
    buttons.get('phone-call:answer')()
    await settled()
    assert.deepEqual(performance, ['face-paused', 'connecting'])
    levels({ direction: 'output', value: 0.5 })
    assert.deepEqual(mouth, [])
    state = { id: reason, state: 'answered', answer: 'answer' }
    await fire(1000)
    assert.deepEqual([...timers.values()], [10000])
    levels({ direction: 'input', value: 1 })
    assert.deepEqual(mouth, [])
    levels({ direction: 'output', value: 0.3 })
    levels({ direction: 'output', value: 0 })
    levels({ direction: 'output', value: 0.3 })
    levels({ direction: 'output', value: 100 / 32768 })
    assert.deepEqual(mouth, [1, 0, 1, 0.5])
    const send = (type, callId = reason) => emit({ type: 'message', data: JSON.stringify({ type, callId }) })
    const original = [...timers.keys()][0]
    send('ping', 'different-call')
    send('end', 'different-call')
    assert.equal([...timers.keys()][0], original)
    assert.deepEqual(sent, [])
    send('ping')
    assert.deepEqual(sent, [{ type: 'pong', callId: reason }])
    assert.deepEqual(performance, ['face-paused', 'connecting', 'connected'])
    assert.ok(!timers.has(original))
    assert.deepEqual([...timers.values()], [10000])
    assert.equal(requests.filter((path) => path === '/api/poll').length, 2)
    if (reason === 'ping-timeout' || reason === 'control-disconnected') {
      if (reason === 'ping-timeout') await fire(10000)
      else emit({ type: 'control-disconnected' })
      state = { state: 'unknown' }
      for (let i = 0; i < 6; i++) {
        stats.renderedSamples += 16000
        await fire(2500)
      }
      assert.deepEqual(operations, [])
      state = { state: 'ended' }
      await fire(2500)
    }
    if (reason === 'peer-disconnected') emit({ type: 'disconnected' })
    if (reason === 'caller-end') send('end')
    if (reason === 'local-end') await buttons.get('phone-call:end')()
    if (reason === 'mod-close') await cleanup()
    await settled()
    levels({ direction: 'output', value: 0.3 })
    assert.deepEqual(mouth, [1, 0, 1, 0.5, 0])
    assert.deepEqual(performance, ['face-paused', 'connecting', 'connected', 'released', 'face-resumed'])
    assert.deepEqual(operations, ['mute', 'close-peer', 'release-audio'])
    assert.equal(traces.find((e) => e.event === 'end')?.reason, ['ping-timeout', 'control-disconnected'].includes(reason) ? 'caller-end' : reason)
    send('ping')
    assert.equal(sent.length, 1)
    if (reason !== 'mod-close') {
      assert.deepEqual([...timers.values()], [1000])
      state = { state: 'idle' }
      await fire(1000)
      assert.equal(requests.at(-1), '/api/poll')
      await cleanup()
    }
    assert.equal(timers.size, 0)
  }
})

test('bench-only auto-answer shares manual acceptance and is cancelled when the call changes', async () => {
  const { createBenchAnswer } = await import('./bench/answer.js')
  modules.set('phone-call/bench-answer', { createBenchAnswer })
  try {
    for (const cancel of [true, false]) {
      timers.clear()
      let call = 'first'
      let cleanup
      const bell = Promise.withResolvers()
      const accepted = []
      const handlers = new Map()
      modules.set('mod/config', { phoneCall: { deviceToken: 'test', origin: 'https://demo.test' } })
      modules.set('realtimeConversation/audioLease', { fullDuplexAudioRequirements: {} })
      modules.set('realtimeConversation/transport', { default: class {} })
      modules.set('realtimeConversation/http', {
        default: async (url) => {
          const path = new URL(url).pathname
          if (path.endsWith('/accept')) accepted.push(path)
          return { ok: true, text: async () => JSON.stringify({ id: call, state: 'ringing' }) }
        },
      })
      mod.setup(
        {
          input: {},
          motion: {},
          audio: { tone: () => (cancel ? Promise.resolve({ ok: true }) : bell.promise), microphone: {}, speaker: {} },
          ui: {
            showBalloon() {
              return { [Symbol.dispose]() {} }
            },
            closeDrawer() {},
            drawer: {
              addDrawerButton({ key, callback }) {
                handlers.set(key, callback)
                return { [Symbol.dispose]: () => handlers.delete(key) }
              },
            },
          },
          lifecycle: {
            onClose(fn) {
              cleanup = fn
            },
          },
        },
        { config: { driver: { type: 'm5stackchan' } } },
      )
      await settled()
      const timer = [...timers].find(([, ms]) => ms === 1500)?.[0]
      assert.ok(timer)
      if (cancel) {
        call = 'replacement'
        await [...timers].find(([, ms]) => ms === 1000)[0]()
        assert.ok(!timers.has(timer))
        timer()
        assert.deepEqual(accepted, [])
        assert.ok(![...timers.values()].includes(1500))
        await cleanup()
      } else {
        timer()
        await settled()
        assert.deepEqual(accepted, ['/api/call/first/accept'])
        assert.ok(handlers.has('phone-call:end'))
        timer()
        assert.equal(accepted.length, 1)
        const closed = cleanup()
        bell.resolve({ ok: true })
        await closed
      }
    }
  } finally {
    modules.delete('phone-call/bench-answer')
    timers.clear()
  }
})

test('head answer reports the failing stage and redacts unknown exception messages', async () => {
  for (const [error, cause] of [
    [Object.assign(new Error('busy'), { code: 'device_busy' }), 'device_busy'],
    [new Error('private-local-value'), 'unclassified'],
  ]) {
    timers.clear()
    const traces = []
    let touch
    globalThis.trace = (line) => traces.push(JSON.parse(line.slice('[phone-call] '.length)))
    modules.set('mod/config', { phoneCall: { deviceToken: 'test', origin: 'https://demo.test' } })
    modules.set('realtimeConversation/audioLease', { fullDuplexAudioRequirements: {} })
    modules.set('realtimeConversation/transport', { default: class {} })
    modules.set('realtimeConversation/http', {
      async default() {
        return { ok: true, text: async () => JSON.stringify({ state: 'ringing', id: 'local' }) }
      },
    })
    mod.setup(
      {
        input: {
          touchPanel: {
            subscribe(fn) {
              touch = fn
              return () => {}
            },
          },
        },
        audio: {
          tone: async () => ({ ok: true }),
          microphone: {
            runtime: {
              acquire() {
                throw error
              },
            },
          },
          speaker: {},
        },
        ui: {
          showBalloon() {},
          closeDrawer() {},
          drawer: {
            addDrawerButton() {
              return { [Symbol.dispose]() {} }
            },
          },
        },
        lifecycle: { signal: {}, onClose() {} },
      },
      { config: { driver: { type: 'm5stackchan' } } },
    )
    await settled()
    touch({ gesture: 'press' })
    touch({ gesture: 'release', tap: true })
    await settled()
    assert.ok(traces.some((entry) => entry.event === 'answer-input' && entry.source === 'head'))
    assert.ok(
      traces.some((entry) => entry.event === 'start-error' && entry.stage === 'audio-acquire' && entry.cause === cause),
    )
    assert.ok(!JSON.stringify(traces).includes('private-local-value'))
  }
  globalThis.trace = () => {}
  timers.clear()
})
