import assert from 'node:assert/strict'
import { registerHooks } from 'node:module'
import test from 'node:test'

const id = 'dd746900-5645-4960-b23b-e2997c395d80'
const endpoint = { origin: 'https://phone.test', deviceToken: 'x'.repeat(32), certificate: 'test CA' }
const settled = () => new Promise((resolve) => setImmediate(resolve))
const ok = (value) => ({ ok: true, value })
const motionFailure = { ok: false, error: { code: 'motion-failed', message: 'Unavailable' } }
let fixtureNumber = 0

async function fixture(t, { grant, failNeck = false, openingAudio, openCamera } = {}) {
  const events = []
  const timers = new Map()
  const requirements = { duplex: 'full' }
  const borrowed = {}
  const speaker = {}
  let peer
  let audioOptions
  let signalState = { id, state: 'ringing', ...(grant === undefined ? {} : { neckControlAllowed: grant }) }

  class Peer {
    constructor(callback, audioLease) {
      assert.equal(audioLease, borrowed)
      this.callback = callback
      this.stats = { renderedSamples: 0 }
      peer = this
    }

    bindYaw(callId) {
      events.push(['bind', callId])
      assert.equal(callId, id)
      return true
    }

    unbindYaw() {
      events.push(['unbind'])
    }

    start(options) {
      assert.equal(options.audioWithoutControl, true)
      events.push(['start-peer'])
      this.callback({ type: 'offer', sdp: 'v=0\r\na=setup:active\r\n' })
    }

    acceptAnswer(answer) {
      events.push(['answer', answer])
    }

    send(data) {
      events.push(['send', JSON.parse(data)])
    }

    offerCameraFrame(buffer) {
      events.push(['frame', buffer.byteLength])
      return true
    }

    clearCameraFrame() {
      events.push(['clear-frame'])
    }

    async close() {
      events.push(['peer-close'])
    }
  }

  const audioLease = {
    input: {},
    output: {},
    setVolume(value) {
      events.push(['volume', value])
    },
    async setInputEnabled(enabled) {
      events.push(['input', enabled])
    },
    async close() {
      events.push(['audio-close'])
    },
  }
  const microphone = {
    runtime: {
      async acquire(input, output, requested, options) {
        assert.equal(input, microphone)
        assert.equal(output, speaker)
        assert.equal(requested, requirements)
        audioOptions = options
        events.push(['audio-acquire'])
        await openingAudio
        return audioLease
      },
    },
  }
  const fixtureId = ++fixtureNumber
  globalThis.audioCallTestFixture = {
    Peer,
    requirements,
    borrowLiveAudio(input, output) {
      assert.equal(input, audioLease.input)
      assert.equal(output, audioLease.output)
      return borrowed
    },
    async request(url, options) {
      const path = new URL(url).pathname
      assert.equal(options.headers.Authorization, `Bearer ${endpoint.deviceToken}`)
      assert.equal(options.certificate, endpoint.certificate)
      assert.equal(options.method, 'POST')
      events.push(['post', path])
      if (path.endsWith('/offer')) {
        assert.match(JSON.parse(options.body).sdp, /^v=0/)
        signalState = { id, state: 'answered', answer: 'v=0\r\na=setup:passive\r\n' }
      }
      if (path.endsWith('/end')) signalState = { state: 'idle' }
      const payload = path === '/api/poll' ? signalState : { id, state: 'active' }
      return { ok: true, text: async () => JSON.stringify(payload) }
    },
    timer: {
      set(run, delay = 0) {
        const timer = { run, delay }
        timers.set(timer, delay)
        return timer
      },
      clear(timer) {
        timers.delete(timer)
      },
    },
  }
  const trace = globalThis.trace
  globalThis.trace = () => {}
  t.after(() => {
    globalThis.trace = trace
    delete globalThis.audioCallTestFixture
  })
  const aliases = {
    'realtimeConversation/transport': 'export default f.Peer',
    'realtimeConversation/audioLease':
      'export const borrowLiveAudio = f.borrowLiveAudio, fullDuplexAudioRequirements = f.requirements',
    'realtimeConversation/http': 'export default f.request',
    timer: 'export default f.timer',
    time: 'export default { ticks: 0, delta: (start, end) => end - start }',
  }
  const sourceAliases = {
    'stackchan/voice/scope': new URL('../../voice/scope.ts', import.meta.url),
    'stackchan-result': new URL('../../util/result.ts', import.meta.url),
  }
  const hook = registerHooks({
    resolve(specifier, context, next) {
      if (Object.hasOwn(aliases, specifier)) {
        const source = `const f = globalThis.audioCallTestFixture; ${aliases[specifier]}\n// fixture ${fixtureId}`
        return next(`data:text/javascript,${encodeURIComponent(source)}`, context)
      }
      if (Object.hasOwn(sourceAliases, specifier)) return next(sourceAliases[specifier], context)
      return next(specifier, context)
    },
  })
  let createAudioCall
  try {
    ;({ createAudioCall } = await import(`../esp32/audio-call.js?fixture=${fixtureId}`))
  } finally {
    hook.deregister()
  }

  const capability = createAudioCall({
    microphone,
    speaker,
    openCamera,
    motion: {
      async acquireTorque(mode) {
        events.push(['torque', mode])
        return ok({
          async prepareYawPWM() {
            events.push(['prepare'])
            return failNeck ? motionFailure : ok(undefined)
          },
          async close() {
            events.push(['torque-close'])
            return ok(undefined)
          },
        })
      },
    },
    openPerformance() {
      events.push(['performance'])
      return {
        connected: () => events.push(['performance-connected']),
        close: () => events.push(['performance-close']),
      }
    },
  })
  const opened = capability.listen({ endpoint })
  assert.ok(opened.ok)
  const listener = opened.value
  const incoming = Promise.withResolvers()
  listener.subscribeIncoming(incoming.resolve)

  return {
    listener,
    incoming: incoming.promise,
    events,
    timers,
    get startedAudio() {
      return audioOptions
    },
    async connect(session) {
      const states = []
      session.subscribeState((snapshot) => states.push(snapshot))
      await settled()
      const timer = [...timers.keys()].find(({ delay }) => delay === 1000)
      assert.ok(timer, 'an unanswered call polls signaling')
      timers.delete(timer)
      timer.run()
      await settled()
      peer.callback({ type: 'message', data: JSON.stringify({ type: 'ping', callId: id }) })
      return states
    },
    emit(event) {
      peer.callback(event)
    },
    requestCamera(enabled, callId = id) {
      peer.callback({ type: 'message', data: JSON.stringify({ type: 'camera', callId, enabled }) })
    },
    level(direction, value) {
      audioOptions.onLevel({ direction, value })
    },
  }
}

