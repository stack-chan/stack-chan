import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import test from 'node:test'
import { runInNewContext } from 'node:vm'

const source = readFileSync(new URL('../esp32/audio-lease.js', import.meta.url), 'utf8')
  .replace("import Timer from 'timer'", '')
  .replaceAll('export ', '')

test('a live lease accepts one stop cue and drains it before releasing the speaker', async () => {
  const calls = []
  const amp = { sampleRate: 24000 }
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

test('audio metering reuses native storage without mutating retained notifications', async () => {
  let tick
  const targets = []
  const samples = []
  const open = runInNewContext(`${source}\nopenRealtimeAudioLease`, {
    amp: {},
    Timer: {
      repeat(callback) {
        tick = callback
        return callback
      },
      clear() {},
    },
    Native: () => class {},
    native: (name) => (target) => {
      if (name !== 'xs_io_audio_levels') return
      targets.push(target)
      return Object.assign(target, { micLevel: targets.length * 8192, outputIdleMs: 0, referenceLevel: 16384 })
    },
  })
  const lease = open({
    budget: { maxBufferedBytes: 131072, maxBufferedMs: 1000 },
    onLevel: (level) => samples.push(level),
  })
  tick()
  tick()
  await lease.close()
  assert.equal(targets[0], targets[1])
  assert.deepEqual(
    samples.map(({ direction, value }) => [direction, value]),
    [
      ['input', 0.25],
      ['output', 0.5],
      ['input', 0.5],
      ['output', 0.5],
    ],
  )
})
