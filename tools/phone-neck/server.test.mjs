import assert from 'node:assert/strict'
import { once } from 'node:events'
import { createServer } from 'node:http'
import test from 'node:test'
import { signaling } from './server.mjs'

const caller = 'a'.repeat(32)
const device = 'b'.repeat(32)
const offer = 'v=0\r\ns=phone neck offer'
const answer = 'v=0\r\ns=phone neck answer'

async function fixture(t) {
  let clock = 0
  const server = createServer(signaling({ callerToken: caller, deviceToken: device, now: () => clock }))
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
  assert.deepEqual(await api(device, 'poll'), [200, ring])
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
  const [, next] = await api(caller, 'call')
  assert.notEqual(next.id, ring.id)
  assert.equal((await api(device, call + 'end'))[0], 404)
  assert.deepEqual(await api(device, 'poll'), [200, next])
})

test('either peer going silent invalidates the call even if the other keeps polling', async t => {
  const { api, advance } = await fixture(t)
  for (const live of [caller, device]) {
    await api(device, 'poll')
    const [, ring] = await api(caller, 'call')
    advance(4000)
    assert.deepEqual(await api(live, 'poll'), [200, ring])
    advance(4000)
    assert.deepEqual(await api(live, 'poll'), [200, { state: 'idle' }])
    assert.equal((await api(device, 'call/' + ring.id + '/accept'))[0], 404)
  }
})
