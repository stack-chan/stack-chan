import assert from 'node:assert/strict'
import { configDuringPlayback } from './config_during_playback.mjs'
import { playbackStress } from './playback_stress.mjs'
import { Host, packageModule } from './host.mjs'
import { agent, attempt, sessionId } from './hub.mjs'

const [productionPath] = process.argv.slice(2)
assert.ok(productionPath, 'node test.mjs production.scmod')
const production = packageModule(productionPath)
const host = new Host(), hub = host.hub
const acks = () => hub.sent.filter(m => m.type === 'ensemble.playback.ack')
const ready = () => hub.channels.has('control')
const session = (id = sessionId) => {
  const count = hub.sent.length
  hub.openSession(id)
  host.until(() => hub.sent.slice(count).some(m => m.type === 'conversation.audio.ack' && m.ok), 'open session')
}

hub.pollErrors.push('authorization_pending', 'slow_down')
host.boot(production)
host.until(() => hub.polls === 2, 'OAuth polling')
const delayed = host.now
host.until(ready, 'registration and config')
assert.ok(host.now - delayed >= 6000, 'slow_down increased interval')
assert.ok(host.draws.some(d => d.op === 155), 'activation QR presented to main screen')
assert.equal(hub.configs, 1)
assert.equal(hub.authorizations, 1)
host.event(2)
const previousDraws = host.draws.length
host.boot(production)
host.until(ready, 'reuse persisted token')
assert.equal(hub.authorizations, 1)
assert.equal(hub.configs, 2)
assert.equal(host.event(1), 0)
assert.equal(host.balloon, 'agent-default')
assert.equal(host.draws.length, previousDraws)
hub.configRevision = 'new-revision'
hub.text('control', {type: 'configuration.changed', configRevision: hub.configRevision})
host.until(() => hub.sent.some(m => m.type === 'configuration.ack' && m.configRevision === 'new-revision'),
  'configuration change acknowledgement')
assert.equal(hub.configs, 3)
session()

function play(sequence) {
  const key = attempt(sequence)
  const writes = host.writes, drains = host.drains
  hub.start(key)
  host.until(() => host.writes === writes + 480, 'one 20 ms PCM frame')
  hub.end({...key, deliveryAttemptToken: 'stale'})
  host.tick()
  assert.equal(host.drains, drains, 'mismatched attempt must not end current playback')
  hub.end(key)
  host.onDrain = () => assert.ok(!hub.completed.has(sequence), 'ACK before drain returned')
  host.until(() => hub.completed.has(sequence), 'played acknowledgement')
  host.onDrain = undefined
  assert.equal(host.drains, drains + 1)
  const before = acks().length
  hub.end(key)
  host.until(() => acks().length === before + 1, 'duplicate end replays acknowledgement')
  assert.equal(host.writes, writes + 480)
}

play(1)
const interrupted = attempt(2)
hub.start(interrupted)
host.onDrain = () => hub.text('control', {type: 'conversation.audio.stop', ...interrupted, requestId: 'stop'})
hub.end(interrupted)
host.until(() => hub.sent.some(m => m.type === 'conversation.audio.ack' && m.requestId === 'stop' && m.ok),
  'acknowledge interruption')
host.onDrain = undefined
hub.end(interrupted)
host.tick()
assert.ok(!hub.completed.has(2))

const disconnected = attempt(3)
hub.start(disconnected)
hub.end(disconnected)
const ticketBefore = hub.ticketId
host.onDrain = () => hub.channels.get('ensemble').push({kind: 5})
host.until(() => hub.ticketId > ticketBefore && hub.channels.has('ensemble'), 'fresh ticket after disconnect')
host.onDrain = undefined
assert.ok(!hub.completed.has(3))
play(4)
const earlyStop = attempt(5)
hub.start(earlyStop)
host.until(() => host.ownsAudio, 'active playback before interruption')
hub.text('control', {type: 'conversation.audio.stop', ...earlyStop, requestId: 'early-stop'})
hub.end(earlyStop)
host.until(() => hub.sent.some(m => m.requestId === 'early-stop' && m.ok), 'stop before drain')
assert.equal(host.ownsAudio, false)
assert.ok(!hub.completed.has(5))

hub.start(attempt(6))
host.until(() => host.ownsAudio, 'active audio before shutdown')
host.event(2)
assert.equal(host.ownsAudio, false)
assert.ok(!hub.completed.has(6))

host.boot(production)
host.until(ready, 'control after MOD exit')
session()
const lost = attempt(1)
const beforeLoss = host.writes
const tickets = hub.ticketId
host.failNextPlaybackAck = true
hub.start(lost)
hub.end(lost)
host.until(() => !host.failNextPlaybackAck && hub.ticketId > tickets && hub.channels.has('ensemble'),
  'fresh connection after failed ACK send')
