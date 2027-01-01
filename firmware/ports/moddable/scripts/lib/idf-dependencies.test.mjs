import assert from 'node:assert/strict'
import { execFileSync } from 'node:child_process'
import { existsSync, mkdtempSync, readFileSync, realpathSync, rmSync } from 'node:fs'
import { tmpdir } from 'node:os'
import path from 'node:path'
import { test } from 'node:test'
import { prepareGitDependency } from './git-dependency.mjs'
import { prepareCoreS3IdfDependencies } from './idf-dependencies.mjs'

test('prepares both managed components without duplicating them', () => {
  const outputDirectory = mkdtempSync(path.join(tmpdir(), 'stackchan-idf-dependencies-'))
  const audioManifest = JSON.parse(readFileSync(new URL('../../host/modules/audio/manifest.json', import.meta.url)))
  const audioCodec = audioManifest.platforms['esp32/m5stackchan_cores3'].dependency.find(
    ({ name }) => name === 'esp_audio_codec',
  )

  try {
    const manifestPath = prepareCoreS3IdfDependencies({
      outputDirectory,
      platformName: 'm5stackchan_cores3',
      applicationName: 'stack-chan-host',
      mode: 'debug',
    })
    const first = readFileSync(manifestPath, 'utf8')
    prepareCoreS3IdfDependencies({
      outputDirectory,
      platformName: 'm5stackchan_cores3',
      applicationName: 'stack-chan-host',
      mode: 'debug',
    })
    const second = readFileSync(manifestPath, 'utf8')

    assert.equal(second, first)
    assert.equal(count(second, 'espressif/esp_audio_codec:'), 1)
    assert.ok(second.includes(`espressif/esp_audio_codec: ${audioCodec.version}`))
    assert.equal(count(second, 'espressif/esp32-camera:'), 1)
  } finally {
    rmSync(outputDirectory, { recursive: true, force: true })
  }
})

test('prepares the built-in CoreS3 camera dependency', () => {
  const outputDirectory = mkdtempSync(path.join(tmpdir(), 'stackchan-idf-dependencies-'))

  try {
    const manifestPath = prepareCoreS3IdfDependencies({
      outputDirectory,
      platformName: 'm5stack_cores3',
      applicationName: 'stack-chan-host',
      mode: 'release',
    })
    const manifest = readFileSync(manifestPath, 'utf8')

    assert.equal(count(manifest, 'espressif/esp32-camera:'), 1)
    assert.equal(count(manifest, 'espressif/esp_audio_codec:'), 0)
  } finally {
    rmSync(outputDirectory, { recursive: true, force: true })
  }
})

test('uses the generated directory for each ESP32 build mode', () => {
  const outputDirectory = mkdtempSync(path.join(tmpdir(), 'stackchan-idf-dependencies-'))

  try {
    for (const mode of ['debug', 'instrument', 'release']) {
      const manifestPath = prepareCoreS3IdfDependencies({
        outputDirectory,
        platformName: 'm5stackchan_cores3',
        applicationName: 'stack-chan-host',
        mode,
      })
      assert.equal(
        manifestPath,
        path.join(
          outputDirectory,
          'tmp',
          'esp32',
          'm5stackchan_cores3',
          mode,
          'stack-chan-host',
          'xsProj-esp32s3',
          'main',
          'idf_component.yml',
        ),
      )
    }
  } finally {
    rmSync(outputDirectory, { recursive: true, force: true })
  }
})

test('prepares RT camera dependencies in its own directory for all build modes', () => {
  const outputDirectory = mkdtempSync(path.join(tmpdir(), 'stackchan-rt-idf-dependencies-'))
  const cameraManifest = JSON.parse(
    readFileSync(new URL('../../host/modules/camera/manifest_device.json', import.meta.url)),
  )
  try {
    for (const mode of ['debug', 'instrument', 'release']) {
      const options = {
        outputDirectory,
        platformName: 'stackchan_rt',
        applicationName: 'stack-chan-host',
        mode,
      }
      const manifestPath = prepareCoreS3IdfDependencies(options)
      assert.equal(
        manifestPath,
        path.join(
          outputDirectory,
          'tmp/esp32/stackchan_rt',
          mode,
          'stack-chan-host/xsProj-esp32s3/main/idf_component.yml',
        ),
      )
      const first = readFileSync(manifestPath, 'utf8')
      for (const { name, version } of cameraManifest.dependencies) {
        assert.ok(first.includes(`espressif/${name}: ${version}`))
        assert.equal(count(first, `espressif/${name}:`), 1)
      }
      prepareCoreS3IdfDependencies(options)
      assert.equal(readFileSync(manifestPath, 'utf8'), first)
      assert.equal(count(first, 'espressif/esp_audio_codec:'), 0)
    }
  } finally {
    rmSync(outputDirectory, { recursive: true, force: true })
  }
})

