import assert from 'node:assert/strict'
import { cpSync, mkdtempSync, readFileSync, readdirSync, rmSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { basename, join, relative, sep } from 'node:path'
import test, { after } from 'node:test'
import { fileURLToPath, pathToFileURL } from 'node:url'
import * as Blockly from 'blockly'
import { javascriptGenerator, Order } from 'blockly/javascript'

import { generateModSource, registerStackchanBlocks } from '../editor/blocks.mjs'
import { isXsArchive, xsArchiveVersion } from '../editor/mod-builder.mjs'
import { checkModHostApi } from '../editor/mod-host-api.mjs'
import {
  CAPABILITY_HOST_API_VERSIONS,
  DEVICE_PROFILES,
  inspectDeploymentCompatibility,
  profileFor,
} from '../editor/capabilities.mjs'
import { STACKCHAN_HOST_API_VERSION } from '../../firmware/scripts/lib/moddable-version.mjs'
import { isXsVersionCompatible } from '../editor/xs-compatibility.mjs'
import { parseVisualProject } from '../editor/project-format.mjs'
import { analyzeWorkspace } from '../editor/project-validator.mjs'
import { sampleById } from '../editor/samples.mjs'
import { loadModCatalog, parseModDefinition, validatePackagePath } from './mod-definition.mjs'

import { gallerySourceFiles, stageGallerySamples } from '../scripts/gallery-samples.mjs'

const schema = JSON.parse(readFileSync(new URL('../../docs/specs/stackchan-mod.schema.json', import.meta.url), 'utf8'))

const fixture = mkdtempSync(join(tmpdir(), 'stackchan-gallery-'))
after(() => rmSync(fixture, { recursive: true, force: true }))
const samples = join(fixture, 'mod-gallery/samples')
stageGallerySamples(samples)
cpSync(new URL('./catalog.json', import.meta.url), join(fixture, 'mod-gallery/catalog.json'))
cpSync(new URL('../simulator/samples/', import.meta.url), join(fixture, 'simulator/samples'), { recursive: true })
const catalogUrl = pathToFileURL(join(fixture, 'mod-gallery/catalog.json'))

async function fileFetch(url) {
  try {
    const text = readFileSync(url, 'utf8')
    return { ok: true, status: 200, json: async () => JSON.parse(text) }
  } catch {
    return { ok: false, status: 404 }
  }
}

test('共通MOD定義からテキストとブロックのGalleryを構成する', async () => {
  const definitions = await loadModCatalog(catalogUrl, fileFetch)
  assert.equal(definitions.length, 18)
  assert.equal(definitions.filter((definition) => definition.type === 'text').length, 9)
  assert.equal(definitions.filter((definition) => definition.type === 'block').length, 9)
  assert.deepEqual(
    definitions.filter((definition) => definition.entrypoints.includes('miniapp')).map((definition) => definition.id),
    ['sample.stackchan-minigames']
  )
  assert.equal(new Set(definitions.map((definition) => definition.id)).size, definitions.length)

  for (const definition of definitions) {
    assert.equal(definition.sourceUrl.protocol, 'file:')
    assert.doesNotThrow(() => readFileSync(definition.sourceUrl))
    assert.doesNotThrow(() => readFileSync(definition.sourceViewUrl))
  }
})

test('Blockly Gallery samples validate and generate MODs for their declared targets', async () => {
  registerStackchanBlocks(Blockly, javascriptGenerator, Order)
  const definitions = await loadModCatalog(catalogUrl, fileFetch)
  for (const definition of definitions.filter((item) => item.type === 'block')) {
    const rawDefinition = JSON.parse(readFileSync(definition.definitionUrl, 'utf8'))
    for (const field of schema.required) {
      assert.ok(Object.hasOwn(rawDefinition, field), `${definition.id}: missing required field ${field}`)
    }
    assert.equal(rawDefinition.$schema, schema.$id, definition.id)

    const project = parseVisualProject(readFileSync(definition.sourceUrl, 'utf8'))
    assert.ok(definition.targets.includes(project.target), `${definition.id}: undeclared project target`)
    for (const target of definition.targets) {
      const label = `${definition.id} on ${target}`
      assert.ok(Object.hasOwn(DEVICE_PROFILES, target), `${label}: unknown target`)
      const analysis = analyzeWorkspace(project.workspace, { target })
      assert.equal(analysis.canBuild, true, `${label}: ${JSON.stringify(analysis.diagnostics)}`)
      assert.deepEqual(analysis.diagnostics, [], label)
      assert.deepEqual(analysis.requirements, [...definition.capabilities].sort(), label)
    }

    const workspace = new Blockly.Workspace()
    try {
      Blockly.serialization.workspaces.load(project.workspace, workspace)
      const source = generateModSource(javascriptGenerator, workspace)
      assert.match(source, /^import \{ defineMod \} from 'mod-kit'$/m, definition.id)
      assert.match(source, /^export default defineMod\(/m, definition.id)
      const executable = source.replace(/^import .*$/gm, '').replace('export default ', 'return ')
      const mod = new Function('defineMod', executable)((spec) => spec)
      assert.equal(typeof mod.setup, 'function', definition.id)
    } finally {
      workspace.dispose()
    }
  }
})

test('Gallery capability samples match the editor presets', async () => {
  const definitions = await loadModCatalog(catalogUrl, fileFetch)
  for (const id of ['scene', 'web-radio', 'local-peer', 'camera', 'conversation']) {
    const definition = definitions.find((item) => item.id === `tech.stackchan.samples.block-${id}`)
    assert.equal(definition?.type, 'block', id)
    const project = parseVisualProject(readFileSync(definition.sourceUrl, 'utf8'))
    const preset = sampleById(id)
    assert.equal(preset.id, id)
    assert.deepEqual(project.workspace, JSON.parse(JSON.stringify(preset.workspace)), id)
  }
})

test('テキストMODの成果物は既存の実行互換性を維持する', async () => {
  const definitions = await loadModCatalog(catalogUrl, fileFetch)
  const installable = definitions.flatMap((definition) => definition.artifacts)
  assert.ok(installable.length > 0, 'Gallery should retain an installable sample')
  for (const { url } of installable) {
    const archive = readFileSync(url)
    assert.equal(checkModHostApi(archive, STACKCHAN_HOST_API_VERSION).compatible, true, `${url.pathname}: host API mismatch`)
    assert.equal(isXsArchive(archive), true, `${url.pathname}: artifact should be an XS archive`)
    assert.equal(
      isXsVersionCompatible(xsArchiveVersion(archive), profileFor('m5stackchan-cores3').xsArchiveVersionRange),
      true,
      `${url.pathname}: artifact should be accepted by the host XS`
    )
    assert.equal(
      archive.includes(Buffer.from('/tmp/')),
      false,
      `${url.pathname}: artifact should not expose build paths`
    )
    assert.equal(
      archive.includes(Buffer.from('/home/')),
      false,
      `${url.pathname}: artifact should not expose build paths`
    )
  }
})

const listFiles = (root) =>
  readdirSync(root, { recursive: true, withFileTypes: true })
    .filter((entry) => entry.isFile())
    .map((entry) => relative(root, join(entry.parentPath, entry.name)).split(sep).join('/'))
    .sort()

test('gallery sources are staged deterministically from firmware', () => {
  const second = join(fixture, 'second-build')
  stageGallerySamples(second)

  const stagedFiles = listFiles(samples)
  assert.deepEqual(listFiles(second), stagedFiles)
  for (const path of stagedFiles) {
    assert.deepEqual(readFileSync(join(samples, path)), readFileSync(join(second, path)), path)
  }

  const checkedInFiles = listFiles(fileURLToPath(new URL('./samples', import.meta.url)))
  assert.deepEqual(
    checkedInFiles.filter((path) => path.includes('/mod/') || path.includes('/miniapp/')),
    []
  )
  for (const [path, source] of gallerySourceFiles()) {
    assert.deepEqual(readFileSync(join(samples, path)), readFileSync(source), path)
    assert.ok(!checkedInFiles.includes(path), path)
  }

  const playgroundUrl = new URL('samples/ui-playground/stackchan-mod.json', catalogUrl)
  const playground = parseModDefinition(JSON.parse(readFileSync(playgroundUrl, 'utf8')))
  assert.doesNotThrow(() => readFileSync(new URL(playground.source.path, playgroundUrl)))
  assert.doesNotThrow(() => readFileSync(new URL(playground.source.entrypoint, playgroundUrl)))
})

test('the catalog publishes all eight official MODs from their firmware examples', async () => {
  const definitions = await loadModCatalog(catalogUrl, fileFetch)
  const firmwareExamples = fileURLToPath(new URL('../../firmware/mods/examples/', import.meta.url))
  const official = [
    ['codex-voice', 'dock_bridge', 'mod', 'mod.js'],
    ['mcp', 'mcp', 'mod', 'mod.js'],
    ['mediapipe-ble', 'mediapipe_ble', 'mod', 'mod.js'],
    ['media-player', 'media_player', 'mod/media_player', 'mod.js'],
    ['stackchan-minigames', 'stackchan_minigames', 'miniapp', 'miniapp.ts'],
    ['ai-conversation', 'ai_conversation', 'mod', 'mod.js'],
    ['pose-sync', 'pose_sync', 'mod', 'mod.js'],
    ['image-avatar-lite', 'image_avatar_lite', 'mod', 'mod.js'],
  ]

  for (const [sample, example, runtimeDirectory, entrypoint] of official) {
    const definitionUrl = new URL(`samples/${sample}/stackchan-mod.json`, catalogUrl)
    const definition = definitions.find((item) => item.definitionUrl.href === definitionUrl.href)
    assert.ok(definition, sample)
    const raw = JSON.parse(readFileSync(definitionUrl, 'utf8'))
    for (const field of schema.required) {
      assert.ok(Object.hasOwn(raw, field), `${sample}: missing required field ${field}`)
    }
    assert.equal(raw.$schema, schema.$id, sample)
    assert.equal(definition.type, 'text', sample)
    assert.equal(definition.source.path, `${runtimeDirectory}/manifest.json`, sample)
    assert.equal(definition.source.entrypoint, `${runtimeDirectory}/${entrypoint}`, sample)
    for (const url of [definition.sourceUrl, definition.sourceViewUrl]) {
      assert.deepEqual(readFileSync(url), readFileSync(join(firmwareExamples, example, basename(url.pathname))), url.href)
    }
  }
})

test('new source-only MODs publish their runtime modules and assets without test files or archives', () => {
  const firmwareExamples = fileURLToPath(new URL('../../firmware/mods/examples/', import.meta.url))
  for (const sample of ['ai-conversation', 'pose-sync', 'image-avatar-lite']) {
    const exampleRoot = join(firmwareExamples, sample.replaceAll('-', '_'))
    const manifest = JSON.parse(readFileSync(join(exampleRoot, 'manifest.json'), 'utf8'))
    const modules = Object.values(manifest.modules).flat().map((path) => `${path.slice(2)}.js`)
    const expectedFiles = ['manifest.json', ...new Set(modules)]
    if (sample === 'image-avatar-lite') {
      expectedFiles.push(...listFiles(join(exampleRoot, 'assets')).map((name) => `assets/${name}`))
      const license = 'LICENSE-M5Core2ImageAvatarLite_AI.txt'
      assert.deepEqual(readFileSync(join(samples, sample, license)), readFileSync(join(exampleRoot, license)))
    }

    const sampleRoot = join(samples, sample)
    const runtimeRoot = join(sampleRoot, 'mod')
    assert.deepEqual(listFiles(runtimeRoot), expectedFiles.sort(), sample)
    for (const path of expectedFiles) {
      assert.deepEqual(readFileSync(join(runtimeRoot, path)), readFileSync(join(exampleRoot, path)), `${sample}/${path}`)
    }
    const definition = parseModDefinition(JSON.parse(readFileSync(join(sampleRoot, 'stackchan-mod.json'), 'utf8')))
    assert.deepEqual(definition.artifacts, [], sample)
    assert.ok(listFiles(sampleRoot).every((path) => !path.endsWith('.xsa')), sample)
  }
})

test('published media sessions require the declared host API before Gallery installation', async () => {
  const definition = (await loadModCatalog(catalogUrl, fileFetch)).find(
    (item) => item.id === 'tech.stackchan.samples.media-player'
  )
  assert.ok(definition.capabilities.includes('audio.media'))
  const minimum = CAPABILITY_HOST_API_VERSIONS['audio.media']
  assert.ok(STACKCHAN_HOST_API_VERSION >= minimum)
  const archive = readFileSync(new URL('./samples/media-player/media-player.xsa', import.meta.url))
  for (let hostApiVersion = 0; hostApiVersion <= STACKCHAN_HOST_API_VERSION; hostApiVersion++) {
    const result = inspectDeploymentCompatibility('m5stackchan-cores3', {
      chip: 'ESP32-S3',
      firmwareVersion: `10.1.0+stackchan.${hostApiVersion}`,
      hostApiVersion,
      xsVersion: xsArchiveVersion(archive),
      requirements: definition.capabilities,
      entrypoints: definition.entrypoints,
      requireFirmware: true,
      requireArchive: true,
    })
    assert.equal(result.compatible, hostApiVersion >= minimum, `host API ${hostApiVersion}`)
    if (hostApiVersion < minimum)
      assert.deepEqual(result.diagnostics.map((item) => item.code), ['VP_HOST_CAPABILITY_UNAVAILABLE'])
  }
})

test('MOD定義は形式別の正本と安全なパッケージパスを要求する', () => {
  const base = {
    format: 'tech.stackchan.mod',
    schemaVersion: 1,
    id: 'tech.stackchan.test.sample',
    version: '1.0.0',
    name: 'test',
    description: 'test MOD',
    targets: ['simulator'],
  }
  assert.throws(() => parseModDefinition({ ...base, type: 'block', source: { path: 'manifest.json' } }), /block MOD/)
  assert.throws(
    () => parseModDefinition({ ...base, type: 'text', source: { path: 'sample.stackchan-blocks.json' } }),
    /text MOD/
  )
  assert.deepEqual(parseModDefinition({ ...base, type: 'text', source: { path: 'manifest.json' } }).entrypoints, [
    'mod',
  ])
  assert.deepEqual(
    parseModDefinition({
      ...base,
      type: 'text',
      source: { path: 'manifest.json' },
      entrypoints: ['mod', 'miniapp'],
    }).entrypoints,
    ['mod', 'miniapp']
  )
  for (const entrypoints of [null, [], ['miniapp', 'miniapp'], ['unknown']]) {
    assert.throws(
      () => parseModDefinition({ ...base, type: 'text', source: { path: 'manifest.json' }, entrypoints }),
      /entrypoints/
    )
  }
  assert.throws(
    () =>
      parseModDefinition({
        ...base,
        type: 'block',
        source: { path: 'sample.stackchan-blocks.json', entrypoint: 'mod.js' },
      }),
    /source.entrypoint/
  )
  assert.throws(
    () =>
      parseModDefinition({
        ...base,
        type: 'text',
        source: { path: 'manifest.json', entrypoint: 'README.md' },
      }),
    /JavaScriptまたはTypeScript/
  )
  assert.deepEqual(
    parseModDefinition({
      ...base,
      type: 'text',
      source: { path: 'manifest.json' },
      setup: { url: 'https://example.test/setup' },
    }).setup,
    { url: 'https://example.test/setup' }
  )
  for (const url of ['/setup', 'http://example.test/setup', 'javascript:alert(1)']) {
    assert.throws(
      () =>
        parseModDefinition({
          ...base,
          type: 'text',
          source: { path: 'manifest.json' },
          setup: { url },
        }),
      /setup\.url/
    )
  }
  for (const path of [
    '/manifest.json',
    './mod.js',
    '../manifest.json',
    'mod//mod.js',
    'mod/../manifest.json',
    'mod\\manifest.json',
  ]) {
    assert.throws(() => validatePackagePath(path), /安全な相対パス/)
  }
})

test('テキストMODはビルド用manifestとは別に閲覧用entrypointを公開できる', async () => {
  const definitions = await loadModCatalog(catalogUrl, fileFetch)
  const starter = definitions.find((definition) => definition.id === 'tech.stackchan.samples.starter')

  assert.equal(starter.sourceUrl.pathname.endsWith('/sample-mod/manifest.json'), true)
  assert.equal(starter.sourceViewUrl.pathname.endsWith('/sample-mod/mod.js'), true)
})

test('entrypointを省略したMODはビルド用ソースを閲覧用にも使う', async () => {
  const definitions = await loadModCatalog(catalogUrl, fileFetch)
  const blockMod = definitions.find((definition) => definition.type === 'block')

  assert.equal(blockMod.source.entrypoint, undefined)
  assert.equal(blockMod.sourceViewUrl.href, blockMod.sourceUrl.href)
})

test('セットアップ手順を持つMODは絶対HTTPS URLを公開する', async () => {
  const definitions = await loadModCatalog(catalogUrl, fileFetch)
  const codexVoice = definitions.find((definition) => definition.id === 'tech.stackchan.samples.codex-voice')

  assert.equal(
    codexVoice.setupUrl?.href,
    'https://github.com/meganetaaan/stack-chan-dock/tree/develop/apps/codex-voice'
  )
})

test('JSON Schemaと実装が同じ形式識別子と必須フィールドを持つ', () => {
  assert.equal(schema.properties.format.const, 'tech.stackchan.mod')
  assert.equal(schema.properties.schemaVersion.const, 1)
  assert.equal(schema.$id, 'https://stack-chan.github.io/stack-chan/web/schemas/stackchan-mod.schema.json')
  for (const field of [
    'format',
    'schemaVersion',
    'id',
    'version',
    'type',
    'name',
    'description',
    'source',
    'targets',
  ]) {
    assert.ok(schema.required.includes(field), `${field} must be required`)
  }
  const relativePath = new RegExp(schema.$defs.relativePath.pattern)
  for (const validPath of ['mod.js', 'mod/mod.js']) {
    assert.equal(relativePath.test(validPath), true, `${validPath} must be accepted by the schema`)
  }
  for (const invalidPath of ['./mod.js', 'mod//mod.js']) {
    assert.equal(relativePath.test(invalidPath), false, `${invalidPath} must be rejected by the schema`)
    assert.throws(() => validatePackagePath(invalidPath), /安全な相対パス/)
  }
  assert.equal(new RegExp(schema.properties.setup.properties.url.pattern).test('https://example.test/setup'), true)
  assert.equal(new RegExp(schema.properties.setup.properties.url.pattern).test('http://example.test/setup'), false)
})
