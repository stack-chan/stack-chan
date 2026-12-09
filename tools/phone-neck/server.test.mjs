import assert from 'node:assert/strict'
import { once } from 'node:events'
import { createServer } from 'node:http'
import test from 'node:test'
import { signaling } from './server.mjs'

const caller = 'a'.repeat(32)
const device = 'b'.repeat(32)
const offer = 'v=0\r\ns=phone neck offer'
const answer = 'v=0\r\ns=phone neck answer'

async function fixture(t, onMetrics) {
  let clock = 0
  const server = createServer(signaling({ callerToken: caller, deviceToken: device, now: () => clock, onMetrics }))
  server.listen(0, '127.0.0.1')
  await once(server, 'listening')
  t.after(() => new Promise(resolve => server.close(resolve)))
  async function api(token, path, method = 'POST', body = {}) {
    const response = await fetch('http://127.0.0.1:' + server.address().port + '/api/' + path, {
      method,
      headers: { Authorization: 'Bearer ' + token, 'Content-Type': 'application/json' },
      body: method === 'POST' ? JSON.stringify(body) : undefined,
    })
    return [response.status, await response.json()]
  }
  return { api, advance: dt => { clock += dt } }
}

test('registered caller can negotiate one call only after the device accepts it', async t => {
  const { api } = await fixture(t)
  assert.equal((await api('stranger', 'poll'))[0], 401)
  assert.equal((await api(caller, 'call'))[0], 503)
  await api(device, 'poll')
  assert.equal((await api(device, 'call'))[0], 403)
  const [created, ring] = await api(caller, 'call')
  assert.equal(created, 200)
  assert.equal(ring.state, 'ringing')
  assert.equal((await api(caller, 'call'))[0], 409)
  assert.deepEqual(await api(device, 'poll'), [200, { ...ring, neckControlAllowed: true }])
  const call = 'call/' + ring.id + '/'
  assert.equal((await api(caller, call + 'accept'))[0], 403)
  assert.equal((await api(device, call + 'offer', 'POST', { sdp: offer }))[0], 409)
  assert.equal((await api(device, call + 'accept'))[0], 200)
  assert.equal((await api(device, call + 'offer', 'POST', { sdp: offer }))[0], 200)
  assert.deepEqual((await api(caller, 'call', 'GET'))[1], { ...ring, state: 'offered', offer })
  assert.equal((await api(device, call + 'answer', 'POST', { sdp: answer }))[0], 403)
  assert.equal((await api(caller, call + 'answer', 'POST', { sdp: answer }))[0], 200)
  assert.deepEqual((await api(device, 'poll'))[1], { ...ring, state: 'answered', answer })
  assert.equal((await api('stranger', call + 'end'))[0], 401)
  assert.deepEqual(await api(caller, call + 'end'), [200, { state: 'idle' }])
  assert.equal((await api(caller, 'call'))[0], 503)
  await api(device, 'poll')
  const [, next] = await api(caller, 'call')
  assert.notEqual(next.id, ring.id)
  assert.equal((await api(device, call + 'end'))[0], 404)
  assert.deepEqual(await api(device, 'poll'), [200, { ...next, neckControlAllowed: true }])
})

test('either peer going silent invalidates the call even if the other keeps polling', async t => {
  const { api, advance } = await fixture(t)
  for (const live of [caller, device]) {
    await api(device, 'poll')
    const [, ring] = await api(caller, 'call')
    advance(4000)
    assert.deepEqual(await api(live, 'poll'), [200, live === device ? { ...ring, neckControlAllowed: true } : ring])
    advance(4000)
    assert.deepEqual(await api(live, 'poll'), [200, { state: 'idle' }])
    assert.equal((await api(device, 'call/' + ring.id + '/accept'))[0], 404)
  }
})

async function offerAndAnswer(api) {
  await api(device, 'poll')
  const [, { id }] = await api(caller, 'call')
  await api(device, 'call/' + id + '/accept')
  await api(device, 'call/' + id + '/offer', 'POST', { sdp: offer })
  await api(caller, 'call/' + id + '/answer', 'POST', { sdp: answer })
  return id
}

