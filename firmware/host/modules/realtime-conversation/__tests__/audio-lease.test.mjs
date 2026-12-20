import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import test from 'node:test'
import { runInNewContext } from 'node:vm'

test('a live lease accepts one stop cue and drains it before releasing the speaker', async () => {
  const calls = []
  const amp = { sampleRate: 24000 }
  const source = readFileSync(new URL('../esp32/audio-lease.js', import.meta.url), 'utf8')
    .replace("import Timer from 'timer'", '')
    .replaceAll('export ', '')
  const open = runInNewContext(`${source}\nopenRealtimeAudioLease`, {
    amp,
    Timer: { set: setTimeout },
    Native: () => class {},
    native: (name) => () => {
      calls.push(name.replace('xs_live_audio_lease_', ''))
      if (name.endsWith('_cue_pending')) return calls.filter((call) => call === 'cue_pending').length === 1
      return name.endsWith('_quiet') ? calls.filter((call) => call === 'quiet').length > 1 : true
    },
  })
  const lease = open({ budget: { maxBufferedBytes: 131072, maxBufferedMs: 1000 } })
  assert.equal(lease.output.laneCount, 2)
  assert.equal(lease.output.tryPlayStopCue(), false)
  lease.output.begin('live', 0)
  assert.equal(lease.output.tryPlayStopCue(), true)
  assert.equal(lease.output.tryPlayStopCue(), false)
  const [receipt] = await lease.output.fence(1)
  assert.equal(receipt.state, 'interrupted')
  assert.deepEqual(calls, ['open', 'stop_cue', 'fence', 'quiet', 'quiet'])
  await Promise.all([lease.close(), lease.close()])
  assert.equal(lease.output.tryPlayStopCue(), false)
  assert.deepEqual(calls, ['open', 'stop_cue', 'fence', 'quiet', 'quiet', 'cue_pending', 'cue_pending', 'close'])
  assert.equal(amp.sampleRate, 24000)
})
