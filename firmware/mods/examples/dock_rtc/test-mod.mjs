import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import { runInNewContext } from 'node:vm'

const source = readFileSync('mods/examples/dock_rtc/mod.js', 'utf8')
  .replace(/^import .*$/gm, '')
  .replace('export default defineMod', 'defineMod')
const inputs = [],
  messages = []
const mouths = []
let button
let paused = false,
  level,
  request,
  callback,
  edge,
  stop,
  poll,
  closed = false
let releasePeer,
  audioClosed = false,
  performanceClosed = false
const peerClosed = new Promise((resolve) => {
  releasePeer = resolve
})
class Transport {
  constructor(cb) {
    callback = cb
  }
  start() {
    callback({ type: 'offer', sdp: 'v=0' })
  }
  acceptAnswer(sdp) {
    assert.equal(sdp, 'v=0')
  }
  get stats() {
    return { peerEvents: 1 << 8 }
  }
  send(json) {
    messages.push(JSON.parse(json))
  }
  close() {
    closed = true
    return peerClosed
  }
}
class Request {
  static status = 1
  static responseComplete = 5
  constructor(options) {
    request = this
    assert.equal(options.body, 'v=0')
  }
}
const context = {
  connectivity: { network: { ready: Promise.resolve({ status: 'connected' }) } },
  input: {
    button: {
      a: {
        subscribe(fn) {
          button = fn
        },
      },
    },
  },
  face: {
    setMouthOpen(v, immediate) {
      assert.equal(immediate, true)
      mouths.push(v)
    },
  },
  ui: {
    pauseFaceMotion() {
      paused = true
      return () => {
        paused = false
      }
    },
    addEffect() {},
    removeEffect() {},
  },
  log: { info() {} },
  conversation: {
    openRealtimePerformance: () => ({
      close() {
        performanceClosed = true
      },
    }),
  },
  lifecycle: {
    onClose(fn) {
      stop = fn
    },
  },
}
const component = class {}
runInNewContext(source, {
  Piu: {
    Behavior: component,
    Container: class {
      constructor(e) {
        edge = e
      }
    },
    Label: component,
    Skin: component,
    Style: component,
  },
  settings: {},
  Request,
  Transport,
  Timer: {
    repeat(fn) {
      poll = fn
      return 1
    },
    set() {
      return 2
    },
    clear() {},
  },
  openRealtimeAudioLease: ({ onLevel }) => {
    level = onLevel
    return {
      close() {
        audioClosed = true
      },
      setVolume(v) {
        assert.equal(v, 0.7)
      },
    }
  },
  borrowLiveAudio: () => ({
    setInput(value) {
      inputs.push(value)
    },
  }),
  defineMod: (mod) => mod.setup(context),
})
await Promise.resolve()
assert.deepEqual(inputs, [false])
edge('start')
assert.equal(messages.length, 0)
request.callback(1, 200)
request.callback(5, 'v=0')
poll()
assert.equal(messages[0].type, 'client-ready')
callback({ type: 'message', data: JSON.stringify({ label: 'rtvi-ai', type: 'bot-ready', data: { version: '2.5.0' } }) })
for (const action of ['start', 'start', 'finish', 'finish', 'start', 'cancel']) edge(action)
assert.deepEqual(inputs, [false, true, false, true, false])
assert.deepEqual(
  messages.slice(1).map((m) => m.data.payload.type),
  ['ptt.start', 'ptt.finish', 'ptt.start', 'ptt.cancel'],
)
assert.equal(messages[1].data.payload.turnId, messages[2].data.payload.turnId)
assert.notEqual(messages[1].data.payload.turnId, messages[3].data.payload.turnId)
assert(paused)
edge('start')
button({ pressed: true })
button({ pressed: false })
assert.equal(inputs.at(-1), true)
edge('finish')
button({ pressed: true })
edge('start')
edge('cancel')
assert.equal(inputs.at(-1), true)
button({ pressed: false })
assert.equal(inputs.at(-1), false)
level({ direction: 'input', value: 0.8 })
assert.deepEqual(mouths, [0])
for (const value of [0, 200, 200, 1000, 4000, 0, 800]) level({ direction: 'output', value: value / 32768 })
assert.deepEqual(mouths, [0, 0.1, 0.5, 1, 0, 0.4])
callback({ type: 'disconnected' })
let stopped = false
const stopping = Promise.resolve(stop()).then(() => {
  stopped = true
})
await new Promise((resolve) => setImmediate(resolve))
assert.equal(stopped, false)
assert.equal(audioClosed, false)
assert.equal(performanceClosed, false)
releasePeer()
await stopping
assert(audioClosed && performanceClosed)
assert.equal(paused, false)
level({ direction: 'output', value: 0.5 })
assert.deepEqual(mouths, [0, 0.1, 0.5, 1, 0, 0.4, 0])
assert(closed)
console.log('PASS: gated input, ready, duplicate edges, finish, cancel, playback lip sync, face pause, peer close')