test('a caller can end after the device consumes its answer and stops HTTPS for 24 seconds', async t => {
  const { api, advance } = await fixture(t)
  const id = await offerAndAnswer(api)
  const answerReply = [200, { id, state: 'answered', answer }]
  assert.deepEqual(await api(device, 'poll'), answerReply)
  assert.deepEqual(await api(device, 'poll'), answerReply)
  for (let elapsed = 0; elapsed < 24000; elapsed += 4000) {
    advance(4000)
    await api(caller, 'call', 'GET')
  }
  assert.deepEqual(await api(caller, 'call/' + id + '/end'), [200, { state: 'idle' }])
  assert.equal((await api(caller, 'call'))[0], 503)
  assert.deepEqual(await api(device, 'poll'), [200, { state: 'idle' }])
  const [, ring] = await api(caller, 'call')
  assert.notEqual(ring.id, id)
  assert.equal((await api(device, 'call/' + id + '/end'))[0], 404)
})

test('a device that never fetched the answer still needs to poll', async t => {
  const { api, advance } = await fixture(t)
  await offerAndAnswer(api)
  advance(5000)
  await api(caller, 'call', 'GET')
  advance(3000)
  assert.deepEqual(await api(device, 'poll'), [200, { state: 'idle' }])
})

test('active caller polls omit SDP and their absence expires a delivered call', async t => {
  const { api, advance } = await fixture(t)
  const id = await offerAndAnswer(api)
  await api(device, 'poll')
  assert.deepEqual(await api(caller, 'call', 'GET'), [200, { id, state: 'answered' }])
  advance(8000)
  assert.deepEqual(await api(device, 'poll'), [200, { state: 'idle' }])
})

test('metrics admit only a bounded batch from the caller and omit free-form fields', async t => {
  const batches = []
  const { api, advance } = await fixture(t, (id, samples) => batches.push({ id, samples }))
  const id = await offerAndAnswer(api)
  const path = 'call/' + id + '/metrics'
  const samples = [
    { event: 'ice-path', local: 'relay', remote: 'unknown text', password: 'secret', rttSeconds: 0.1 },
    { event: 'ack', seq: 4, applied: true, roundTripMs: 28, deviceTicks: 'bad value' },
  ]
  assert.equal((await api('stranger', path, 'POST', { samples }))[0], 401)
  assert.equal((await api(device, path, 'POST', { samples }))[0], 403)
  assert.equal((await api(caller, path, 'POST', { samples: Array(33).fill(samples[0]) }))[0], 400)
  assert.equal((await api(caller, path, 'POST', { samples: [{ event: 'private' }] }))[0], 400)
  assert.deepEqual(batches, [])
  await api(device, 'poll')
  advance(7000)
  assert.deepEqual(await api(caller, path, 'POST', { samples }), [200, { received: 2 }])
  assert.deepEqual(batches, [{ id, samples: [
    { event: 'ice-path', rttSeconds: 0.1, local: 'relay' },
    { event: 'ack', seq: 4, roundTripMs: 28, applied: true },
  ] }])
  advance(1000)
  assert.equal((await api(caller, path, 'POST', { samples }))[0], 404)
  assert.equal(batches.length, 1)
})
test('device can distinguish explicit hangup from signaling lease expiry during media fallback', async t => {
  const { api, advance } = await fixture(t)
  const id = await offerAndAnswer(api)
  const status = 'call/' + id + '/media-status'
  assert.equal((await api(caller, status))[0], 403)
  assert.deepEqual(await api(device, status), [200, { state: 'active' }])
  await api(caller, 'call/' + id + '/end')
  assert.deepEqual(await api(device, status), [200, { state: 'ended' }])
  const second = await offerAndAnswer(api)
  advance(16000)
  assert.deepEqual(await api(device, 'call/' + second + '/media-status'), [200, { state: 'unknown' }])
})
