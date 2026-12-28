// Copyright (c) 2026 Shinya Ishikawa
// SPDX-License-Identifier: Apache-2.0

import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import test from 'node:test'
import { liveConversation } from '../session.js'

const source = readFileSync(new URL('../realtimeConversation.js', import.meta.url), 'utf8')
  .replace(/^import .*$/gm, '')
  .replace('export const LiveConversation', 'const LiveConversation')
const core = readFileSync(new URL('../core.js', import.meta.url), 'utf8').replace(
  "'realtimeConversation/tools'",
  JSON.stringify(new URL('../tools.js', import.meta.url).href),
)
const { default: Protocol } = await import(`data:text/javascript,${encodeURIComponent(core)}`)

function fixture() {
  const trace = []
  const timers = new Map()
  const events = []
  let peer
  class Transport {
    constructor(receiver) {
      assert.equal(peer, undefined)
      peer = this
      this.setReceiver(receiver)
    }
    setReceiver(receiver) {
      this.receive = receiver
    }
    start({ deferredMedia }) {
      assert.equal(deferredMedia, true)
      trace.push('preparing')
    }
    acceptAnswer(sdp) {
      trace.push(sdp)
    }
    setVolume() {}
    close() {
      trace.push('release')
    }
  }
  const Timer = {
    set(callback, delay) {
      timers.set(callback, delay)
      return callback
    },
    clear: (key) => timers.delete(key),
  }
  const options = {
    signaling: {
      createSession() {
        assert.fail('unexpected cold signaling')
      },
      hangup({ sessionId }) {
        trace.push(`hangup ${sessionId}`)
      },
    },
    onEvent(event) {
      events.push(event)
    },
  }
  const input = {}
  const output = {
    begin() {},
    async fence() {
      return []
    },
  }
  const bindings = {
    Timer,
    Transport,
    Protocol,
    liveConversation,
    preparedAudioRequirements: (transport) => ({ transport }),
    borrowLiveAudio: () => ({ preparedTransport: peer }),
    createVoiceScope: () => ({ signal: {}, abort() {}, dispose() {} }),
  }
  const LiveConversation = new Function(...Object.keys(bindings), `${source}\nreturn LiveConversation`)(
    ...Object.values(bindings),
  )
  return {
    trace,
    timers,
    events,
    create: (peer) => peer.create(options, {}),
    prepare: (signal) => LiveConversation.prepare({ signal }),
    offer: () => peer.receive({ type: 'offer', sdp: 'v=0\r\noffer' }),
    disconnect: () => peer.receive({ type: 'disconnected' }),
    message: (message) => peer.receive({ type: 'message', data: JSON.stringify(message) }),
    start(prepared, waitForSession, signal) {
      const conversation = prepared.create(options, { answer: 'v=0\r\nanswer', waitForSession })
      assert.equal(conversation.audio.transport, peer)
      return conversation.open({ media: { input, output }, signal })
    },
  }
}

test('the one-shot prepared peer waits for the Hub session ID and releases before remote finalization', async () => {
  const f = fixture()
  const preparing = f.prepare()
  f.offer()
  const peer = await preparing
  assert.equal(peer.sdp, 'v=0\r\noffer')
  assert.deepEqual(f.trace, ['preparing'])
  const ready = Promise.withResolvers()
  const started = f.start(peer, () => ready.promise)
  assert.throws(() => f.start(peer, () => ready.promise), /unavailable/)
  f.message({ type: 'session.started', session: { id: 'not_authoritative' } })
  assert.deepEqual(f.events, [])
  ready.resolve({ id: 'live_1' })
  const session = await started
  assert.equal(session.id, 'live_1')
  const cancellation = peer.cancel()
  assert.equal(typeof cancellation?.then, 'function')
  await cancellation
  assert.equal(f.trace.includes('release'), false)
  f.message({ type: 'session.started', session: { id: 'live_1' } })
  assert.deepEqual(f.events, [{ type: 'session.started', session: { id: 'live_1' } }])
  const result = await session.close({ mode: 'abort' })
  assert.equal(result.remoteFinalization, 'unknown')
  assert.deepEqual(f.trace, ['preparing', 'v=0\r\nanswer', 'hangup live_1', 'release'])
  assert.equal(f.timers.size, 0)
})