test('answer grants audio and neck only after local consent for the registered caller', async (t) => {
  const app = await fixture(t, { grant: true })
  const incoming = await app.incoming
  const ringing = []
  assert.equal(incoming.id, id)
  incoming.subscribeState((state) => ringing.push(state))
  assert.deepEqual(ringing, ['ringing'])
  assert.deepEqual(app.events, [['post', '/api/poll']])

  const accepted = await incoming.accept({ neckControl: true })
  assert.ok(accepted.ok)
  assert.equal(accepted.value.id, id)
  assert.deepEqual(ringing, ['ringing', 'accepting'])
  assert.deepEqual(
    app.events.filter(([name]) => name === 'input' || name === 'start-peer'),
    [['input', false], ['start-peer']],
  )
  assert.deepEqual(
    app.events.filter(([name]) => ['torque', 'prepare', 'bind', 'start-peer'].includes(name)),
    [['torque', 'yaw-pwm'], ['prepare'], ['bind', id], ['start-peer']],
  )
  const states = await app.connect(accepted.value)
  assert.deepEqual(states.at(-1), { state: 'connected', neckControl: 'active' })
  const remoteAnswer = app.events.findIndex(([name]) => name === 'answer')
  assert.ok(remoteAnswer >= 0)
  assert.equal(app.events.slice(remoteAnswer + 1).find(([name]) => name === 'input')?.[1], true)
  assert.deepEqual(
    app.events.find(([name]) => name === 'send'),
    ['send', { type: 'pong', callId: id }],
  )

  const levels = []
  const unsubscribe = accepted.value.subscribePlaybackLevel((level) => levels.push(level))
  app.level('input', 0.25)
  app.level('output', 0.5)
  unsubscribe()
  app.level('output', 0.75)
  assert.deepEqual(levels, [0.5])
  assert.ok((await accepted.value.setMuted(true)).ok)
  assert.deepEqual(app.events.at(-1), ['input', false])
  assert.ok((await accepted.value.setMuted(false)).ok)
  assert.deepEqual(app.events.at(-1), ['input', true])

  app.emit({ type: 'control-disconnected' })
  await settled()
  assert.deepEqual(states.at(-1), { state: 'connected', neckControl: 'unavailable' })
  assert.ok(app.events.some(([name]) => name === 'unbind'))
  assert.ok(app.events.some(([name]) => name === 'torque-close'))
  assert.ok(!app.events.some(([name]) => name === 'audio-close' || name === 'peer-close'))
  assert.ok((await accepted.value.setMuted(true)).ok)
  assert.ok((await app.listener.close()).ok)
  assert.equal(states.at(-1).state, 'closed')
  assert.equal(ringing.at(-1), 'closed')
  assert.ok(app.events.some(([name]) => name === 'audio-close'))
  assert.equal(app.timers.size, 0)
})

