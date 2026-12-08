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