test('abort before offer and expiry after offer both release without activation', async () => {
  const cancelled = fixture()
  const controller = new AbortController()
  const preparing = cancelled.prepare(controller.signal)
  controller.abort(new Error('cancelled'))
  await assert.rejects(preparing, /cancelled/)
  assert.deepEqual(cancelled.trace, ['preparing', 'release'])
  assert.equal(cancelled.timers.size, 0)

  const expired = fixture()
  const opening = expired.prepare()
  expired.offer()
  const peer = await opening
  const [[timeout, delay]] = expired.timers
  assert.equal(delay, 60000)
  timeout()
  assert.throws(() => expired.start(peer, () => {}), /unavailable/)
  assert.deepEqual(expired.trace, ['preparing', 'release'])
})

test('a gesture claims a live offer before bootstrap and disarms the idle deadline', async () => {
  const f = fixture()
  const opening = f.prepare()
  f.offer()
  const peer = await opening
  const [deadline] = f.timers.keys()
  assert.equal(peer.available, true)
  assert.equal(peer.claim(), true)
  assert.equal(f.timers.has(deadline), false)
  assert.equal(f.timers.size, 1)
  f.disconnect()
  assert.equal(peer.available, false)
  assert.equal(peer.claim(), false)
  assert.equal(f.timers.size, 0)
  assert.deepEqual(f.trace, ['preparing', 'release'])
})

test('abort during activation hangs up a late authoritative session without starting audio', async () => {
  const f = fixture()
  const prepared = f.prepare()
  f.offer()
  const peer = await prepared
  const ready = Promise.withResolvers()
  const controller = new AbortController()
  const opened = f.start(peer, () => ready.promise, controller.signal)
  await Promise.resolve()
  controller.abort()
  await assert.rejects(opened)
  ready.resolve({ id: 'late_session' })
  await new Promise((resolve) => setImmediate(resolve))
  assert.deepEqual(f.events, [])
  assert.deepEqual(f.trace, ['preparing', 'v=0\r\nanswer', 'release', 'hangup late_session'])
  assert.equal(f.timers.size, 0)
})

test('provider termination during admission wins over a delayed ready response', async () => {
  const f = fixture()
  const preparing = f.prepare()
  f.offer()
  const peer = await preparing
  const ready = Promise.withResolvers()
  const started = f.start(peer, () => ready.promise)
  f.message({ type: 'session.closed', reason: 'provider_ended' })
  ready.resolve({ id: 'stale' })
  await assert.rejects(started, { code: 'closed' })
  assert.deepEqual(f.events, [])
  assert.deepEqual(f.trace, ['preparing', 'v=0\r\nanswer', 'release', 'hangup stale'])
  assert.equal(f.timers.size, 0)
})

test('failed options release the reserved peer without creating a session', async () => {
  const f = fixture()
  const prepared = f.prepare()
  f.offer()
  const peer = await prepared
  assert.throws(() => peer.create({ delegation: { kind: 'invalid' } }, {}))
  assert.throws(() => f.start(peer, () => {}), /unavailable/)
  assert.deepEqual(f.trace, ['preparing', 'release'])
})

test('preparation owns the peer until audio acquisition hands it to the protocol', async () => {
  for (const claimed of [false, true]) {
    for (const expire of [false, true]) {
      const f = fixture()
      const controller = new AbortController()
      const preparing = f.prepare(controller.signal)
      f.offer()
      const peer = await preparing
      if (claimed) assert.equal(peer.claim(), true)
      f.create(peer)
      assert.equal(peer.available, false)
      if (expire) {
        const [deadline] = f.timers.keys()
        deadline()
      } else controller.abort()
      assert.deepEqual(f.trace, ['preparing', 'release'])
      await peer.cancel()
      assert.deepEqual(f.trace, ['preparing', 'release'])
      assert.equal(f.timers.size, 0)
    }
  }
})