/**
 * Counts non-overlapping occurrences in a string.
 * @param {string} source - Text to search.
 * @param {string} value - Value to count.
 * @returns {number} Number of occurrences.
 */
function count(source, value) {
  return source.split(value).length - 1
}

test('discovers local WebRTC components without editing their sources and isolates measurement builds', async () => {
  const { mkdirSync, writeFileSync, realpathSync } = await import('node:fs')
  const outputDirectory = mkdtempSync(path.join(tmpdir(), 'stackchan-realtime-deps-'))
  const solutionDirectory = path.join(outputDirectory, 'solution')
  const names = ['esp_webrtc', 'esp_peer', 'media_lib_utils', 'webrtc_utils', 'av_render']
  for (const name of names) {
    const component = path.join(solutionDirectory, 'components', name)
    mkdirSync(component, { recursive: true })
    writeFileSync(path.join(component, 'CMakeLists.txt'), 'idf_component_register()\n')
  }
  const options = {
    outputDirectory,
    solutionDirectory,
    platformName: 'm5stackchan_cores3',
    applicationName: 'stack-chan-host',
    mode: 'release',
    realtime: true,
  }
  try {
    const manifestPath = prepareCoreS3IdfDependencies(options)
    const components = path.resolve(path.dirname(manifestPath), '../components')
    for (const name of names) {
      assert.equal(
        realpathSync(path.join(components, name)),
        realpathSync(path.join(solutionDirectory, 'components', name)),
      )
      assert.equal(readFileSync(path.join(components, name, 'CMakeLists.txt'), 'utf8'), 'idf_component_register()\n')
    }
    const first = readFileSync(manifestPath, 'utf8')
    prepareCoreS3IdfDependencies(options)
    assert.equal(readFileSync(manifestPath, 'utf8'), first)
    assert.equal(count(first, 'espressif/esp_capture:'), 1)
    assert.equal(count(first, 'espressif/esp_sysview:'), 0)
  } finally {
    rmSync(outputDirectory, { recursive: true, force: true })
  }
})

test('rejects missing WebRTC sources before invoking the SDK', () => {
  const outputDirectory = mkdtempSync(path.join(tmpdir(), 'stackchan-realtime-missing-'))
  try {
    assert.throws(
      () =>
        prepareCoreS3IdfDependencies({
          outputDirectory,
          platformName: 'm5stackchan_cores3',
          applicationName: 'stack-chan-host',
          mode: 'release',
          realtime: true,
          solutionDirectory: path.join(outputDirectory, 'missing'),
        }),
      /Missing WebRTC component/,
    )
  } finally {
    rmSync(outputDirectory, { recursive: true, force: true })
  }
})

test('standard Host discovers Muse components on StopWatch', async () => {
  const { mkdirSync, writeFileSync } = await import('node:fs')
  const sourceManifest = JSON.parse(
    readFileSync(new URL('../../host/modules/muse-gadget/host.manifest.json', import.meta.url)),
  )
  const outputDirectory = mkdtempSync(path.join(tmpdir(), 'stackchan-muse-deps-'))
  try {
    for (const platformName of ['m5stack_stopwatch']) {
      const options = {
        outputDirectory,
        platformName,
        applicationName: 'stack-chan-host',
        mode: 'release',
        museSdkDirectory: path.join(outputDirectory, 'sdk'),
      }
      const esp32 = path.join(options.museSdkDirectory, 'esp32')
      mkdirSync(path.join(esp32, 'main'), { recursive: true })
      const header = path.join(esp32, 'main', 'link_pairing.h')
      writeFileSync(header, '/* SDK */')
      const manifest = prepareCoreS3IdfDependencies(options)
      const dependencies = sourceManifest.platforms[`esp32/${platformName}`].dependency
      const original = readFileSync(manifest, 'utf8')
      const cmake = path.resolve(path.dirname(manifest), '..', 'muse-sdk.cmake')
      const wrapper = path.resolve(path.dirname(manifest), '../..', 'link_pairing.h')
      const readInputs = () => [cmake, wrapper].map((file) => readFileSync(file, 'utf8'))
      const initial = readInputs()
      const object = path.join(path.dirname(wrapper), 'pairing-native.c.o')
      writeFileSync(object, 'original')
      prepareCoreS3IdfDependencies(options)
      assert.equal(readFileSync(object, 'utf8'), 'original')
      const otherSdk = path.join(outputDirectory, 'other')
      mkdirSync(path.join(otherSdk, 'esp32'), { recursive: true })
      prepareCoreS3IdfDependencies({ ...options, museSdkDirectory: otherSdk })
      assert.throws(() => readFileSync(object), { code: 'ENOENT' })
      writeFileSync(object, 'alternate')
      const alternate = readInputs()
      for (const [i, input] of initial.entries()) {
        assert.ok(input.includes(realpathSync(esp32).replaceAll('\\', '/')))
        assert.notEqual(input, alternate[i])
      }
      prepareCoreS3IdfDependencies(options)
      assert.deepEqual(readInputs(), initial)
      assert.throws(() => readFileSync(object), { code: 'ENOENT' })
      for (const name of ['esp_websocket_client', 'cjson']) {
        const { version } = dependencies.find((dependency) => dependency.name === name)
        assert.ok(original.includes(`espressif/${name}: '${version}'`))
        assert.equal(count(original, `espressif/${name}:`), 1)
        writeFileSync(manifest, original.replace(version, '0.0.0'))
        prepareCoreS3IdfDependencies(options)
        assert.equal(readFileSync(manifest, 'utf8'), original)
      }
      for (const component of ['noise', 'pairing']) {
        const generated = path.resolve(path.dirname(manifest), '..', 'components', `stackchan_muse_${component}`)
        const source = new URL(`../../host/modules/muse-gadget/native/${component}_component`, import.meta.url)
        assert.equal(realpathSync(generated), realpathSync(source))
      }
    }
  } finally {
    rmSync(outputDirectory, { recursive: true, force: true })
  }
})

