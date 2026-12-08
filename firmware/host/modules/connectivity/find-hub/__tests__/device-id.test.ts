import assert from 'node:assert/strict'
import { createHash } from 'node:crypto'
import { test } from 'node:test'
import { deriveFindHubDeviceId } from '../device-id.js'

function fixture() {
  const saved = new Map<string, string>()
  let randomCalls = 0
  return {
    domain: 'find-hub',
    saved,
    get randomCalls() {
      return randomCalls
    },
    sha256: (input: Uint8Array) => createHash('sha256').update(input).digest(),
    randomBytes(length: number) {
      randomCalls++
      return new Uint8Array(length).fill(0xab)
    },
    preference: {
      get: (domain: string, key: string) => saved.get(`${domain}/${key}`),
      set: (domain: string, key: string, value: string) => saved.set(`${domain}/${key}`, value),
    },
  }
}

test('Find Hub device IDs use a domain-separated MAC hash and UUID version and variant', () => {
  const ports = fixture()
  const derive = (mac: string) => deriveFindHubDeviceId({ ...ports, getMacAddress: () => mac })
  const id = derive('AA:BB:CC:DD:EE:FF')
  const hash = createHash('sha256').update('stackchan:find-hub:device-id:v1:aabbccddeeff').digest('hex')
  assert.equal(
    id,
    `${hash.slice(0, 8)}-${hash.slice(8, 12)}-4${hash.slice(13, 16)}-${((Number.parseInt(hash[16], 16) & 3) | 8).toString(16)}${hash.slice(17, 20)}-${hash.slice(20, 32)}`,
  )
  assert.equal(id, derive('aabbccddeeff'))
  assert.equal(id.includes('aabbccddeeff'), false)
  assert.equal(ports.saved.get('find-hub/device-id-v1'), id)
  assert.equal(deriveFindHubDeviceId({ ...ports, getMacAddress: () => undefined }), id)
  assert.notEqual(id, derive('aa:bb:cc:dd:ee:01'))
})

test('invalid and unavailable MACs reuse the persistent random fallback', () => {
  const ports = fixture()
  ports.saved.set('find-hub/device-id-v1', 'broken UUID')
  for (const mac of [undefined, '', 'aa:bbccddeeff', '00:00:00:00:00:00', 'FF:FF:FF:FF:FF:FF']) {
    assert.equal(deriveFindHubDeviceId({ ...ports, getMacAddress: () => mac }), 'abababab-abab-4bab-abab-abababababab')
  }
  assert.equal(
    deriveFindHubDeviceId({
      ...ports,
      getMacAddress() {
        throw Error()
      },
    }),
    'abababab-abab-4bab-abab-abababababab',
  )
  assert.equal(ports.randomCalls, 1)
})
