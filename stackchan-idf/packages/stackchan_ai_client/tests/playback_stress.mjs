import assert from 'node:assert/strict'
import { Host } from './host.mjs'
import { opus } from './hub.mjs'

export function playbackStress(module) {
  const host = new Host(), hub = host.hub
  const key = {
    sessionId: 's'.repeat(128), turnId: 't'.repeat(128),
    deliveryAttemptToken: 'd'.repeat(256), sequence: 2147483647,
  }
  hub.expectedAttempt = key
  host.boot(module)
  host.until(() => hub.channels.has('control'), 'control for maximum-size playback')
  hub.openSession(key.sessionId)
  host.until(() => hub.sent.some(m => m.type === 'conversation.audio.ack' && m.ok), 'open long session ID')
  assert.equal(host.scheduled, 20)

  function fullFrame(data) {
    const bytes = Buffer.byteLength(JSON.stringify({...data, text: ''}))
    hub.text('ensemble', {...data, text: 'x'.repeat(8192 - bytes)})
    assert.equal(hub.channels.get('ensemble').at(-1).data.length, 8192)
  }

  fullFrame({type: 'ensemble.playback.start', ...key, contentType: 'audio/opus',
    sampleRate: 24000, frameDurationMs: 20})
  for (let i = 0; i < 3; ++i) hub.text('control', {type: 'heartbeat.ack'})
  for (let i = 0; i < 12 && !host.ownsAudio; ++i) host.tick(20)
  assert.ok(host.ownsAudio, 'start after queued control messages')

  for (let i = 1; i <= 5; ++i) {
    hub.channels.get('ensemble').push({kind: 3, data: opus})
    host.tick(20)
    assert.equal(host.writes, i * 480, 'consume each Opus frame at the scheduled cadence')
  }
  fullFrame({type: 'ensemble.playback.end', ...key})
  for (let i = 0; i < 12 && !hub.completed.has(key.sequence); ++i) host.tick(20)
  assert.ok(hub.completed.has(key.sequence), 'ACK for maximum-size IDs after drain')
  const receiptCount = () => hub.sent.filter(m => m.type === 'ensemble.playback.ack').length
  fullFrame({type: 'ensemble.playback.end', ...key})
  for (let i = 0; i < 12 && receiptCount() < 2; ++i) host.tick(20)
  assert.equal(receiptCount(), 2, 'replay a cached ACK for long IDs')
  assert.equal(host.drains, 1)
  assert.equal(host.output, 5 * 480)
  assert.equal(host.event(2), 0)
}