test('StopWatch links the Gemini transport even without Muse', () => {
  const outputDirectory = mkdtempSync(path.join(tmpdir(), 'voice-idf-'))
  try {
    const manifest = prepareCoreS3IdfDependencies({
      outputDirectory,
      platformName: 'm5stack_stopwatch',
      applicationName: 'stack-chan-host',
      mode: 'release',
    })
    const components = path.resolve(path.dirname(manifest), '..', 'components')
    const gemini = JSON.parse(
      readFileSync(new URL('../../host/modules/voice/gemini-worker-manifest.json', import.meta.url)),
    )
    const [transport] = gemini.platforms.esp32.dependency
    assert.equal(
      realpathSync(path.join(components, transport.idf)),
      realpathSync(new URL('../../host/modules/voice/gemini-native', import.meta.url)),
    )
  } finally {
    rmSync(outputDirectory, { recursive: true, force: true })
  }
})

test('a pinned dependency applies its patch once and rebuilds offline', async () => {
  const { mkdirSync, writeFileSync, renameSync } = await import('node:fs')
  const root = mkdtempSync(path.join(tmpdir(), 'stackchan-git-deps-'))
  try {
    const source = path.join(root, 'source')
    const cache = path.join(root, 'build cache')
    const patch = path.join(root, 'change.patch')
    mkdirSync(source)
    const git = (...args) => execFileSync('git', ['-C', source, ...args], { encoding: 'utf8' }).trim()
    git('init', '--quiet')
    writeFileSync(path.join(source, 'file'), 'before\n')
    git('add', 'file')
    git(
      '-c',
      'user.name=test',
      '-c',
      'user.email=test@example.org',
      '-c',
      'commit.gpgsign=false',
      'commit',
      '-qm',
      'initial',
    )
    const revision = git('rev-parse', 'HEAD')
    writeFileSync(patch, '--- a/file\n+++ b/file\n@@ -1 +1 @@\n-before\n+after\n')
    const prepare = () => prepareGitDependency(cache, source, revision, patch)
    const first = prepare()
    const original = readFileSync(patch, 'utf8')
    writeFileSync(patch, original.replace('+after', '+new'))
    assert.equal(readFileSync(path.join(prepare(), 'file'), 'utf8'), 'new\n')
    writeFileSync(patch, original)
    renameSync(source, path.join(root, 'offline'))
    assert.equal(prepare(), first)
    const file = path.join(first, 'file')
    assert.equal(readFileSync(file, 'utf8'), 'after\n')
    writeFileSync(file, 'unexpected\n')
    assert.throws(prepare, /Modified dependency/)
    assert.equal(readFileSync(file, 'utf8'), 'unexpected\n')
  } finally {
    rmSync(root, { recursive: true, force: true })
  }
})

test('local TTS build requires explicitly provisioned pinned roots and does not create component links on failure', () => {
  const outputDirectory = mkdtempSync(path.join(tmpdir(), 'stackchan-local-tts-deps-'))
  try {
    const options = {
      outputDirectory,
      platformName: 'm5stackchan_cores3',
      applicationName: 'stack-chan-host',
      mode: 'release',
      localTtsRoots: { kome: undefined, mame: undefined },
    }
    assert.throws(() => prepareCoreS3IdfDependencies(options), /pinned upstream checkouts/)
    const components = path.join(
      outputDirectory,
      'tmp/esp32/m5stackchan_cores3/release/stack-chan-host/xsProj-esp32s3/components',
    )
    assert.equal(existsSync(path.join(components, 'kome-tts-esp32')), false)
    assert.equal(existsSync(path.join(components, 'mame-tts-esp32')), false)
  } finally {
    rmSync(outputDirectory, { recursive: true, force: true })
  }
})
