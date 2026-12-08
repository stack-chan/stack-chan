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
      ui: {
        showBalloon() {},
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
  const oldButton = buttons.get('phone-call:answer')
  state = { id: 'second', state: 'ringing' }
  const next = [...timers.keys()][0]
  await next()
  oldButton()
  assert.deepEqual(events, ['/api/poll', '/api/poll'])
  buttons.get('phone-call:answer')()
  await settled()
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
  assert.equal(events.at(-1), 'lease closed')
  await cleanup()
})
