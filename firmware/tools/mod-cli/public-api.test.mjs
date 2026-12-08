import assert from 'node:assert/strict'
import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from 'node:fs'
import { tmpdir } from 'node:os'
import path from 'node:path'
import { test } from 'node:test'
import { checkProject } from './public-api.mjs'

test('validates manifest sources and their relative imports outside the project', (t) => {
  const root = mkdtempSync(path.join(tmpdir(), 'stackchan-mod-sources-'))
  t.after(() => rmSync(root, { recursive: true, force: true }))
  mkdirSync(path.join(root, 'app'))
  mkdirSync(path.join(root, 'shared'))
  const manifest = path.join(root, 'app/manifest.json')
  const mod = path.join(root, 'shared/mod.ts')
  const helper = path.join(root, 'shared/helper.ts')
  writeFileSync(manifest, JSON.stringify({ modules: { mod: ['../shared/mod'] } }))
  writeFileSync(path.join(root, 'app/unused.test.ts'), "import 'stackchan/voice'")
  writeFileSync(mod, "import 'http-server-service'")
  assert.throws(() => checkProject(manifest), /mod\.ts:1:.*http-server-service/)

  writeFileSync(mod, "export * from './helper.js'")
  writeFileSync(helper, "import 'stackchan/voice'")
  assert.throws(() => checkProject(manifest), /helper\.ts:1:.*stackchan\/voice/)

  writeFileSync(helper, "import type { LiveOptions } from 'stackchan/voice'")
  assert.doesNotThrow(() => checkProject(manifest))
})

test('validates modules and includes declared by a platform', (t) => {
  const root = mkdtempSync(path.join(tmpdir(), 'stackchan-mod-platform-'))
  t.after(() => rmSync(root, { recursive: true, force: true }))
  const manifest = path.join(root, 'manifest.json')
  const platformSource = path.join(root, 'platform.ts')
  const includedSource = path.join(root, 'included.ts')
  const target = 'esp32/m5stack_cores3'
  writeFileSync(
    manifest,
    JSON.stringify({
      platforms: {
        [target]: { include: './platform.json', modules: { platform: './platform' } },
      },
    }),
  )
  writeFileSync(path.join(root, 'platform.json'), JSON.stringify({ modules: { included: './included' } }))
  writeFileSync(platformSource, "import 'http-server-service'")
  writeFileSync(includedSource, 'export {}')
  assert.throws(() => checkProject(manifest), /platform\.ts:1:.*http-server-service/)
  assert.throws(() => checkProject(manifest, target), /platform\.ts:1:.*http-server-service/)

  writeFileSync(platformSource, 'export {}')
  writeFileSync(includedSource, "import 'stackchan/voice'")
  assert.throws(() => checkProject(manifest), /included\.ts:1:.*stackchan\/voice/)
  assert.throws(() => checkProject(manifest, target), /included\.ts:1:.*stackchan\/voice/)
})

test('skips exclusion entries and filters excluded paths and patterns from module expansions', (t) => {
  const root = mkdtempSync(path.join(tmpdir(), 'stackchan-mod-exclusions-'))
  t.after(() => rmSync(root, { recursive: true, force: true }))
  const manifest = path.join(root, 'manifest.json')
  mkdirSync(path.join(root, 'src'))
  writeFileSync(
    manifest,
    JSON.stringify({
      modules: { '~': ['./standalone', './src/one.ts', { source: './src/skip-*' }], '*': './src/*' },
    }),
  )
  for (const file of ['standalone.ts', 'src/one.ts', 'src/skip-two.ts']) {
    writeFileSync(path.join(root, file), "import 'stackchan/voice'")
  }
  const included = path.join(root, 'src/included.ts')
  writeFileSync(included, 'export {}')
  assert.doesNotThrow(() => checkProject(manifest))
  writeFileSync(included, "import 'stackchan/voice'")
  assert.throws(() => checkProject(manifest), /included\.ts:1:.*stackchan\/voice/)
})

test('applies the selected platform exclusions to modules inherited from included manifests', (t) => {
  const root = mkdtempSync(path.join(tmpdir(), 'stackchan-mod-target-exclusions-'))
  t.after(() => rmSync(root, { recursive: true, force: true }))
  const manifest = path.join(root, 'manifest.json')
  writeFileSync(
    manifest,
    JSON.stringify({
      include: './shared.json',
      platforms: { 'esp32/*': { modules: { '~': './internal' } } },
    }),
  )
  writeFileSync(path.join(root, 'shared.json'), JSON.stringify({ modules: { '*': './*' } }))
  writeFileSync(path.join(root, 'internal.ts'), "import 'stackchan/voice'")
  assert.doesNotThrow(() => checkProject(manifest, 'esp32/m5stack_cores3'))
  assert.throws(() => checkProject(manifest, 'lin/m5stack'), /internal\.ts:1:.*stackchan\/voice/)
})

