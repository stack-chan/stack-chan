import assert from 'node:assert/strict'
import { registerHooks } from 'node:module'
import test from 'node:test'

test('the CoreS3 lease selects simultaneous capture only for a full duplex request', async (t) => {
  const calls = []
  globalThis.Native = () => class {}
  globalThis.native =
    (entry) =>
    (...args) =>
      calls.push([entry, ...args])
  globalThis.amp = { sampleRate: 24000 }
  const hook = registerHooks({
    resolve(specifier, context, next) {
      if (specifier === 'timer') return next('data:text/javascript,export default {}', context)
      return next(specifier, context)
    },
  })
  t.after(() => {
    hook.deregister()
    delete globalThis.amp
    delete globalThis.native
    delete globalThis.Native
  })
  const { liveAudioRequirements, fullDuplexAudioRequirements, openRealtimeAudioLease } = await import(
    '../esp32/audio-lease.js'
  )
  for (const [requirements, expected] of [
    [liveAudioRequirements, false],
    [fullDuplexAudioRequirements, true],
  ]) {
    const lease = openRealtimeAudioLease({ budget: { maxBufferedBytes: 131072, maxBufferedMs: 1000 }, requirements })
    assert.deepEqual(calls.at(-1), ['xs_live_audio_lease_open', expected])
    assert.equal(amp.sampleRate, 48000)
    await lease.setInputEnabled(false)
    assert.deepEqual(calls.at(-1), ['xs_live_audio_lease_input', false])
    await lease.close()
    assert.deepEqual(calls.at(-1), ['xs_live_audio_lease_close'])
    assert.equal(amp.sampleRate, 24000)
  }
})
