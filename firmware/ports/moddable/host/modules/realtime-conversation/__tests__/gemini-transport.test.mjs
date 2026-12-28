import assert from 'node:assert/strict'
import test from 'node:test'
import { createGeminiTransport } from '../gemini-transport-core.js'

function fixture() {
  const log = []
  const state = {}
  class Peer {
    constructor(callback, lease) {
      state.receive = callback
      assert.equal(lease, audio)
    }
    start(options) {
      log.push(['start', options])
    }
    acceptAnswer(sdp) {
      log.push(['answer', sdp])
    }
    send(data) {
      log.push(['sent', data])
    }
    close() {
      log.push('peer close')
      return state.closing
    }
    setOutputIdle(value) {
      log.push(['idle', value])
    }
    interrupt() {
      log.push('interrupt')
    }
    get stats() {
      return { micLevel: 10 }
    }
  }
  const audio = {
    input: {},
    output: {
      begin(id, generation) {
        log.push(['begin', id, generation])
      },
      tryPlayStopCue() {
        return true
      },
    },
    setInput(enabled) {
      log.push(['input', enabled])
    },
    setVolume(gain) {
      log.push(['volume', gain])
    },
    async close() {
      log.push('audio close')
    },
  }
  const runtime = {
    async acquire(mic, spk, requirements, { signal, budget }) {
      assert.equal(mic, microphone)
      assert.equal(spk, speaker)
      assert.equal(requirements.nativeBackend, 'gemini-live-webrtc')
      assert.equal(budget.maxBufferedBytes, 131072)
      assert.equal(signal.aborted, false)
      log.push('acquiring')
      await state.acquiring
      return audio
    },
  }
  const microphone = { runtime }
  const speaker = { runtime }
  const Transport = createGeminiTransport({
    Peer,
    createVoiceScope: () => {
      const signal = { aborted: false }
      return {
        signal,
        abort() {
          signal.aborted = true
        },
      }
    },
    requirements: { nativeBackend: 'gpt-live-webrtc' },
    borrowLiveAudio(input, output) {
      assert.equal(input, audio.input)
      assert.equal(output, audio.output)
      return audio
    },
    uuid: () => '27c32898-252c-4296-a8ad-b767b027805c',
  })
  const events = []
  const transport = new Transport((event) => events.push(event), { microphone, speaker })
  return { state, transport, events, log }
}

test('Gemini opens a muted leased peer, forwards provider frames and interrupts without closing the lease', async () => {
  const { state, transport, events, log } = fixture()
  assert.equal(transport.attemptId, '27c32898-252c-4296-a8ad-b767b027805c')
  transport.setVolume(0.1)
  await transport.start()
  assert.deepEqual(log, [
    'acquiring',
    ['input', false],
    ['volume', 0.1],
    ['begin', transport.attemptId, 0],
    ['start', { gemini: true }],
  ])
  state.receive({ type: 'offer', sdp: 'offer' })
  transport.acceptAnswer('answer')
  state.receive({ type: 'message', data: '{"event_type":"interaction.connected"}' })
  transport.setMuted(false)
  transport.interrupt()
  transport.setOutputIdle(true)
  assert.equal(transport.stats.micLevel, 10)
  assert.deepEqual(log.slice(-4), [['answer', 'answer'], ['input', true], 'interrupt', ['idle', true]])
  assert.equal(transport.tryPlayStopCue(), true)
  transport.send('complete')
  state.receive({ type: 'disconnected' })
  assert.deepEqual(
    events.map((e) => e.type),
    ['offer', 'message', 'closed'],
  )
  const deferred = Promise.withResolvers()
  state.closing = deferred.promise
  const first = transport.close()
  assert.equal(transport.close(), first)
  await new Promise((resolve) => setImmediate(resolve))
  assert.deepEqual(log.slice(-2), [['input', false], 'peer close'])
  state.receive({ type: 'message', data: 'late' })
  assert.equal(events.length, 3)
  assert.throws(() => transport.send('late'))
  deferred.resolve()
  await first
  assert.equal(log.at(-1), 'audio close')
})

test('cancel while acquiring releases the late lease without opening a peer', async () => {
  const { state, transport, log } = fixture()
  const wait = Promise.withResolvers()
  state.acquiring = wait.promise
  const start = transport.start()
  await new Promise((resolve) => setImmediate(resolve))
  const close = transport.close()
  wait.resolve()
  await Promise.allSettled([start])
  await close
  assert.equal(state.receive, undefined)
  assert.equal(log.at(-1), 'audio close')
  assert.equal(log.filter((entry) => entry === 'audio close').length, 1)
})

test('a failed native peer close never publishes a released audio lease', async () => {
  const { state, transport, log } = fixture()
  await transport.start()
  state.closing = Promise.reject(new Error('not released'))
  await assert.rejects(transport.close(), /not released/)
  assert.ok(!log.includes('audio close'))
})
