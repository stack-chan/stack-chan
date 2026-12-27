import {
  existsSync,
  lstatSync,
  mkdirSync,
  readFileSync,
  realpathSync,
  symlinkSync,
  unlinkSync,
  writeFileSync,
} from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { prepareGitDependency } from './git-dependency.mjs'
import { webRtcComponents } from './webrtc-solution.mjs'

const dependenciesByPlatform = {
  m5stack_stopwatch: [],
  m5stack_cores3: [['espressif/esp32-camera', '^2.0.10']],
  stackchan_rt: [
    ['espressif/esp32-camera', '^2.0.10'],
    ['espressif/esp_jpeg', '^1.3.1'],
  ],
  m5stackchan_cores3: [
    ['espressif/esp_audio_codec', '~2.5.0'],
    ['espressif/esp32-camera', '^2.0.10'],
  ],
}

/**
 * Seeds a generated ESP32 IDF manifest before Moddable adds dependencies.
 * @param {{outputDirectory: string, platformName: string, applicationName: string, mode: string, museSdkDirectory?: string}} options - Build output configuration.
 * @returns {string} Path to the prepared IDF component manifest.
 */
export function prepareCoreS3IdfDependencies({
  outputDirectory,
  platformName,
  applicationName,
  mode,
  realtime = false,
  solutionDirectory,
  museSdkDirectory,
}) {
  if (!outputDirectory) throw new Error('Build output directory is required')
  const baseDependencies = dependenciesByPlatform[platformName]
  if (!baseDependencies) throw new Error(`Unsupported IDF platform: ${platformName}`)
  if (!applicationName) throw new Error('Application name is required')
  if (!['debug', 'instrument', 'release'].includes(mode)) throw new Error(`Unsupported build mode: ${mode}`)

  const mainDirectory = path.join(
    outputDirectory,
    'tmp',
    'esp32',
    platformName,
    mode,
    applicationName,
    'xsProj-esp32s3',
    'main',
  )
  const manifestPath = path.join(mainDirectory, 'idf_component.yml')
  mkdirSync(mainDirectory, { recursive: true })

  const originalManifest = existsSync(manifestPath) ? readFileSync(manifestPath, 'utf8') : null
  let manifest =
    originalManifest ?? "## IDF Component Manager Manifest File\ndependencies:\n  idf:\n    version: '>=4.1.0'\n"

  if (!/^dependencies:\s*$/m.test(manifest)) {
    throw new Error(`IDF component manifest has no dependencies block: ${manifestPath}`)
  }

  for (const [name, version] of baseDependencies) {
    if (manifest.includes(`  ${name}:`)) continue
    if (!manifest.endsWith('\n')) manifest += '\n'
    manifest += `  ${name}: ${version}\n`
  }

  if (platformName === 'm5stack_stopwatch' && applicationName === 'stack-chan-host') {
    const source = fileURLToPath(new URL('../../host/modules/voice/gemini-native', import.meta.url))
    const components = path.join(mainDirectory, '..', 'components')
    mkdirSync(components, { recursive: true })
    linkComponent(source, path.join(components, 'stackchan_gemini'))
  }

  if (museSdkDirectory) {
    const museManifest = JSON.parse(
      readFileSync(new URL('../../host/modules/muse-gadget/host.manifest.json', import.meta.url)),
    )
    const dependencies = museManifest.platforms[`esp32/${platformName}`]?.dependency
    if (!dependencies) throw new Error(`Muse is not supported on ${platformName}`)
    for (const { name, version } of dependencies) {
      const dependency = `  espressif/${name}: '${version}'`
      const existing = new RegExp(`^ {2}espressif/${name}:.*$`, 'm')
      if (existing.test(manifest)) manifest = manifest.replace(existing, dependency)
      else manifest = `${manifest.trimEnd()}\n${dependency}\n`
    }

    const componentDirectory = path.join(mainDirectory, '..', 'components')
    mkdirSync(componentDirectory, { recursive: true })
    // Switching back to an older cache must invalidate Ninja and the XS makefile
    // even when all the selected source files predate the current objects.
    const sdk = realpathSync(path.join(museSdkDirectory, 'esp32')).replaceAll('\\', '/')
    const cmake = path.join(mainDirectory, '..', 'muse-sdk.cmake')
    const sdkPath = `set(MUSE_SDK [=[${sdk}]=])\n`
    if (needsUpdate(cmake, sdkPath)) writeFileSync(cmake, sdkPath)
    // mcconfig compiles XS bindings outside IDF with TMP_DIR on the include path.
    const tmpDirectory = path.resolve(mainDirectory, '../..')
    const voiceHeader = path.join(tmpDirectory, 'muse_voice_call_core.h')
    const voiceInclude = '#include "' + sdk + '/components/muse/muse_voice_call_core.h"\n'
    if (needsUpdate(voiceHeader, voiceInclude)) {
      const object = path.join(tmpDirectory, 'ptt-core.c.o')
      if (existsSync(object)) unlinkSync(object)
      writeFileSync(voiceHeader, voiceInclude)
    }
    const header = path.join(tmpDirectory, 'link_pairing.h')
    const include = `#include "${sdk}/main/link_pairing.h"\n`
    // SDK 10.5.0 emits .d files but its XS makefile doesn't read them.
    if (needsUpdate(header, include)) {
      const object = path.join(tmpDirectory, 'pairing-native.c.o')
      if (existsSync(object)) unlinkSync(object)
      writeFileSync(header, include)
    }
    linkComponent(path.join(sdk, 'components', 'secure_random'), path.join(componentDirectory, 'secure_random'))
    for (const component of ['noise', 'pairing']) {
      const source = fileURLToPath(
        new URL(`../../host/modules/muse-gadget/native/${component}_component`, import.meta.url),
      )
      linkComponent(source, path.join(componentDirectory, `stackchan_muse_${component}`))
    }
  }

  if (realtime) {
    if (!['m5stack_cores3', 'm5stackchan_cores3'].includes(platformName) || !solutionDirectory)
      throw new Error('RealtimeConversation requires CoreS3 and ESP_WEBRTC_SOLUTION')
    const componentDirectory = path.join(mainDirectory, '..', 'components')
    mkdirSync(componentDirectory, { recursive: true })
    for (const name of webRtcComponents) {
      const source = path.resolve(solutionDirectory, 'components', name)
      if (!existsSync(path.join(source, 'CMakeLists.txt'))) throw new Error(`Missing WebRTC component: ${name}`)
      linkComponent(source, path.join(componentDirectory, name))
    }
    // Use ESP-IDF's project component discovery; never patch the SDK CMake project.
    const conversation = JSON.parse(
      readFileSync(new URL('../../host/modules/realtime-conversation/esp32/manifest.json', import.meta.url)),
    )
    for (const { name, version } of conversation.dependencies) {
      if (name && !manifest.includes(`  espressif/${name}:`)) manifest += `  espressif/${name}: '${version}'\n`
    }
  }

  // Moddable 10.0.1 joins `idf.py add-dependency` commands with `&` on
  // POSIX. RT needs both entries seeded before make, including after a target
  // clean, to avoid concurrent manifest writes and reconfigure reading too early.
  if (manifest !== originalManifest) writeFileSync(manifestPath, manifest)
  console.log(`[stack-chan] prepared IDF dependencies: ${manifestPath}`)
  return manifestPath
}

function needsUpdate(filename, contents) {
  if (lstatSync(filename, { throwIfNoEntry: false })?.isSymbolicLink()) unlinkSync(filename)
  return !existsSync(filename) || readFileSync(filename, 'utf8') !== contents
}

function linkComponent(source, destination) {
  const current = lstatSync(destination, { throwIfNoEntry: false })
  if (current) {
    if (!current.isSymbolicLink()) throw new Error(`Refusing to replace component directory: ${destination}`)
    if (existsSync(destination) && realpathSync(destination) === realpathSync(source)) return
    unlinkSync(destination)
  }
  symlinkSync(source, destination, process.platform === 'win32' ? 'junction' : 'dir')
}

export function prepareMuseSdk(outputDirectory) {
  return prepareGitDependency(
    path.join(outputDirectory, 'dependencies', 'muse-gadget-sdk'),
    'https://github.com/meta/muse-gadget-sdk.git',
    'dfff3ea5e2b97b493b0b6495cb290dd2221662ed',
    fileURLToPath(new URL('../../patches/muse-pairing-diagnostics.patch', import.meta.url)),
  )
}
