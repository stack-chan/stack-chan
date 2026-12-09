import assert from 'node:assert/strict'
import { registerHooks } from 'node:module'
import test from 'node:test'

for (const playbackRate of [48000, 16000]) {
  test(`the CoreS3 lease follows the native ${playbackRate} Hz playback rate and requested duplex mode`, async (t) => {
    const calls = []
    globalThis.Native = () => class {}
    globalThis.native =
      (entry) =>
      (...args) => {
        if (entry === 'xs_live_audio_playback_rate') return playbackRate
        calls.push([entry, ...args])
      }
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
      `../esp32/audio-lease.js?playbackRate=${playbackRate}`
    )
    for (const [requirements, expected] of [
      [liveAudioRequirements, false],
      [fullDuplexAudioRequirements, true],
    ]) {
      const lease = openRealtimeAudioLease({ budget: { maxBufferedBytes: 131072, maxBufferedMs: 1000 }, requirements })
      assert.deepEqual(calls.at(-1), ['xs_live_audio_lease_open', expected])
      assert.equal(requirements.output[0].sampleRate, playbackRate)
      assert.equal(lease.output.format.sampleRate, playbackRate)
      assert.equal(amp.sampleRate, playbackRate)
      await lease.setInputEnabled(false)
      assert.deepEqual(calls.at(-1), ['xs_live_audio_lease_input', false])
      await lease.close()
      assert.deepEqual(calls.at(-1), ['xs_live_audio_lease_close'])
      assert.equal(amp.sampleRate, 24000)
    }
  })
}
