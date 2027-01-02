import { Buffer } from 'node:buffer'
import { existsSync, mkdirSync, readFileSync, writeFileSync } from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { STACKCHAN_HOST_API_VERSION } from '../../host/app/mod-host-api.js'
import { buildOutputDirectory } from './build-output.mjs'
import { localManifests } from './webrtc-solution.mjs'

const libraryDirectory = path.dirname(fileURLToPath(import.meta.url))
export const coreS3SdkconfigSourceDirectory = path.resolve(
  libraryDirectory,
  '../../host/modules/audio/platforms/m5stackchan-cores3/sdkconfig',
)
export { STACKCHAN_HOST_API_VERSION }

/**
 * Reads the Moddable SDK version that must be exposed through esp_app_desc.
 * @param {string|undefined} moddableDirectory - Moddable SDK root.
 * @returns {string} Validated SDK version.
 */
export function readModdableVersion(moddableDirectory = process.env.MODDABLE) {
  if (!moddableDirectory) throw new Error('MODDABLE environment variable is required')
  const versionPath = path.join(moddableDirectory, 'tools', 'VERSION')
  let version
  try {
    version = readFileSync(versionPath, 'utf8').trim()
  } catch (error) {
    throw new Error(`Moddable SDK version could not be read: ${versionPath} (${error.message})`)
  }
  assertDescriptorVersion(version)
  return version
}

/**
 * Adds the Stack-chan host API generation to the Moddable SDK version stored in
 * esp_app_desc. Legacy firmware has no suffix and is therefore host API 0.
 * @param {string} moddableVersion - Moddable SDK version.
 * @param {number} hostApiVersion - Stack-chan host API generation.
 * @returns {string} Firmware descriptor version.
 */
export function firmwareDescriptorVersion(moddableVersion, hostApiVersion = STACKCHAN_HOST_API_VERSION) {
  assertDescriptorVersion(moddableVersion)
  if (!Number.isSafeInteger(hostApiVersion) || hostApiVersion < 1) {
    throw new Error(`Invalid Stack-chan host API version: ${hostApiVersion}`)
  }
  const separator = moddableVersion.includes('+') ? '.' : '+'
  const version = `${moddableVersion}${separator}stackchan.${hostApiVersion}`
  assertDescriptorVersion(version, 'firmware descriptor version')
  return version
}

/**
 * Produces an sdkconfig overlay with the Moddable SDK and Stack-chan host API versions.
 * @param {string} source - Base sdkconfig.defaults contents.
 * @param {string} version - Moddable SDK version for esp_app_desc.
 * @returns {string} Generated sdkconfig.defaults contents.
 */
