import assert from 'node:assert/strict'
import { mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs'
import { tmpdir } from 'node:os'
import path from 'node:path'
import { test } from 'node:test'
import { prepareBundleManifest } from './firmware-bundle.mjs'
import {
  assertLocalTtsTrialModelLink,
  assertLocalTtsTrialSdkconfig,
  firmwareDescriptorVersion,
  prepareCoreS3VersionSdkconfig,
  prepareVersionSdkconfig,
  readModdableVersion,
  renderCoreS3VersionSdkconfig,
  STACKCHAN_HOST_API_VERSION,
} from './moddable-version.mjs'

test('renders the actual Moddable and Stack-chan host API versions without retaining a pinned value', () => {
  const source = `CONFIG_ESP_CONSOLE_UART=y
CONFIG_APP_PROJECT_VER_FROM_CONFIG=y
CONFIG_APP_PROJECT_VER="8.3.1"
CONFIG_SPIRAM=y
`
  const rendered = renderCoreS3VersionSdkconfig(source, '9.0.0')

  assert.match(rendered, /CONFIG_ESP_CONSOLE_UART=y/)
  assert.match(rendered, /CONFIG_SPIRAM=y/)
  assert.equal(count(rendered, 'CONFIG_APP_PROJECT_VER_FROM_CONFIG=y'), 1)
  assert.equal(count(rendered, `CONFIG_APP_PROJECT_VER="${firmwareDescriptorVersion('9.0.0')}"`), 1)
  assert.doesNotMatch(rendered, /CONFIG_APP_PROJECT_VER="8\.3\.1"/)
})

test('formats a readable host API suffix without discarding upstream build metadata', () => {
  assert.equal(firmwareDescriptorVersion('9.0.0'), firmwareDescriptorVersion('9.0.0', STACKCHAN_HOST_API_VERSION))
  assert.equal(firmwareDescriptorVersion('9.0.0+preview', 2), '9.0.0+preview.stackchan.2')
  assert.throws(() => firmwareDescriptorVersion('9.0.0', 0), /host API version/)
})

test('prepares an SDKCONFIGPATH directory from MODDABLE tools VERSION', () => {
  const fixture = mkdtempSync(path.join(tmpdir(), 'stackchan-moddable-version-'))
  const moddableDirectory = path.join(fixture, 'moddable')
  const sourceDirectory = path.join(fixture, 'source')
  const outputDirectory = path.join(fixture, 'output')

  try {
    mkdirSync(path.join(moddableDirectory, 'tools'), { recursive: true })
    mkdirSync(path.join(moddableDirectory, 'build/devices/esp32/targets/m5stack_cores3/sdkconfig'), {
      recursive: true,
    })
    mkdirSync(sourceDirectory, { recursive: true })
    writeFileSync(path.join(moddableDirectory, 'tools', 'VERSION'), '9.0.0\n')
    writeFileSync(
      path.join(moddableDirectory, 'build/devices/esp32/targets/m5stack_cores3/sdkconfig/partitions.csv'),
      'factory,app,factory,0x10000,0xFE0000\n',
    )
    writeFileSync(path.join(sourceDirectory, 'sdkconfig.defaults'), 'CONFIG_SPIRAM=y\n')

    const result = prepareCoreS3VersionSdkconfig({ moddableDirectory, outputDirectory, sourceDirectory })

    assert.equal(result.moddableVersion, '9.0.0')
    assert.equal(result.version, firmwareDescriptorVersion(result.moddableVersion))
    assert.equal(result.directory, path.join(outputDirectory, 'generated', 'sdkconfig', 'm5stackchan_cores3'))
    assert.ok(readFileSync(result.filePath, 'utf8').includes(`CONFIG_APP_PROJECT_VER="${result.version}"`))
    assert.match(readFileSync(result.partitionFilePath, 'utf8'), /0xFE0000/)
  } finally {
    rmSync(fixture, { recursive: true, force: true })
  }
})

test('rejects missing and unsafe Moddable versions', () => {
  assert.throws(() => readModdableVersion(''), /MODDABLE environment variable is required/)
  assert.throws(() => renderCoreS3VersionSdkconfig('', '9.0.0"\nCONFIG_FOO=y'), /Invalid Moddable SDK version/)
  assert.throws(() => renderCoreS3VersionSdkconfig('', 'v'.repeat(32)), /Invalid Moddable SDK version/)
  assert.throws(() => renderCoreS3VersionSdkconfig('', 'v'.repeat(24)), /firmware descriptor version/)
})

test('the CoreS3 realtime overlay enables Opus while preserving the standalone profile and SDK sources', () => {
  const fixture = mkdtempSync(path.join(tmpdir(), 'stackchan-opus-config-'))
  try {
    mkdirSync(path.join(fixture, 'tools'))
    writeFileSync(path.join(fixture, 'tools/VERSION'), '10.0.1')
    const sourceDirectory = path.join(fixture, 'profile')
    mkdirSync(sourceDirectory)
    const source =
      'CONFIG_AUDIO_ENCODER_OPUS_SUPPORT=n\nCONFIG_AUDIO_DECODER_OPUS_SUPPORT=n\nCONFIG_AUDIO_DECODER_MP3_SUPPORT=y\n' +
      'CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=16384\nCONFIG_SPIRAM_SPEED_40M=y\nCONFIG_ESPTOOLPY_FLASHMODE_DIO=y\n'
    writeFileSync(path.join(sourceDirectory, 'sdkconfig.defaults'), source)
    const partitionSourcePath = path.join(sourceDirectory, 'partitions.csv')
    writeFileSync(partitionSourcePath, 'factory,app,factory,0x10000,0x300000\n')
    const options = {
      moddableDirectory: fixture,
      outputDirectory: path.join(fixture, 'out'),
      sourceDirectory,
      partitionSourcePath,
    }
    const live = prepareCoreS3VersionSdkconfig({ ...options, realtime: true })
    const values = new Map(
      readFileSync(live.filePath, 'utf8')
        .split('\n')
        .filter((line) => line.startsWith('CONFIG_'))
        .map((line) => line.split('=')),
    )
    assert.equal(values.get('CONFIG_AUDIO_ENCODER_OPUS_SUPPORT'), 'y')
    assert.equal(values.get('CONFIG_AUDIO_DECODER_OPUS_SUPPORT'), 'y')
    assert.equal(values.get('CONFIG_AUDIO_DECODER_MP3_SUPPORT'), 'y')
    // Feature allocation policy may change; the board's validated bus timings must survive.
    assert.equal(values.has('CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL'), false)
    const boardValues = new Map(source.split('\n').map((line) => line.split('=')))
    for (const key of ['CONFIG_SPIRAM_SPEED_40M', 'CONFIG_ESPTOOLPY_FLASHMODE_DIO'])
      assert.equal(values.get(key), boardValues.get(key))
    assert.equal(readFileSync(live.partitionFilePath, 'utf8'), readFileSync(partitionSourcePath, 'utf8'))
    const performance = prepareCoreS3VersionSdkconfig({ ...options, realtime: true, memoryPerformance: true })
    const performanceKeys = new Set(
      readFileSync(performance.filePath, 'utf8')
        .split('\n')
        .map((line) => line.split('=')[0]),
    )
    for (const key of ['CONFIG_SPIRAM_SPEED_40M', 'CONFIG_ESPTOOLPY_FLASHMODE_DIO'])
      assert.equal(
        performanceKeys.has(key),
        false,
        'only the explicit performance profile defers timings to its manifest',
      )
    const normal = prepareCoreS3VersionSdkconfig(options)
    assert.match(readFileSync(normal.filePath, 'utf8'), /CONFIG_AUDIO_ENCODER_OPUS_SUPPORT=n/)
    assert.match(readFileSync(normal.filePath, 'utf8'), /CONFIG_SPIRAM_SPEED_40M=y/)
    assert.equal(readFileSync(path.join(sourceDirectory, 'sdkconfig.defaults'), 'utf8'), source)
  } finally {
    rmSync(fixture, { recursive: true, force: true })
  }
})

function count(source, value) {
  return source.split(value).length - 1
}

// The SDK merges its base config before feature manifests and the application overlay.
test('base SDK settings are not replayed after feature manifests', () => {
  const fixture = mkdtempSync(path.join(tmpdir(), 'stackchan-base-config-'))
  try {
    const sourceDirectory = path.join(fixture, 'build/devices/esp32/xsProj-esp32')
    mkdirSync(sourceDirectory, { recursive: true })
    mkdirSync(path.join(fixture, 'tools'))
    writeFileSync(path.join(fixture, 'tools/VERSION'), '9.5.0')
    writeFileSync(path.join(sourceDirectory, 'sdkconfig.defaults'), 'CONFIG_BT_ENABLED=n\nCONFIG_BT_NIMBLE_ENABLED=n\n')
    const partitionSourcePath = path.join(sourceDirectory, 'partitions.csv')
    writeFileSync(partitionSourcePath, 'factory,app,factory,0x10000,0x300000\n')
    const result = prepareVersionSdkconfig({
      platformName: 'm5stack',
      moddableDirectory: fixture,
      outputDirectory: path.join(fixture, 'output'),
      sourceDirectory,
      partitionSourcePath,
    })
    const featureConfig = new Map([
      ['CONFIG_BT_ENABLED', 'y'],
      ['CONFIG_BT_NIMBLE_ENABLED', 'y'],
    ])
    for (const line of readFileSync(result.filePath, 'utf8').split('\n')) {
      if (line.startsWith('CONFIG_')) {
        const index = line.indexOf('=')
        featureConfig.set(line.slice(0, index), line.slice(index + 1))
      }
    }
    assert.equal(featureConfig.get('CONFIG_BT_ENABLED'), 'y')
    assert.equal(featureConfig.get('CONFIG_BT_NIMBLE_ENABLED'), 'y')
    assert.equal(featureConfig.get('CONFIG_APP_PROJECT_VER'), `"${firmwareDescriptorVersion('9.5.0')}"`)
  } finally {
    rmSync(fixture, { recursive: true, force: true })
  }
})

test('local TTS trial appends sdkconfig manifest after the source manifest', (t) => {
  const fixture = mkdtempSync(path.join(tmpdir(), 'stackchan-local-overlay-'))
  t.after(() => rmSync(fixture, { recursive: true, force: true }))
  const manifest = path.join(fixture, 'manifest_local_tts_trial.json')
  writeFileSync(manifest, JSON.stringify({ build: { SDKCONFIGPATH: 'board-defaults' } }))
  const sdkconfigDirectory = path.join(fixture, 'generated/sdkconfig')
  const wrapper = prepareBundleManifest(
    { name: 'local-tts-trial', manifestPath: manifest },
    sdkconfigDirectory,
    fixture,
  )
  const includes = JSON.parse(readFileSync(wrapper, 'utf8')).include
  assert.equal(path.dirname(wrapper), path.dirname(manifest))
  assert.equal(includes[0], manifest)
  assert.equal(JSON.parse(readFileSync(includes[1], 'utf8')).build.SDKCONFIGPATH, sdkconfigDirectory)
  assert.equal(JSON.parse(readFileSync(manifest, 'utf8')).build.SDKCONFIGPATH, 'board-defaults')
})

test('local TTS trial actual sdkconfig gate rejects board-default drift and missing flags', (t) => {
  const fixture = mkdtempSync(path.join(tmpdir(), 'stackchan-local-config-'))
  t.after(() => rmSync(fixture, { recursive: true, force: true }))
  const expected = path.join(fixture, 'sdkconfig.defaults')
  const actual = path.join(fixture, 'sdkconfig')
  const config =
    [
      'CONFIG_APP_PROJECT_VER_FROM_CONFIG=y',
      'CONFIG_APP_PROJECT_VER="10.5.0+stackchan.9"',
      'CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y',
      'CONFIG_ESPTOOLPY_FLASHMODE_QIO=y',
      'CONFIG_SPIRAM_MODE_QUAD=y',
      'CONFIG_SPIRAM_SPEED_80M=y',
      'CONFIG_CAMERA_DMA_BUFFER_SIZE_MAX=16384',
      'CONFIG_AUDIO_ENCODER_OPUS_SUPPORT=y',
      'CONFIG_AUDIO_DECODER_OPUS_SUPPORT=y',
      'CONFIG_AUDIO_DECODER_MP3_SUPPORT=y',
      'CONFIG_AUDIO_DECODER_AAC_SUPPORT=n',
    ].join('\n') + '\n'
  writeFileSync(expected, config)
  writeFileSync(
    actual,
    config.replace('CONFIG_AUDIO_DECODER_AAC_SUPPORT=n', '# CONFIG_AUDIO_DECODER_AAC_SUPPORT is not set'),
  )
  assert.doesNotThrow(() => assertLocalTtsTrialSdkconfig(expected, actual))
  for (const [key, before, after] of [
    ['CONFIG_APP_PROJECT_VER', '"10.5.0+stackchan.9"', '"1"'],
    ['CONFIG_ESPTOOLPY_FLASHMODE_QIO', 'y', 'n'],
    ['CONFIG_SPIRAM_SPEED_80M', 'y', 'n'],
    ['CONFIG_CAMERA_DMA_BUFFER_SIZE_MAX', '16384', '32768'],
    ['CONFIG_AUDIO_ENCODER_OPUS_SUPPORT', 'y', 'n'],
    ['CONFIG_AUDIO_DECODER_AAC_SUPPORT', 'n', 'y'],
  ]) {
    writeFileSync(actual, config.replace(`${key}=${before}`, `${key}=${after}`))
    assert.throws(() => assertLocalTtsTrialSdkconfig(expected, actual), new RegExp(key))
  }
  writeFileSync(actual, config.replace('CONFIG_AUDIO_DECODER_OPUS_SUPPORT=y\n', ''))
  assert.throws(() => assertLocalTtsTrialSdkconfig(expected, actual), /CONFIG_AUDIO_DECODER_OPUS_SUPPORT/)
})

test('local TTS trial model gate requires real linked addresses for all providers', (t) => {
  const fixture = mkdtempSync(path.join(tmpdir(), 'stackchan-local-model-link-'))
  t.after(() => rmSync(fixture, { recursive: true, force: true }))
  const map = path.join(fixture, 'xs_esp32.map')
  const symbols = [
    'kome_tts_model_voice_min',
    'kome_tts_model_voice',
    'kome_tts_model_yomi',
    'mame_tts_model_voice',
    'mame_tts_model_english',
    'sc_local_tts_start_preset',
    'xs_local_tts_start',
  ]
  const valid = symbols.map((symbol) => `  0x42001004  ${symbol}`).join('\n') + '\n'
  writeFileSync(map, valid)
  assert.doesNotThrow(() => assertLocalTtsTrialModelLink(map))
  writeFileSync(map, valid.replace(/ {2}0x42001004 {2}mame_tts_model_voice/, 'mame_tts_model_voice    libmame.a'))
  assert.throws(() => assertLocalTtsTrialModelLink(map), /mame_tts_model_voice/)
})