test('expands build variables in includes, modules, and platform exclusions', (t) => {
  const root = mkdtempSync(path.join(tmpdir(), 'stackchan-mod-build-variables-'))
  t.after(() => rmSync(root, { recursive: true, force: true }))
  const manifest = path.join(root, 'manifest.json')
  mkdirSync(path.join(root, 'shared/src'), { recursive: true })
  writeFileSync(
    manifest,
    JSON.stringify({
      build: { SHARED: './shared', CONFIG: '$(SHARED)/config.json' },
      include: ['$(CONFIG)', '$(MORE)'],
      modules: { mod: { source: '$(SRC)/mod' }, missing: '$(UNKNOWN)/mod' },
      platforms: {
        'esp32/*': { build: { CONFIG: '$(SHARED)/platform.json' }, modules: { '~': '$(SRC)/skip' } },
      },
    }),
  )
  writeFileSync(path.join(root, 'shared/config.json'), JSON.stringify({ build: { SRC: './src' } }))
  writeFileSync(
    path.join(root, 'shared/platform.json'),
    JSON.stringify({ build: { SRC: './src', MORE: './more.json' } }),
  )
  writeFileSync(path.join(root, 'shared/more.json'), JSON.stringify({ modules: { extra: '$(SRC)/skip', included: '$(SRC)/included' } }))
  const mod = path.join(root, 'shared/src/mod.ts')
  writeFileSync(mod, "import 'http-server-service'")
  writeFileSync(path.join(root, 'shared/src/skip.ts'), "import 'stackchan/voice'")
  assert.throws(() => checkProject(manifest), /mod\.ts:1:.*http-server-service/)
  assert.throws(() => checkProject(manifest, 'esp32/m5stack_cores3'), /mod\.ts:1:.*http-server-service/)
  writeFileSync(mod, 'export {}')
  const included = path.join(root, 'shared/src/included.ts')
  writeFileSync(included, "import 'stackchan/voice'")
  assert.throws(() => checkProject(manifest, 'esp32/m5stack_cores3'), /included\.ts:1:.*stackchan\/voice/)
  writeFileSync(included, 'export {}')
  assert.doesNotThrow(() => checkProject(manifest, 'esp32/m5stack_cores3'))
})

test('resolves the archive name from build and platform overrides', (t) => {
  const root = mkdtempSync(path.join(tmpdir(), 'stackchan-mod-name-'))
  t.after(() => rmSync(root, { recursive: true, force: true }))
  const manifest = path.join(root, 'manifest.json')
  writeFileSync(manifest, '{}')
  assert.equal(checkProject(manifest, 'esp32/m5stack_cores3').archiveName, path.basename(root))

  writeFileSync(
    manifest,
    JSON.stringify({
      build: { NAME: '$(MOD_TITLE)' },
      platforms: { 'esp32/*': { build: { NAME: '$(MOD_TITLE)-esp32' } } },
    }),
  )
  const env = { MOD_TITLE: 'custom' }
  assert.equal(checkProject(manifest, 'lin/m5stack', env).archiveName, 'custom')
  assert.equal(checkProject(manifest, 'esp32/m5stack_cores3', env).archiveName, 'custom-esp32')
})

test('expands compiler platform variables in the archive name', (t) => {
  const root = mkdtempSync(path.join(tmpdir(), 'stackchan-mod-platform-name-'))
  t.after(() => rmSync(root, { recursive: true, force: true }))
  const manifest = path.join(root, 'manifest.json')
  writeFileSync(
    manifest,
    JSON.stringify({
      build: { NAME: 'demo-$(PLATFORM)' },
      platforms: { 'esp32/*': { build: { NAME: 'demo-$(PLATFORM)-$(SUBPLATFORM)' } } },
    }),
  )

  assert.equal(checkProject(manifest, 'esp32', {}).archiveName, 'demo-esp32')
  assert.equal(checkProject(manifest, 'esp32/m5stack_cores3', {}).archiveName, 'demo-esp32-m5stack_cores3')
})

test('uses conditional build defaults only for undefined variables', (t) => {
  const root = mkdtempSync(path.join(tmpdir(), 'stackchan-mod-build-defaults-'))
  t.after(() => rmSync(root, { recursive: true, force: true }))
  const manifest = path.join(root, 'manifest.json')
  mkdirSync(path.join(root, 'src'))
  writeFileSync(path.join(root, 'src/mod.ts'), "import 'stackchan/voice'")
  writeFileSync(manifest, JSON.stringify({ build: { 'SRC ?=': './src' }, modules: { mod: '$(SRC)/mod' } }))
  assert.throws(() => checkProject(manifest, 'esp32', {}), /mod\.ts:1:.*stackchan\/voice/)
  assert.doesNotThrow(() => checkProject(manifest, 'esp32', { SRC: './alternate' }))
  writeFileSync(manifest, JSON.stringify({ build: { 'LABEL?=': 'custom', NAME: '$(LABEL?=)' } }))
  assert.equal(checkProject(manifest, 'esp32', {}).archiveName, 'custom')
})
