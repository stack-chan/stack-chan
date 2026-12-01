import assert from 'node:assert/strict'
import {execFileSync} from 'node:child_process'
import {fileURLToPath} from 'node:url'

const codec = fileURLToPath(new URL('./opus_fixture.py', import.meta.url))
export const opus = execFileSync('python3', [codec, 'encode'])
export const decode = packet => execFileSync('python3', [codec, 'decode'], {input: packet})
export const origin = 'https://hub.invalid'
export const hardware = 'stackchan:02:00:00:00:00:01'
export const device = 'device-test'
export const sessionId = 'session-test'
export const agent = 'agent-default'
export const activation = origin + '/activate?user_code=TEST-ABCD'

export function attempt(sequence) {
  return { sessionId, sequence, turnId: 'turn-' + sequence, deliveryAttemptToken: 'delivery-' + sequence }
}

export class Hub {
  token = 'test-only-credential'
  requests = []
  agents = [{id: 'agent-other'}, {id: agent, isDefault: true}]
  sent = []
  completed = new Set()
  polls = 0
  authorizations = 0
  configs = 0
  configRevision = 'fixture-revision'
  fetchedRevisions = []
  tickets = new Map()
  channels = new Map()
  ticketId = 0
  ticketLength = 0
  valid = true
  origin = origin
  hardware = hardware
  pollErrors = []
  expiresIn = 30

  http(method, url, contentType, authorization, body) {
    const path = new URL(url).pathname
    assert.equal(new URL(url).origin, this.origin)
    this.requests.push(path)
    const form = new URLSearchParams(body)
    if (path.startsWith('/device/v1/oauth/')) {
      assert.equal(authorization, '')
      assert.equal(method, 1)
      assert.match(contentType, /^application\/x-www-form-urlencoded/)
      assert.equal(form.get('client_id'), 'stackchan-ai-firmware')
      if (path.endsWith('/device_authorization')) {
        assert.equal(form.get('scope'), 'device:connect')
        assert.equal(form.get('hardware_id'), this.hardware)
        const code = 'device+code/' + ++this.authorizations
        this.code = code
        return [200, { device_code: code, user_code: 'TEST-ABCD', verification_uri_complete: activation,
          interval: 1, expires_in: this.expiresIn }]
      }
      assert.equal(path, '/device/v1/oauth/token')
      assert.equal(form.get('grant_type'), 'urn:ietf:params:oauth:grant-type:device_code')
      assert.equal(form.get('device_code'), this.code)
      ++this.polls
      const error = this.pollErrors.shift()
      if (error) return [400, {error, error_description: error}]
      return [200, {access_token: this.token, device_id: device, token_type: 'Bearer'}]
    }
    assert.equal(authorization, 'Bearer ' + this.token)
    if (!this.valid) return [401, {error: 'invalid_token'}]
    if (path === '/device/v1/config') {
      assert.equal(method, 0)
      ++this.configs
      this.fetchedRevisions.push(this.configRevision)
      return [200, {agents: this.agents, configRevision: this.configRevision}]
    }
    assert.equal(method, 1)
    assert.ok(['/device/v1/ws-tickets', '/device/v1/ensemble/ws-tickets'].includes(path), path)
    const ticket = ('fixture+' + ++this.ticketId + '/=').padEnd(this.ticketLength, 'x')
    this.tickets.set(ticket, path.replace('ws-tickets', 'ws'))
    return [201, {ticket}]
  }

  open(raw) {
    const url = new URL(raw)
    assert.equal(url.origin, this.origin.replace('https:', 'wss:'))
    const ticket = url.searchParams.get('ticket')
    assert.equal(this.tickets.get(ticket), url.pathname)
    this.tickets.delete(ticket)
    const lane = url.pathname.includes('/ensemble/') ? 'ensemble' : 'control'
    assert.ok(!this.channels.has(lane))
    this.channels.set(lane, [{kind: 1}])
    if (lane === 'ensemble') this.text(lane, {type: 'ensemble.playback.ready', protocolVersion: 1, deviceId: device})
    return lane
  }

  text(lane, data) {
    this.channels.get(lane).push({kind: 2, data: Buffer.from(JSON.stringify(data))})
  }

  openSession(id = sessionId) {
    this.text('control', {type: 'conversation.audio.open', direction: 'downstream',
      sessionId: id, agentId: agent, requestId: 'open-' + this.ticketId})
  }

  start(key) {
    this.text('ensemble', { type: 'ensemble.playback.start', ...key, contentType: 'audio/opus',
      sampleRate: 24000, frameDurationMs: 20, text: 'test' })
    this.channels.get('ensemble').push({kind: 3, data: opus})
  }

  end(key) {
    this.text('ensemble', { type: 'ensemble.playback.end', ...key })
  }

  send(lane, raw) {
    const msg = JSON.parse(raw)
    this.sent.push(msg)
    if (msg.type === 'heartbeat') this.text(lane, {type: 'heartbeat.ack'})
    if (msg.type !== 'ensemble.playback.ack') return
    assert.equal(lane, 'ensemble')
    assert.deepEqual(msg, {type: 'ensemble.playback.ack', ...(this.expectedAttempt ?? attempt(msg.sequence)), status: 'played'})
    this.completed.add(msg.sequence)
  }
}