for (const { label, grant, neckControl, expected } of [
  { label: 'without local consent', grant: true, neckControl: false, expected: 'disabled' },
  { label: 'without an authenticated grant', grant: undefined, neckControl: true, expected: 'unavailable' },
  { label: 'with a truthy grant of the wrong type', grant: 'true', neckControl: true, expected: 'unavailable' },
]) {
  test(`the caller can speak ${label} for neck control`, async (t) => {
    const app = await fixture(t, { grant })
    const incoming = await app.incoming
    const accepted = await incoming.accept({ neckControl })
    assert.ok(accepted.ok)
    const states = await app.connect(accepted.value)
    assert.deepEqual(states.at(-1), { state: 'connected', neckControl: expected })
    assert.ok(!app.events.some(([name]) => name === 'torque' || name === 'bind'))
    assert.ok((await app.listener.close()).ok)
  })
}

test('a failed neck preparation releases torque and keeps the audio call available', async (t) => {
  const app = await fixture(t, { grant: true, failNeck: true })
  const accepted = await (await app.incoming).accept({ neckControl: true })
  assert.ok(accepted.ok)
  const states = await app.connect(accepted.value)
  assert.deepEqual(states.at(-1), { state: 'connected', neckControl: 'unavailable' })
  assert.ok(!app.events.some(([name]) => name === 'bind' || name === 'audio-close'))
  assert.equal(app.events.filter(([name]) => name === 'torque-close').length, 1)
  assert.ok((await app.listener.close()).ok)
})

test('closing the listener during audio acquisition releases a late lease without starting a peer', async (t) => {
  const openingAudio = Promise.withResolvers()
  const app = await fixture(t, { grant: true, openingAudio: openingAudio.promise })
  const incoming = await app.incoming
  const acceptance = incoming.accept({ neckControl: true })
  await settled()
  assert.ok(app.startedAudio, 'the audio acquisition has started')

  const closing = app.listener.close()
  await settled()
  assert.ok(app.startedAudio.signal.aborted)
  openingAudio.resolve()
  assert.equal((await acceptance).ok, false)
  assert.ok((await closing).ok)
  assert.ok((await app.listener.close()).ok)
  const closed = app.events.filter(([name]) => name === 'audio-close' || name === 'torque-close')
  assert.deepEqual(closed.map(([name]) => name).sort(), ['audio-close', 'torque-close'])
  assert.ok(!app.events.some(([name]) => name === 'start-peer' || name === 'bind'))
  assert.equal(app.timers.size, 0)
})

test('acceptance snapshots the explicit neck choice before starting asynchronous setup', async (t) => {
  const app = await fixture(t, { grant: true })
  const incoming = await app.incoming
  const options = { neckControl: false }
  const opening = incoming.accept(options)
  options.neckControl = true
  const accepted = await opening
  assert.ok(accepted.ok)
  const states = await app.connect(accepted.value)
  assert.deepEqual(states.at(-1), { state: 'connected', neckControl: 'disabled' })
  assert.ok(!app.events.some(([name]) => name === 'torque' || name === 'bind'))
  assert.ok((await app.listener.close()).ok)
})

test('a mute requested while connecting remains in effect when the SDP answer arrives', async (t) => {
  const app = await fixture(t, { grant: true })
  const accepted = await (await app.incoming).accept({ neckControl: false })
  assert.ok(accepted.ok)
  assert.ok((await accepted.value.setMuted(true)).ok)
  const states = await app.connect(accepted.value)
  assert.deepEqual(states.at(-1), { state: 'connected', neckControl: 'disabled' })
  assert.ok(!app.events.some(([name, enabled]) => name === 'input' && enabled))
  assert.ok((await accepted.value.setMuted(false)).ok)
  assert.deepEqual(app.events.at(-1), ['input', true])
  assert.ok((await app.listener.close()).ok)
})