export function renderVersionSdkconfig(source, version, manifestOverrides = new Set()) {
  const descriptorVersion = firmwareDescriptorVersion(version)
  const base = source
    .replaceAll('\r\n', '\n')
    .split('\n')
    .filter((line) => {
      const key = /^(?:#\s+)?(CONFIG_[A-Z0-9_]+)(?:=|\s+is not set\s*$)/.exec(line.trimStart())?.[1]
      return (
        key !== 'CONFIG_APP_PROJECT_VER' && key !== 'CONFIG_APP_PROJECT_VER_FROM_CONFIG' && !manifestOverrides.has(key)
      )
    })
    .join('\n')
    .trimEnd()

  return `${base}

# Generated from $MODDABLE/tools/VERSION and the Stack-chan host API generation.
CONFIG_APP_PROJECT_VER_FROM_CONFIG=y
CONFIG_APP_PROJECT_VER="${descriptorVersion}"
`
}

/**
 * Writes a generated sdkconfig directory for Moddable's SDKCONFIGPATH.
 * @param {{platformName: string, moddableDirectory?: string, outputDirectory?: string, sourceDirectory: string, partitionSourcePath: string}} options - Generation inputs.
 * @returns {{directory: string, filePath: string, partitionFilePath: string, version: string, moddableVersion: string}} Generated configuration details.
 */
export function prepareVersionSdkconfig({
  platformName,
  moddableDirectory = process.env.MODDABLE,
  outputDirectory = buildOutputDirectory,
  sourceDirectory,
  partitionSourcePath,
  manifestOverrides,
  realtime = false,
  memoryPerformance = false,
}) {
  if (!/^[0-9A-Za-z._-]+$/.test(platformName)) {
    throw new Error(`Invalid sdkconfig platform name: ${platformName || 'missing'}`)
  }
  const moddableVersion = readModdableVersion(moddableDirectory)
  const version = firmwareDescriptorVersion(moddableVersion)
  const sourcePath = path.join(sourceDirectory, 'sdkconfig.defaults')
  // Base SDK settings are already merged before manifest esp32Config settings.
  // Replaying them as an application overlay would disable features such as BLE.
  const isBaseConfig =
    path.resolve(sourceDirectory) === path.resolve(moddableDirectory, 'build/devices/esp32/xsProj-esp32')
  let source = isBaseConfig ? '' : readFileSync(sourcePath, 'utf8')
  // The SDK merges this application overlay after manifest esp32Config.
  // Preserve WebRTC codec and allocation settings without changing the board timing.
  if (realtime)
    source = source
      .replace(/^CONFIG_AUDIO_(ENCODER|DECODER)_OPUS_SUPPORT=.*$/gm, 'CONFIG_AUDIO_$1_OPUS_SUPPORT=y')
      .replace(/^CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=.*\n?/gm, '')
  // Let optional performance profiles supply their own memory bus timing.
  if (memoryPerformance)
    source = source.replace(/^CONFIG_(?:SPIRAM_SPEED_(?:40M|80M)|ESPTOOLPY_FLASHMODE_(?:DIO|QIO))=.*\n?/gm, '')
  const sdkconfig = renderVersionSdkconfig(source, moddableVersion, manifestOverrides)
  const directory = path.join(outputDirectory, 'generated', 'sdkconfig', platformName)
  const filePath = path.join(directory, 'sdkconfig.defaults')
  const partitionFilePath = path.join(directory, 'partitions.csv')
  const partitions = readFileSync(partitionSourcePath)

  mkdirSync(directory, { recursive: true })
  const previous = existsSync(filePath) ? readFileSync(filePath, 'utf8') : null
  if (previous !== sdkconfig) writeFileSync(filePath, sdkconfig)
  const previousPartitions = existsSync(partitionFilePath) ? readFileSync(partitionFilePath) : null
  if (!previousPartitions?.equals(partitions)) writeFileSync(partitionFilePath, partitions)

  console.log(`[stack-chan] prepared firmware version ${version}: ${filePath}`)
  return { directory, filePath, partitionFilePath, version, moddableVersion }
}

/**
 * Writes the M5StackChan CoreS3 sdkconfig overlay used by normal firmware builds.
 * @param {{moddableDirectory?: string, outputDirectory?: string, sourceDirectory?: string, partitionSourcePath?: string}} options - Generation inputs.
 * @returns {{directory: string, filePath: string, partitionFilePath: string, version: string, moddableVersion: string}} Generated configuration details.
 */
export function prepareCoreS3VersionSdkconfig({
  moddableDirectory = process.env.MODDABLE,
  outputDirectory = buildOutputDirectory,
  sourceDirectory = coreS3SdkconfigSourceDirectory,
  realtime = false,
  memoryPerformance = false,
  manifestPath,
  partitionSourcePath = path.join(
    moddableDirectory ?? '',
    'build',
    'devices',
    'esp32',
    'targets',
    'm5stack_cores3',
    'sdkconfig',
    'partitions.csv',
  ),
} = {}) {
  let sanotts = false
  let wakewordUi = false
  const overrides = new Set()
  if (manifestPath) {
    const app = path.resolve(libraryDirectory, '../../host/app')
    for (const { filename, manifest, platform } of localManifests(manifestPath, 'm5stackchan_cores3')) {
      sanotts ||= filename === path.join(app, 'manifest_sanotts_profile.json')
      wakewordUi ||= filename === path.join(app, 'manifest_m5stackchan_cores3_wakeword_ui.json')
      memoryPerformance ||= filename === path.join(app, 'manifest_openai_live.json')
      for (const key of Object.keys({ ...manifest.esp32Config, ...platform?.esp32Config })) overrides.add(key)
    }
  }
  const platformName = sanotts
    ? 'm5stackchan_cores3_sanotts'
    : wakewordUi
      ? 'm5stackchan_cores3_wakeword_ui'
      : 'm5stackchan_cores3'
  const sdkconfig = prepareVersionSdkconfig({
    platformName,
    moddableDirectory,
    outputDirectory,
    sourceDirectory,
    partitionSourcePath: sanotts
      ? path.resolve(libraryDirectory, '../../host/modules/audio/sanotts-jp/partitions.csv')
      : partitionSourcePath,
    realtime,
    memoryPerformance,
    manifestOverrides: sanotts || wakewordUi ? overrides : undefined,
  })
  return { ...sdkconfig, wakewordUi }
}

export const renderCoreS3VersionSdkconfig = renderVersionSdkconfig

/**
 * Validates a version before embedding it in a quoted Kconfig value and the
 * 32-byte esp_app_desc version field.
 * @param {string} version - Candidate version.
 */
function assertDescriptorVersion(version, label = 'Moddable SDK version') {
  if (!/^[0-9A-Za-z][0-9A-Za-z.+-]*$/.test(version) || Buffer.byteLength(version, 'utf8') > 31) {
    throw new Error(`Invalid ${label} for esp_app_desc: ${version || 'missing'}`)
  }
}

export function assertLocalTtsTrialSdkconfig(expectedPath, actualPath) {
  const parse = (text) => {
    const values = new Map()
    for (const line of text.split(/\r?\n/)) {
      const setting = /^(CONFIG_[A-Z0-9_]+)=(.*)$/.exec(line)
      const disabled = /^# (CONFIG_[A-Z0-9_]+) is not set$/.exec(line)
      if (setting) values.set(setting[1], setting[2])
      else if (disabled) values.set(disabled[1], 'n')
    }
    return values
  }
  const expected = parse(readFileSync(expectedPath, 'utf8'))
  const actual = parse(readFileSync(actualPath, 'utf8'))
  const required = [
    'CONFIG_APP_PROJECT_VER_FROM_CONFIG',
    'CONFIG_APP_PROJECT_VER',
    'CONFIG_ESPTOOLPY_FLASHSIZE_16MB',
    'CONFIG_ESPTOOLPY_FLASHMODE_QIO',
    'CONFIG_SPIRAM_MODE_QUAD',
    'CONFIG_SPIRAM_SPEED_80M',
    'CONFIG_CAMERA_DMA_BUFFER_SIZE_MAX',
    'CONFIG_AUDIO_ENCODER_OPUS_SUPPORT',
    'CONFIG_AUDIO_DECODER_OPUS_SUPPORT',
    'CONFIG_AUDIO_DECODER_MP3_SUPPORT',
  ]
  const keys = new Set([...required, ...[...expected.keys()].filter((key) => /^CONFIG_AUDIO_.*_SUPPORT$/.test(key))])
  const mismatches = []
  for (const key of keys) {
    if (!expected.has(key) || actual.get(key) !== expected.get(key)) {
      mismatches.push(`${key}: expected ${expected.get(key) ?? 'missing'}, actual ${actual.get(key) ?? 'missing'}`)
    }
  }
  if (mismatches.length) throw new Error(`Local TTS trial sdkconfig mismatch: ${mismatches.join('; ')}`)
}

export function assertLocalTtsTrialModelLink(mapPath) {
  const map = readFileSync(mapPath, 'utf8')
  for (const symbol of [
    'kome_tts_model_voice_min',
    'kome_tts_model_voice',
    'kome_tts_model_yomi',
    'mame_tts_model_voice',
    'mame_tts_model_english',
    'sc_local_tts_start_preset',
    'xs_local_tts_start',
  ]) {
    if (!new RegExp(`^\\s+0x[1-9a-f][0-9a-f]*\\s+${symbol}$`, 'mi').test(map)) {
      throw new Error(`Local TTS trial model symbol not linked: ${symbol}`)
    }
  }
}