assert.equal(host.output, beforeLoss + 480)
const afterLoss = acks().length
hub.end({...lost, deliveryAttemptToken: 'another-attempt'})
host.tick()
assert.equal(acks().length, afterLoss, 'a different attempt token has no receipt')
hub.end(lost)
host.until(() => acks().length === afterLoss + 1, 'retry end after lost ACK')
hub.start(lost)
hub.end(lost)
host.until(() => acks().length === afterLoss + 2, 'retry whole delivery after lost ACK')
assert.deepEqual(acks().at(-1), {type: 'ensemble.playback.ack', ...lost, status: 'played'})
assert.equal(host.writes, beforeLoss + 480)

session('replacement')
const afterReplay = acks().length
hub.end({...lost, sessionId: 'replacement'})
host.tick()
assert.equal(acks().length, afterReplay, 'another session cannot inherit the receipt')
session()
const beforeNew = acks().length
hub.start(lost)
hub.end(lost)
host.until(() => acks().length === beforeNew + 1, 'fresh session plays reused ID')
assert.equal(host.writes, beforeLoss + 960)
const beforeOverlap = hub.ticketId
hub.start(attempt(2))
host.until(() => host.ownsAudio, 'active playback before a stale start')
hub.start(lost)
hub.end(attempt(2))
host.until(() => acks().length > beforeNew + 1 || (hub.ticketId > beforeOverlap && hub.channels.has('ensemble')),
  'reconnect after overlap')
assert.equal(acks().length, beforeNew + 1, 'overlapping streams cannot be acknowledged as played')
hub.start(attempt(6))
host.until(() => host.ownsAudio, 'active audio before token revocation')
hub.valid = false
const oldAuth = hub.authorizations
hub.text('control', {type: 'configuration.changed', configRevision: 'revoked'})
host.until(() => hub.authorizations > oldAuth, 'revocation invalidates persisted credential')
assert.ok(!hub.channels.size)
assert.equal(host.ownsAudio, false)
assert.ok(!hub.completed.has(6))
host.balloon = undefined
assert.equal(host.event(1), 0)
assert.equal(host.balloon, undefined, 'revocation removes the former assignment')
hub.valid = true
host.until(ready, 'control after fresh authorization')
session()
const beforeRetry = acks().length
hub.end(lost)
host.tick()
assert.equal(acks().length, beforeRetry, 'revoked credentials invalidate receipts even for reused IDs')
host.event(2)

for (const [key, value] of [['baseUrl', 'https://other.invalid'], ['hardwareId', 'stackchan:02:00:00:00:00:ff']]) {
  const moved = new Host()
  moved.boot(production)
  moved.until(() => moved.hub.channels.has('control'), 'initial credential')
  moved.event(2)
  moved.prefs.set('stackchanAI/' + key, {kind: 3, data: Buffer.from(value)})
  if (key === 'baseUrl') moved.hub.origin = value
  else moved.hub.hardware = value
  moved.hub.requests.length = 0
  moved.boot(production)
  moved.until(() => moved.hub.requests.length > 0, 'different credential scope')
  assert.deepEqual(moved.hub.requests, ['/device/v1/oauth/device_authorization'])
  moved.event(2)
}

const unassigned = new Host()
unassigned.hub.agents = []
unassigned.boot(production)
unassigned.until(() => unassigned.hub.channels.has('control'), 'empty assignment')
assert.equal(unassigned.event(1), 0)
assert.equal(unassigned.balloon, 'No agent assigned')
unassigned.event(2)

const expired = new Host()
expired.hub.expiresIn = 1
expired.boot(production)
expired.until(() => expired.hub.authorizations === 2, 'expired activation replaced')
assert.equal(expired.hub.polls, 0)
expired.event(2)

const large = new Host()
large.hub.token = 'fixture-token.'.padEnd(1024, 't')
large.hub.ticketLength = 120
large.hub.agents = [
  {id: 'other', metadata: {description: 'x'.repeat(17 * 1024)}},
  {id: agent, isDefault: true},
]
large.boot(production)
large.until(() => large.hub.channels.has('control'), 'large configuration and opaque control ticket')
assert.equal(large.event(1), 0)
assert.equal(large.balloon, agent)
large.hub.openSession()
large.until(() => large.hub.channels.has('ensemble'), 'opaque ensemble ticket')
large.event(2)
large.boot(production)
large.until(() => large.hub.channels.has('control'), 'reuse full-size access token')
assert.equal(large.hub.authorizations, 1)
large.event(2)

playbackStress(production)
configDuringPlayback(production)

console.log('Production .scmod passed registration, configuration, concurrent workers, playback, drain/ACK and cancellation against the PC mock Hub.')
