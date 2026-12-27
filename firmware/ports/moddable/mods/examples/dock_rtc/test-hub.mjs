import assert from 'node:assert/strict'
import { spawnSync } from 'node:child_process'
import { readFileSync } from 'node:fs'
import { runInNewContext } from 'node:vm'

const invalidPort = spawnSync(
  process.execPath,
  ['mods/examples/dock_rtc/provision.mjs', 'https://hub.test:0', 'token', 'ca', 'archive', 'page'],
  { encoding: 'utf8' },
)
assert.equal(invalidPort.status, 1)
assert.match(invalidPort.stderr, /Error: Invalid origin/)

const source = readFileSync('mods/examples/dock_rtc/hub.js', 'utf8')
  .replace(/^import .*$/gm, '')
  .replace('export default ', '')
const config = JSON.stringify({ origin: 'https://hub.test', token: 't'.repeat(32), ca: '-----BEGIN CERTIFICATE-----' })
let saved,
  erased = false,
  overlap = false,
  active = true,
  fail = false
class Flash {
  byteLength = 0x40000
  blockSize = 4096
  read(offset) {
    const v = new DataView(new ArrayBuffer(8))
    if (!offset) {
      v.setUint32(0, overlap ? 0x3f010 : 8192)
      v.setUint32(4, 0x58535f41)
    } else if (!erased) {
      v.setUint32(0, 0x44483031)
      v.setUint32(4, config.length)
    }
    return v.buffer
  }
  readString() {
    return config
  }
  erase(index) {
    assert.equal(index, 63)
    assert.equal(saved, config)
    erased = true
  }
}
const requests = []
const run = runInNewContext(source + '\nhubAnswer', {
  Flash,
  Preference: {
    get() {
      return saved
    },
    set(_, __, raw) {
      saved = raw
    },
  },
  async post(url, params) {
    requests.push([url, params.headers.Authorization])
    assert.equal(params.certificate, JSON.parse(config).ca)
    return {
      status: fail ? 401 : 200,
      text: async () => (url.endsWith('bootstrap') ? '{"runtime":"dock","ticket":"once"}' : 'v=0'),
    }
  },
})
const request = () =>
  run(
    'v=0',
    () => active,
    () => {},
  )
overlap = true
await assert.rejects(request(), /Invalid XSA/)
assert(!erased)
overlap = false
assert.equal(await request(), 'v=0')
assert(erased)
assert.deepEqual(requests, [
  ['https://hub.test/device/v3/dock/conversation-bootstrap', 'Bearer ' + 't'.repeat(32)],
  ['https://hub.test/device/v3/dock/live/sessions', 'Bearer once'],
])
active = false
await request()
assert.equal(requests.length, 3)
active = true
fail = true
await assert.rejects(request(), /Hub 401/)
assert.equal(requests.length, 4)
console.log(
  'PASS: independent pairing, NVS reboot, no XSA overlap, ticket exchange, cancellation, authentication failure',
)
