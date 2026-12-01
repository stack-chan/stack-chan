import assert from 'node:assert/strict'
import { Host, packageModule } from './host.mjs'
import { attempt, sessionId } from './hub.mjs'

const [productionPath, fixturePath] = process.argv.slice(2)
assert.ok(productionPath && fixturePath, 'node test.mjs production.scmod fixture.scmod')
const production = packageModule(productionPath), fixture = packageModule(fixturePath)
const host = new Host(), hub = host.hub
const acks = () => hub.sent.filter(m => m.type === 'ensemble.playback.ack')
const ready = () => hub.channels.has('control')
const session = () => {
  const count = hub.sent.length
  hub.openSession()
  host.until(() => hub.sent.slice(count).some(m => m.type === 'conversation.audio.ack' && m.ok), 'open session')
}

hub.pollErrors.push('authorization_pending', 'slow_down')
host.boot(fixture)
host.until(() => hub.polls === 2, 'OAuth polling')
const delayed = host.now
host.until(ready, 'registration and config')
assert.ok(host.now - delayed >= 6000, 'slow_down increased interval')
assert.ok(host.draws.some(d => d.op === 155), 'activation QR presented to main screen')
assert.equal(hub.configs, 1)
assert.equal(hub.authorizations, 1)
host.event(2)
const previousDraws = host.draws.length
host.boot(fixture)
host.until(ready, 'reuse persisted token')
assert.equal(hub.authorizations, 1)
assert.equal(hub.configs, 2)
assert.equal(host.event(1), 0)
assert.equal(host.balloon, 'agent-default')
assert.equal(host.draws.length, previousDraws)
hub.text('control', {type: 'configuration.changed', configRevision: 'new-revision'})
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
host.until(() => host.ownsAudio, 'begin interrupted turn')
hub.text('control', {type: 'conversation.audio.stop', ...interrupted, requestId: 'stop'})
hub.end(interrupted)
host.until(() => hub.sent.some(m => m.type === 'conversation.audio.ack' && m.requestId === 'stop' && m.ok),
  'acknowledge interruption')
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
hub.start(attempt(5))
host.until(() => host.ownsAudio, 'active audio before shutdown')
host.event(2)
assert.equal(host.ownsAudio, false)
assert.ok(!hub.completed.has(5))

host.boot(fixture)
host.until(ready, 'control after MOD exit')
session()
hub.start(attempt(6))
host.until(() => host.ownsAudio, 'active audio before token revocation')
hub.valid = false
const oldAuth = hub.authorizations
hub.text('control', {type: 'configuration.changed', configRevision: 'revoked'})
host.until(() => hub.authorizations > oldAuth, 'revocation invalidates persisted credential')
assert.ok(!hub.channels.size)
assert.equal(host.ownsAudio, false)
assert.ok(!hub.completed.has(6))
host.event(2)

for (const [key, value] of [['baseUrl', 'https://other.invalid'], ['hardwareId', 'stackchan:02:00:00:00:00:ff']]) {
  const moved = new Host()
  moved.boot(fixture)
  moved.until(() => moved.hub.channels.has('control'), 'initial credential')
  moved.event(2)
  moved.prefs.set('stackchanAI/' + key, {kind: 3, data: Buffer.from(value)})
  if (key === 'baseUrl') moved.hub.origin = value
  else moved.hub.hardware = value
  moved.hub.requests.length = 0
  moved.boot(fixture)
  moved.until(() => moved.hub.requests.length > 0, 'different credential scope')
  assert.deepEqual(moved.hub.requests, ['/device/v1/oauth/device_authorization'])
  moved.event(2)
}

const unassigned = new Host()
unassigned.hub.agents = []
unassigned.boot(fixture)
unassigned.until(() => unassigned.hub.channels.has('control'), 'empty assignment')
assert.equal(unassigned.event(1), 0)
assert.equal(unassigned.balloon, 'No agent assigned')
unassigned.event(2)

const expired = new Host()
expired.hub.expiresIn = 1
expired.boot(fixture)
expired.until(() => expired.hub.authorizations === 2, 'expired activation replaced')
assert.equal(expired.hub.polls, 0)
expired.event(2)

const stock = new Host()
stock.boot(production)
stock.until(() => stock.hub.channels.has('control'), 'stock control open')
stock.hub.openSession()
stock.until(() => stock.socketBusy > 0, 'stock second worker hits singleton')
assert.ok(!stock.hub.channels.has('ensemble'))
assert.equal(stock.hub.completed.size, 0)
stock.event(2)
console.log('PC mock Hub: registration, reboot, config update, Opus host calls, drain/ACK, interrupt, reconnect, expiry and shutdown passed.')
console.log('Production adapter: singleton mock host returned SC_BUSY on second worker. No playback ACK.')
