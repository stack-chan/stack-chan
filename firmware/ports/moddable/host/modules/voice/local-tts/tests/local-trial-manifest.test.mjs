import assert from 'node:assert/strict'
import { existsSync, readFileSync } from 'node:fs'
import path from 'node:path'
import { test } from 'node:test'
import { fileURLToPath } from 'node:url'

const root = fileURLToPath(new URL('../../../../../', import.meta.url))
const voice = path.join(root, 'host/modules/voice')
const local = path.join(voice, 'local-tts')
const readJson = (file) => JSON.parse(readFileSync(file, 'utf8'))

test('local trial manifest registers runtime voice imports', () => {
  const base = readJson(path.join(voice, 'manifest.json')).modules
  const trial = readJson(path.join(local, 'manifest.json')).modules
  const source = readFileSync(path.join(local, 'local-model-tts.ts'), 'utf8')
  const imports = [...source.matchAll(/from ['"](stackchan\/voice\/[^'"]+)['"]/g)].map((match) => match[1])
  assert.ok(imports.length > 0)
  for (const name of imports) {
    const mapping = trial[name] ?? base[name]
    assert.equal(typeof mapping, 'string', `missing runtime alias ${name}`)
    const target = path.join(name in trial ? local : voice, mapping)
    assert.ok(
      ['.ts', '.js'].some((ext) => existsSync(target + ext)),
      `missing runtime module ${name}`,
    )
  }
})

test('local trial playback imports are resolvable by their deployed XS module names', () => {
  const voiceManifest = readJson(path.join(voice, 'manifest.json'))
  const trial = readJson(path.join(local, 'manifest.json')).modules
  const aliases = { ...voiceManifest.modules, ...voiceManifest.platforms['esp32/m5stackchan_cores3'].modules, ...trial }
  const moduleName = 'speech-playback-local-model'
  const source = readFileSync(path.join(local, trial[moduleName] + '.ts'), 'utf8')
  const imports = [...source.matchAll(/^import (?!type ).* from ['"]([^'"]+)['"]/gm)].map((match) => match[1])
  assert.ok(imports.length > 0)
  for (const specifier of imports) {
    // XS resolves relative imports against the registered module name, not the source-file path.
    const name = specifier.startsWith('.') ? path.posix.join(path.posix.dirname(moduleName), specifier) : specifier
    assert.ok(name in aliases, `missing runtime alias ${name} imported by ${moduleName}`)
  }
})

test('local trial build selects the repository board manifest, not an SDK board', () => {
  const script = readJson(path.join(root, 'package.json')).scripts['build:local-tts-trial']
  const target = script.match(/(?:^|\s)-p\s+esp32:(\S+)/)?.[1]
  assert.ok(target, 'expected custom ESP32 platform path')
  assert.equal(readJson(path.resolve(root, target, 'manifest.json')).build.SUBPLATFORM, 'm5stackchan_cores3')
  assert.match(script, /(?:^|\s)-t\s+build(?:\s|$)/)
})

test('model-capable CoreS3 host defaults ordinary speech to Kome min without changing the normal board fallback', () => {
  const capable = readJson(path.join(root, 'host/app/manifest_local_tts_trial.json'))
  const board = readJson(path.join(root, 'host/platforms/m5stackchan_cores3/manifest.json'))
  assert.ok(capable.include.includes('../modules/voice/local-tts/manifest.json'))
  assert.equal(board.config.tts.type, 'stackchan-voice')
  assert.deepEqual(capable.config.tts, { ...board.config.tts, type: 'kome-min' })
})
