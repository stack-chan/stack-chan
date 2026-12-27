import assert from 'node:assert/strict'
import { cpSync, mkdtempSync, readFileSync, rmSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import test from 'node:test'
import { pathToFileURL } from 'node:url'
import { MOD_HOST_API_RESOURCE } from '../firmware/ports/moddable/host/app/mod-host-api.js'
import { parseModDefinition } from './mod-gallery/mod-definition.mjs'
import { galleryArchivePlans, stageGalleryArchive, validateGalleryArchive } from './scripts/gallery-archives.mjs'
import { stageGallerySamples } from './scripts/gallery-samples.mjs'

const archive = readFileSync(new URL('./simulator/samples/stackchan-sample-mod.xsa', import.meta.url))

test('Gallery staging publishes archives for the seven flashable official MODs', (t) => {
  const dist = mkdtempSync(join(tmpdir(), 'stackchan-gallery-archives-'))
  t.after(() => rmSync(dist, { recursive: true, force: true }))
  stageGallerySamples(join(dist, 'mod-gallery/samples'))
  cpSync(new URL('./mod-gallery/catalog.json', import.meta.url), join(dist, 'mod-gallery/catalog.json'))

  const plans = galleryArchivePlans(dist)
  assert.deepEqual(plans.map(({ slug }) => slug).sort(), [
    'ai-conversation',
    'codex-voice',
    'mcp',
    'media-player',
    'mediapipe-ble',
    'pose-sync',
    'stackchan-minigames',
  ])

  for (const plan of plans) {
    const sourceUrl = new URL(`./mod-gallery/samples/${plan.slug}/stackchan-mod.json`, import.meta.url)
    const source = JSON.parse(readFileSync(sourceUrl))
    assert.deepEqual(plan.definition, source)
    assert.deepEqual(parseModDefinition(source).artifacts, [])

    validateGalleryArchive(plan, archive)
    stageGalleryArchive(plan, archive)
    const firstStage = readFileSync(plan.definitionPath, 'utf8')
    stageGalleryArchive(plan, archive)
    assert.equal(readFileSync(plan.definitionPath, 'utf8'), firstStage)

    assert.deepEqual(JSON.parse(readFileSync(sourceUrl)), source)
    const { artifacts, ...published } = JSON.parse(firstStage)
    assert.deepEqual(published, source)
    assert.deepEqual(artifacts, [{ format: 'xsa', path: `${plan.slug}.xsa`, target: 'm5stackchan-cores3' }])
    assert.deepEqual(readFileSync(new URL(artifacts[0].path, pathToFileURL(plan.definitionPath))), archive)
  }

  const imageAvatar = JSON.parse(readFileSync(join(dist, 'mod-gallery/samples/image-avatar-lite/stackchan-mod.json')))
  assert.equal(parseModDefinition(imageAvatar).type, 'text')
  assert.deepEqual(parseModDefinition(imageAvatar).artifacts, [])
})

const plan = { slug: 'stackchan-minigames', targets: ['m5stackchan-cores3'] }

test('Gallery archive validation requires compatible XS and Host API versions', () => {
  assert.throws(() => validateGalleryArchive(plan, Buffer.alloc(0)), /invalid XS archive/)
  const incompatibleXs = Buffer.from(archive)
  incompatibleXs[16] = 255
  assert.throws(() => validateGalleryArchive(plan, incompatibleXs), /incompatible XS version/)
  const missingHostApi = Buffer.from(archive)
  const markerName = missingHostApi.indexOf(MOD_HOST_API_RESOURCE)
  assert.notEqual(markerName, -1)
  missingHostApi[markerName] = 0
  assert.throws(() => validateGalleryArchive(plan, missingHostApi), /archive must use Host API/)
})

test('Gallery archive validation accepts 262144 bytes and rejects 262145 bytes', () => {
  const atLimit = Buffer.alloc(262_144)
  archive.copy(atLimit)
  atLimit.writeUInt32BE(atLimit.length, 0)
  atLimit.writeUInt32BE(atLimit.length - archive.length, archive.length)
  atLimit.write('DATA', archive.length + 4, 'ascii')
  validateGalleryArchive(plan, atLimit)

  const oversized = Buffer.concat([atLimit, Buffer.alloc(1)])
  oversized.writeUInt32BE(oversized.length, 0)
  oversized.writeUInt32BE(oversized.length - archive.length, archive.length)
  assert.throws(() => validateGalleryArchive(plan, oversized), /exceeds the 262144-byte xs partition/)
})
