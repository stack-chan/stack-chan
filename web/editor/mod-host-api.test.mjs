import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import { test } from 'node:test'
import { MOD_HOST_API_RESOURCE, STACKCHAN_HOST_API_VERSION } from '../../firmware/ports/moddable/host/app/mod-host-api.js'
import { archiveModHostApiVersion, checkModHostApi } from './mod-host-api.mjs'

function atom(name, ...payload) {
  const bytes = Buffer.alloc(8)
  bytes.writeUInt32BE(8 + payload.reduce((size, item) => size + item.length, 0))
  bytes.write(name, 4)
  return Buffer.concat([bytes, ...payload])
}

function resource(value) {
  return [
    atom('PATH', Buffer.concat([Buffer.from(MOD_HOST_API_RESOURCE), Buffer.from([0, 0xff])])),
    atom('DATA', Buffer.from(value)),
  ]
}

const archive = (...resources) => atom('XS_A', atom('VERS', Buffer.from([17, 9, 3, 0])), atom('RSRC', ...resources))

test('new archives use the API generation, independent of the XS bytecode version', () => {
  const old = archive()
  const current = archive(...resource(String(STACKCHAN_HOST_API_VERSION)))
  assert.equal(checkModHostApi(old, 4).compatible, true)
  assert.equal(checkModHostApi(old, 5).compatible, false)
  assert.equal(checkModHostApi(current, 4).compatible, false)
  assert.equal(checkModHostApi(current, STACKCHAN_HOST_API_VERSION).compatible, true)
  assert.equal(checkModHostApi(current, STACKCHAN_HOST_API_VERSION - 1).compatible, false)
  assert.equal(checkModHostApi(current, STACKCHAN_HOST_API_VERSION + 1).compatible, false)
})

test('non-resource lookalikes, truncated atoms, invalid values and duplicate resource markers are not declarations', () => {
  const misleading = atom('XS_A', atom('CODE', Buffer.from(MOD_HOST_API_RESOURCE)), atom('RSRC'))
  assert.deepEqual(archiveModHostApiVersion(misleading), { status: 'legacy' })
  for (const invalid of [
    archive(...resource('05')),
    archive(...resource('5\n')),
    archive(...resource('5'), ...resource('5')),
    archive(...resource('5')).subarray(0, -1),
  ]) {
    assert.deepEqual(archiveModHostApiVersion(invalid), { status: 'invalid' })
    assert.equal(checkModHostApi(invalid, 5).compatible, false)
  }
})

test('bundled SDK marker and host descriptor use the same generation', () => {
  const marker = readFileSync(new URL(`../../firmware/ports/moddable/typings/mod/${MOD_HOST_API_RESOURCE}`, import.meta.url))
  assert.equal(marker.toString(), String(STACKCHAN_HOST_API_VERSION))
})

test('documented Avatar DSL diagnostic manifests include the current SDK marker', () => {
  const markerManifest = new URL('../../firmware/ports/moddable/typings/mod/manifest-host-api.json', import.meta.url)
  const { resources } = JSON.parse(readFileSync(markerManifest))
  assert.ok(resources['*'].some((path) => new URL(path, markerManifest).pathname.endsWith(`/${MOD_HOST_API_RESOURCE}`)))

  for (const path of [
    'avatar-dsl-device/manifest.json',
    'avatar-dsl-native-device/manifest.json',
    'avatar-dsl-comparison/manifest.json',
    'avatar-dsl-comparison/manifest.profile.json',
  ]) {
    const manifest = new URL(`../../firmware/ports/moddable/mods/examples/avatar-dsl/tests/${path}`, import.meta.url)
    const { include } = JSON.parse(readFileSync(manifest))
    assert.ok(
      include.some((entry) => new URL(entry, manifest).href === markerManifest.href),
      `${path} must include the same Host API marker as the supported host`,
    )
  }
})
