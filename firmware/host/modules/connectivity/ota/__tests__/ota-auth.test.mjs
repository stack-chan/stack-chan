import assert from 'node:assert/strict'
import { test } from 'node:test'
import { extractOtaKey, keysMatch } from '../ota-auth.js'

test('keysMatch accepts equal keys and rejects mismatches', () => {
  assert.equal(keysMatch('secret', 'secret'), true)
  assert.equal(keysMatch('secret', 'Secret'), false)
  assert.equal(keysMatch('secret', 'secre'), false)
  assert.equal(keysMatch('', ''), false)
  assert.equal(keysMatch('a', undefined), false)
})

test('extractOtaKey reads the query string and header', () => {
  assert.equal(extractOtaKey({ query: 'key=abc%20123' }), 'abc 123')
  assert.equal(extractOtaKey({ path: '/ota?key=from-path' }), 'from-path')
  assert.equal(
    extractOtaKey({
      headers: { get: (name) => (name === 'x-ota-key' ? 'header-key' : undefined) },
    }),
    'header-key',
  )
  assert.equal(extractOtaKey({ query: 'other=1' }), undefined)
})
