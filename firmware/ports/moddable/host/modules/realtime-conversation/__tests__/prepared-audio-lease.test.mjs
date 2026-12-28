import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import test from 'node:test'

function loadAudioLease(calls, amp, Timer = {}) {
  const source = readFileSync(new URL('../esp32/audio-lease.js', import.meta.url), 'utf8').replace(
    "import Timer from 'timer'",
    '',
  )
  return new Function(
    'Native',
    'native',
    'Timer',
    'globalThis',
    source.replaceAll('\nexport ', '\n') +
      '\nreturn { preparedAudioRequirements, openRealtimeAudioLease, liveAudioRequirements };',
  )(
    () => class {},
    (name) =>
      (...args) => {
        calls.push([name, ...args])
        if (name.endsWith('_cue_pending')) return calls.filter(([fn]) => fn === name).length === 1
        if (name.endsWith('_stop_cue')) return true
      },
    Timer,
    { amp },
  )
}

test('scoped prepared media is not opened until acquisition and can be adopted only once', async () => {
  const amp = { sampleRate: 24000 }
  const calls = []
  const { preparedAudioRequirements, openRealtimeAudioLease } = loadAudioLease(calls, amp)
  const transport = {
    close() {
      calls.push(['peer close'])
    },
  }
  const requirements = preparedAudioRequirements(transport)
  const budget = { maxBufferedBytes: 131072, maxBufferedMs: 1000 }
  assert.deepEqual(calls, [])
  assert.equal(amp.sampleRate, 24000)
  const lease = openRealtimeAudioLease({ budget, requirements })
  assert.deepEqual(calls, [['xs_live_audio_lease_adopt', transport]])
  assert.equal(amp.sampleRate, 16000)
  await lease.setInputEnabled(false)
  lease.setVolume(0.2)
  assert.throws(() => openRealtimeAudioLease({ budget, requirements }), /already consumed/)
  await lease.close()
  await lease.close()
  assert.equal(amp.sampleRate, 24000)
  assert.deepEqual(calls.slice(1), [
    ['xs_live_audio_lease_input', false],
    ['xs_live_audio_lease_volume', 0.2],
    ['peer close'],
    ['xs_live_audio_lease_close'],
  ])
})

test('adopted audio releases only after the peer and the stop cue finish', async () => {
  const calls = []
  const amp = { sampleRate: 24000 }
  const { preparedAudioRequirements, openRealtimeAudioLease } = loadAudioLease(calls, amp, { set: setTimeout })
  const released = Promise.withResolvers()
  const requirements = preparedAudioRequirements({ close: () => released.promise })
  const lease = openRealtimeAudioLease({ requirements, budget: { maxBufferedBytes: 131072, maxBufferedMs: 1000 } })
  lease.output.begin('live', 0)
  assert.equal(lease.output.tryPlayStopCue(), true)
  const closing = lease.close()
  await new Promise((resolve) => setImmediate(resolve))
  assert.equal(calls.length, 2)
  assert.equal(amp.sampleRate, 16000)
  released.resolve()
  await closing
  assert.deepEqual(
    calls.slice(2).map(([name]) => name),
    ['xs_live_audio_lease_cue_pending', 'xs_live_audio_lease_cue_pending', 'xs_live_audio_lease_close'],
  )
  assert.equal(amp.sampleRate, 24000)
})

test('abort leaves local audio untouched and ordinary scoped media still opens normally', async () => {
  const amp = { sampleRate: 24000 }
  const calls = []
  const { preparedAudioRequirements, openRealtimeAudioLease, liveAudioRequirements } = loadAudioLease(calls, amp)
  const budget = { maxBufferedBytes: 131072, maxBufferedMs: 1000 }
  const requirements = preparedAudioRequirements({})
  assert.throws(() => openRealtimeAudioLease({ budget, requirements, signal: AbortSignal.abort() }))
  assert.equal(amp.sampleRate, 24000)
  assert.deepEqual(calls, [])
  const lease = openRealtimeAudioLease({ budget, requirements: liveAudioRequirements })
  await lease.close()
  assert.deepEqual(calls, [['xs_live_audio_lease_open'], ['xs_live_audio_lease_close']])
})

test('a failed level timer closes the prepared peer without adopting hardware', () => {
  const calls = []
  const amp = { sampleRate: 24000 }
  const { preparedAudioRequirements, openRealtimeAudioLease } = loadAudioLease(calls, amp, {
    repeat() {
      throw new Error('no timers')
    },
  })
  const requirements = preparedAudioRequirements({
    close() {
      calls.push(['peer close'])
    },
  })
  const budget = { maxBufferedBytes: 131072, maxBufferedMs: 1000 }
  assert.throws(() => openRealtimeAudioLease({ budget, requirements, onLevel() {} }), /no timers/)
  assert.deepEqual(calls, [['peer close']])
  assert.equal(amp.sampleRate, 24000)
})
