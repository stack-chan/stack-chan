import assert from 'node:assert/strict'
import { Host } from './host.mjs'
import { attempt, agent, opus } from './hub.mjs'

export function configDuringPlayback(module) {
  const host = new Host(), hub = host.hub
  host.boot(module)
  host.until(() => Boolean(host.body), 'registration HTTP response opened')
  assert.equal(host.event(2), 0)
  assert.equal(host.body, undefined)
  assert.equal(host.handles.size, 0)

  function settings(id) {
    return [{id: 'other', metadata: {description: 'x'.repeat(17 * 1024)}}, {id, isDefault: true}]
  }
  function change(revision) {
    hub.configRevision = revision
    hub.agents = settings(revision)
    hub.text('control', {type: 'configuration.changed', configRevision: revision})
  }
  function configAck(revision) {
    return hub.sent.some(m => m.type === 'configuration.ack' && m.configRevision === revision)
  }

  hub.agents = settings(agent)
  host.boot(module)
  host.until(() => hub.channels.has('control'), 'control for overlapping configuration')
  hub.openSession()
  host.until(() => hub.sent.some(m => m.type === 'conversation.audio.ack' && m.ok), 'ensemble ready')
  assert.equal(host.scheduled, 20)

  function stream(sequence, frames, updates, maxIdleTicks) {
    const key = attempt(sequence), initial = host.writes, drains = host.drains
    hub.start(key)
    host.until(() => host.writes === initial + 480, 'first PCM before refresh')
    const queue = hub.channels.get('ensemble')
    let idle = 0, longestIdle = 0, peakQueue = 0, inspected = hub.sent.length
    let lastWrite = host.now, maxWriteGapMs = 0
    for (let i = 0; i < frames; ++i) {
      if (i === 650) {
        assert.ok(configAck('latest'), 'superseding revision acknowledged before the next notification')
        assert.equal(host.event(1), 0)
        assert.equal(host.balloon, 'latest')
      }
      if (updates.has(i)) change(updates.get(i))
      queue.push({kind: 3, data: opus})
      const before = host.writes
      host.tick()
      idle = host.writes === before ? idle + 1 : 0
      if (host.writes !== before) {
        maxWriteGapMs = Math.max(maxWriteGapMs, host.now - lastWrite)
        lastWrite = host.now
      }
      longestIdle = Math.max(longestIdle, idle)
      peakQueue = Math.max(peakQueue, queue.length)
      while (inspected < hub.sent.length) {
        const msg = hub.sent[inspected++]
        if (msg.type === 'configuration.ack')
          assert.ok(hub.fetchedRevisions.includes(msg.configRevision), 'ACK followed its configuration fetch')
      }
    }
    console.log('Concurrent playback', {frames, maxSilentMs: longestIdle * 20, maxWriteGapMs, peakQueue, remaining: queue.length})
    assert.ok(longestIdle <= maxIdleTicks, 'bounded PCM write pause during control traffic')
    assert.ok(peakQueue <= maxIdleTicks, 'refresh must keep pace with incoming Opus packets')
    assert.equal(queue.length, 0, 'queued audio caught up during sustained playback')
    const latest = [...updates.values()].at(-1)
    assert.ok(configAck(latest), 'latest settings acknowledged during sustained playback')
    assert.equal(host.event(1), 0)
    assert.equal(host.balloon, latest, 'latest fetched settings applied before playback ended')
    hub.end(key)
    host.until(() => hub.completed.has(sequence), 'correct played ACK after concurrent refresh')
    assert.equal(host.drains, drains + 1)
    assert.equal(host.output - initial, (1 + frames) * 480)
  }

  stream(1, 300, new Map([[0, 'single']]), 1)
  // Cross the heartbeat interval as the Hub sends multiple revisions during speech.
  stream(2, 1200, new Map([[0, 'first'], [20, 'second'], [25, 'latest'], [650, 'long-run']]), 2)

  // The notification arrives before the configuration read replica catches up.
  const previousFetches = hub.configs
  hub.text('control', {type: 'configuration.changed', configRevision: 'delayed'})
  hub.configRevision = 'stale-snapshot'
  hub.agents = settings('stale-snapshot')
  host.until(() => hub.configs > previousFetches, 'stale snapshot fetched for delayed revision')
  hub.configRevision = 'delayed'
  hub.agents = settings('delayed')
  let hiddenAssignment = false
  for (let i = 0; i < 1000 && !configAck('delayed'); ++i) {
    host.tick()
    host.balloon = undefined
    assert.equal(host.event(1), 0)
    assert.notEqual(host.balloon, 'stale-snapshot', 'tap never reveals the stale response')
    if (!configAck('delayed')) {
      hiddenAssignment ||= host.balloon === undefined
      if (host.balloon !== undefined)
        assert.equal(host.balloon, 'long-run', 'tap preserves the published assignment until the requested revision applies')
    }
  }
  assert.ok(configAck('delayed'), 'delayed revision eventually acknowledged')
  assert.equal(hiddenAssignment, false, 'pending refresh keeps the current assignment visible')
  assert.equal(configAck('stale-snapshot'), false, 'no ACK for an unrequested revision')
  assert.equal(hub.fetchedRevisions.at(-1), 'delayed', 'stale snapshot cannot satisfy the newer notification')
  assert.equal(host.event(1), 0)
  assert.equal(host.balloon, 'delayed')

  const stopped = attempt(3)
  hub.start(stopped)
  host.until(() => host.ownsAudio && host.writes > host.output, 'active audio before competing stop')
  change('stop-refresh')
  host.until(() => Boolean(host.body?.length), 'configuration response pending before stop')
  const beforeStop = host.writes
  hub.channels.get('ensemble').push({kind: 3, data: opus})
  hub.end(stopped)
  hub.text('control', {type: 'conversation.audio.stop', ...stopped, requestId: 'competing-stop'})
  host.until(() => hub.sent.some(m => m.type === 'conversation.audio.ack' && m.requestId === 'competing-stop' && m.ok),
    'stop while config response is open', 1)
  host.until(() => configAck('stop-refresh'), 'configuration completes after interrupt')
  assert.equal(host.writes, beforeStop, 'stop took precedence over queued PCM')
  assert.ok(!hub.completed.has(stopped.sequence), 'stopped attempt has no played ACK')
  assert.equal(host.ownsAudio, false)
  const disconnected = attempt(4)
  hub.start(disconnected)
  host.until(() => host.ownsAudio && host.writes > host.output, 'active audio before disconnect')
  change('disconnected-refresh')
  host.until(() => Boolean(host.body?.length), 'configuration response pending before disconnect')
  const beforeDisconnect = host.writes
  hub.channels.get('ensemble').push({kind: 3, data: opus})
  hub.end(disconnected)
  hub.channels.get('control').push({kind: 5})
  host.tick()
  assert.equal(host.writes, beforeDisconnect, 'control disconnect precedes queued PCM')
  assert.equal(host.body, undefined)
  assert.equal(host.handles.size, 0)
  assert.equal(hub.channels.size, 0)
  assert.equal(host.ownsAudio, false)
  assert.equal(configAck('disconnected-refresh'), false)
  assert.equal(host.event(1), 0)
  assert.equal(host.balloon, 'stop-refresh', 'disconnect discards the unverified candidate')
  assert.ok(!hub.completed.has(disconnected.sequence))
  assert.equal(host.event(2), 0)
  assert.equal(host.body, undefined)
  assert.equal(host.handles.size, 0)
}
