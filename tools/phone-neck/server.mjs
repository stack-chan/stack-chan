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

export function signaling({ callerToken, deviceToken, iceServers = [], iceTransportPolicy = 'all', now = Date.now }) {
  if (![callerToken, deviceToken].every(token => typeof token === 'string' && /^[A-Za-z0-9_-]{32,}$/.test(token)) ||
      callerToken === deviceToken) throw new Error('Supply distinct caller and device tokens of at least 32 base64url characters')
  if (!Array.isArray(iceServers) || !['all', 'relay'].includes(iceTransportPolicy)) throw new Error('Invalid ICE configuration')
  const tokens = { caller: digest(callerToken), device: digest(deviceToken) }
  const lastSeen = { caller: -Infinity, device: -Infinity }
  let call

  function signal(method, path, role, body) {
    const t = now()
    if (call && t - Math.min(lastSeen.caller, lastSeen.device) >= lease) call = undefined
    if ((method === 'GET' && path === '/api/call') || (method === 'POST' && path === '/api/poll')) {
      lastSeen[role] = t
      if (!call) return { state: 'idle' }
      const { id, state, answer, offer } = call
      return role === 'device' ? { id, state, answer } : { id, state, offer }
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

    const match = /^\/api\/call\/([a-f\d-]+)\/(accept|offer|answer|end)$/.exec(path)
    if (!call || !match || match[1] !== call.id) fail(404, 'unknown call')
    const action = match[2]
    if (action === 'end') {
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