test('camera sharing requires consent, the matching call, and a browser request', async (t) => {
  const received = []
  const app = await fixture(t, {
    async openCamera(options) {
      received.push(options)
      return ok({
        async capture(request) {
          assert.deepEqual(request, options)
          return ok({
            ...options,
            buffer: new ArrayBuffer(96 * 96 * 2),
            [Symbol.dispose]() {
              received.push('frame-released')
            },
          })
        },
        async close() {
          received.push('camera-closed')
          return ok()
        },
      })
    },
  })
  const incoming = await app.incoming
  assert.equal(incoming.cameraAvailable, true)
  const accepted = await incoming.accept({ neckControl: false, camera: true })
  assert.ok(accepted.ok)
  app.requestCamera(true)
  await app.connect(accepted.value)
  app.requestCamera(true, 'stale-call')
  await settled()
  assert.deepEqual(received, [])

  app.requestCamera(true)
  await settled()
  assert.deepEqual(received, [{ width: 96, height: 96, imageType: 'rgb565le' }, 'frame-released'])
  assert.ok(app.events.some(([name, bytes]) => name === 'frame' && bytes === 18432))
  assert.deepEqual(app.events.find(([name, message]) => name === 'send' && message.type === 'camera-status')?.[1], {
    type: 'camera-status',
    callId: id,
    state: 'on',
  })

  app.requestCamera(false)
  await settled()
  assert.equal(received.at(-1), 'camera-closed')
  assert.deepEqual(app.events.at(-1), ['send', { type: 'camera-status', callId: id, state: 'off' }])
  assert.equal(app.timers.size, 1, 'only the call watchdog remains')
  assert.ok((await app.listener.close()).ok)
})

test('a browser request cannot start the camera without local permission', async (t) => {
  const app = await fixture(t, {
    async openCamera() {
      assert.fail('camera opened without permission')
    },
  })
  const accepted = await (await app.incoming).accept({ neckControl: false })
  assert.ok(accepted.ok)
  await app.connect(accepted.value)
  app.requestCamera(true)
  await settled()
  assert.deepEqual(app.events.at(-1), ['send', { type: 'camera-status', callId: id, state: 'unavailable' }])
  assert.ok((await accepted.value.setMuted(true)).ok)
  assert.ok((await app.listener.close()).ok)
})

test('control loss releases an in-flight camera frame without ending audio', async (t) => {
  const capture = Promise.withResolvers()
  let releaseFrame = 0
  let closeCamera = 0
  let started
  const app = await fixture(t, {
    async openCamera(_options, signal) {
      started = signal
      return ok({
        capture: () => capture.promise,
        async close() {
          closeCamera++
          return ok()
        },
      })
    },
  })
  const accepted = await (await app.incoming).accept({ neckControl: false, camera: true })
  assert.ok(accepted.ok)
  await app.connect(accepted.value)
  app.requestCamera(true)
  await settled()
  assert.equal(started.aborted, false)
  app.emit({ type: 'control-disconnected' })
  assert.equal(started.aborted, true)
  capture.resolve(
    ok({
      width: 96,
      height: 96,
      imageType: 'rgb565le',
      buffer: new ArrayBuffer(18432),
      [Symbol.dispose]() {
        releaseFrame++
      },
    }),
  )
  await settled()
  assert.equal(releaseFrame, 1)
  assert.equal(closeCamera, 1)
  assert.ok(!app.events.some(([name]) => name === 'frame' || name === 'audio-close'))
  assert.ok((await app.listener.close()).ok)
})

test('call teardown reports camera release errors after closing audio and the transport', async (t) => {
  const app = await fixture(t, {
    async openCamera() {
      return ok({
        async capture() {
          return ok(undefined)
        },
        async close() {
          return { ok: false, error: { code: 'camera-failed', message: 'Camera deinit failed' } }
        },
      })
    },
  })
  const accepted = await (await app.incoming).accept({ neckControl: false, camera: true })
  assert.ok(accepted.ok)
  await app.connect(accepted.value)
  app.requestCamera(true)
  await settled()
  const result = await accepted.value.close()
  assert.ok(result.ok === false && result.error.code === 'lifecycle-failed')
  assert.ok(app.events.some(([name]) => name === 'audio-close'))
  assert.ok(app.events.some(([name]) => name === 'peer-close'))
  assert.ok((await app.listener.close()).ok)
  assert.equal(app.timers.size, 0)
})
