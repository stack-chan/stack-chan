import { createHash, randomUUID, timingSafeEqual } from 'node:crypto'
import { readFile } from 'node:fs/promises'
import { createServer } from 'node:https'
import { pathToFileURL } from 'node:url'

const lease = 8000
const assets = new Map([
  ['/', ['index.html', 'text/html; charset=utf-8']],
  ['/index.html', ['index.html', 'text/html; charset=utf-8']],
  ['/phone.css', ['phone.css', 'text/css; charset=utf-8']],
  ['/phone.js', ['phone.js', 'text/javascript; charset=utf-8']],
])

function fail(status, message) {
  throw Object.assign(new Error(message), { status })
}

function digest(value) {
  return createHash('sha256').update(value).digest()
}

async function readBody(req) {
  const chunks = []
  let size = 0
  for await (const chunk of req) {
    size += chunk.length
    if (size > 64 * 1024) fail(413, 'body too large')
    chunks.push(chunk)
  }
  try {
    const body = JSON.parse(Buffer.concat(chunks).toString() || '{}')
    if (body && typeof body === 'object' && !Array.isArray(body)) return body
  } catch {}
  fail(400, 'expected JSON object')
}

const metricEvents = new Set([
  'call-start', 'ring', 'channel-open', 'channel-timeout', 'pong', 'pong-timeout', 'mute',
  'ice-path', 'inbound-rtp', 'outbound-rtp', 'first-observed-duplex-rtp',
  'control-press', 'control-blocked', 'command-send', 'receipt', 'ack', 'motion-timeout', 'yaw-fault', 'end',
])
const numericMetrics = [
  'atMs', 'epochMs', 'bufferedBytes', 'browserRevision', 'elapsedMs', 'inputAtMs', 'deviceTicks', 'seq', 'roundTripMs',
  'rttSeconds', 'packetsSent', 'packetsReceived', 'packetsLost', 'jitterSeconds',
  'concealedSamples', 'concealmentEvents',
]
const candidateTypes = ['host', 'srflx', 'prflx', 'relay']
const metricEnums = {
  local: candidateTypes, remote: candidateTypes, channelState: ['connecting', 'open', 'closing', 'closed'],
  direction: ['up', 'down', 'left', 'right'], type: ['neck', 'stop', 'step', 'yaw'],
  reason: ['torque', 'feedback', 'pose', 'superseded', 'busy', 'rate', 'release-required', 'write', 'deadline', 'driver', 'unsupported', 'stale-feedback', 'no-progress', 'limit', 'speed'],
}

function sanitizeMetrics(samples) {
  if (!Array.isArray(samples) || !samples.length || samples.length > 32) fail(400, 'expected 1 to 32 metrics')
  return samples.map(sample => {
    if (!metricEvents.has(sample?.event)) fail(400, 'unexpected metric')
    const clean = { event: sample.event }
    for (const key of numericMetrics) {
      if (Number.isFinite(sample[key])) clean[key] = sample[key]
    }
    if (sample.type === 'yaw' && Number.isFinite(sample.velocity) && Math.abs(sample.velocity) <= 1)
      clean.velocity = sample.velocity
    for (const key of ['muted', 'applied', 'late']) {
      if (typeof sample[key] === 'boolean') clean[key] = sample[key]
    }
    for (const [key, allowed] of Object.entries(metricEnums)) {
      if (allowed.includes(sample[key])) clean[key] = sample[key]
    }
    return clean
  })
}

export function signaling({ callerToken, deviceToken, iceServers = [], iceTransportPolicy = 'all', now = Date.now, onMetrics }) {
  if (![callerToken, deviceToken].every(token => typeof token === 'string' && /^[A-Za-z0-9_-]{32,}$/.test(token)) ||
      callerToken === deviceToken) throw new Error('Supply distinct caller and device tokens of at least 32 base64url characters')
  if (!Array.isArray(iceServers) || !['all', 'relay'].includes(iceTransportPolicy)) throw new Error('Invalid ICE configuration')
  const tokens = { caller: digest(callerToken), device: digest(deviceToken) }
  const lastSeen = { caller: -Infinity, device: -Infinity }
  let call, lastEndedId

  function signal(method, path, role, body) {
    const t = now()
    if (call && (t - lastSeen.caller >= lease || (!call.answerSent && t - lastSeen.device >= lease))) call = undefined
    if ((method === 'GET' && path === '/api/call') || (method === 'POST' && path === '/api/poll')) {
      lastSeen[role] = t
      if (!call) return { state: 'idle' }
      const { id, state, answer, offer } = call
      if (role === 'device') return state === 'ringing' ? { id, state, neckControlAllowed: true } : { id, state, answer }
      return state === 'offered' ? { id, state, offer } : { id, state }
    }
    if (method === 'GET' && path === '/api/ice') return { iceServers, iceTransportPolicy }
    if (method !== 'POST') fail(405, 'method not allowed')
    if (path === '/api/call') {
      if (role !== 'caller') fail(403, 'caller only')
      if (call) fail(409, 'busy')
      if (t - lastSeen.device >= lease) fail(503, 'device unavailable')
      lastSeen.caller = t
      call = { id: randomUUID(), state: 'ringing' }
      return { ...call }
    }

    const match = /^\/api\/call\/([a-f\d-]+)\/(accept|offer|answer|end|metrics|media-status)$/.exec(path)
    if (match?.[2] === 'media-status') {
      if (role !== 'device') fail(403, 'device only')
      return { state: match[1] === lastEndedId ? 'ended' : match[1] === call?.id ? 'active' : 'unknown' }
    }
    if (!call || !match || match[1] !== call.id) fail(404, 'unknown call')
    const action = match[2]
    if (action === 'metrics') {
      if (role !== 'caller') fail(403, 'caller only')
      const samples = sanitizeMetrics(body.samples)
      onMetrics?.(call.id, samples)
      return { received: samples.length }
    }
    if (action === 'end') {
      lastEndedId = call.id
      if (call.answerSent) lastSeen.device = -Infinity
      call = undefined
      return { state: 'idle' }
    }
    const [requiredRole, previous, next] = {
      accept: ['device', 'ringing', 'accepted'],
      offer: ['device', 'accepted', 'offered'],
      answer: ['caller', 'offered', 'answered'],
    }[action]
    if (role !== requiredRole) fail(403, 'forbidden action')
    if (call.state !== previous) fail(409, 'unexpected call state')
    if (action !== 'accept') {
      if (typeof body.sdp !== 'string' || !body.sdp.startsWith('v=0')) fail(400, 'expected SDP')
      call[action] = body.sdp
    }
    call.state = next
    lastSeen[role] = t
    return { id: call.id, state: call.state }
  }

  return async (req, res) => {
    res.setHeader('Cache-Control', 'no-store')
    res.setHeader('Referrer-Policy', 'no-referrer')
    res.setHeader('X-Content-Type-Options', 'nosniff')
    res.setHeader('X-Frame-Options', 'DENY')
    try {
      const asset = assets.get(req.url)
      if (req.method === 'GET' && asset) {
        const bytes = await readFile(new URL('./public/' + asset[0], import.meta.url))
        res.writeHead(200, { 'Content-Type': asset[1] }).end(bytes)
        return
      }
      if (!req.url.startsWith('/api/')) fail(404, 'unknown route')
      const credential = /^Bearer ([A-Za-z0-9_-]+)$/.exec(req.headers.authorization || '')
      const supplied = digest(credential?.[1] || '')
      const role = Object.keys(tokens).find(key => timingSafeEqual(supplied, tokens[key]))
      if (!role) fail(401, 'unauthorized')
      const body = req.method === 'POST' ? await readBody(req) : {}
      const result = signal(req.method, req.url, role, body)
      if (role === 'device' && result.answer) {
        res.once('finish', () => {
          if (call?.id === result.id) call.answerSent = true
        })
      }
      res.writeHead(200, { 'Content-Type': 'application/json' }).end(JSON.stringify(result))
    } catch (error) {
      res.writeHead(error.status || 500, { 'Content-Type': 'application/json' })
        .end(JSON.stringify({ error: error.status ? error.message : 'internal error' }))
    }
  }
}

if (process.argv[1] && pathToFileURL(process.argv[1]).href === import.meta.url) {
  const env = process.env
  const handler = signaling({
    callerToken: env.PHONE_NECK_CALLER_TOKEN,
    deviceToken: env.PHONE_NECK_DEVICE_TOKEN,
    iceServers: JSON.parse(env.PHONE_NECK_ICE_SERVERS || '[]'),
    iceTransportPolicy: env.PHONE_NECK_ICE_POLICY || 'all',
  })
  const host = env.PHONE_NECK_HOST || '127.0.0.1'
  const port = Number(env.PHONE_NECK_PORT || 8443)
  const server = createServer({
    key: await readFile(env.PHONE_NECK_TLS_KEY),
    cert: await readFile(env.PHONE_NECK_TLS_CERT),
    requestTimeout: 10000,
  }, handler)
  server.listen(port, host, () => console.log('Listening on HTTPS at', host, server.address().port))
}
