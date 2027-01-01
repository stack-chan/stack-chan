#!/usr/bin/env node

import { spawnSync } from 'node:child_process'
import { rmSync } from 'node:fs'
import path from 'node:path'
import {
  assertNoCustomBuildOutput,
  buildOutputDirectory,
  ensureBuildOutputDirectory,
  hostApplicationName,
  moddableOutputArguments,
} from './lib/build-output.mjs'
import { prepareBundleManifest, readFirmwareVersion } from './lib/firmware-bundle.mjs'
import { prepareCoreS3IdfDependencies } from './lib/idf-dependencies.mjs'
import {
  assertLocalTtsTrialModelLink,
  assertLocalTtsTrialSdkconfig,
  prepareCoreS3VersionSdkconfig,
} from './lib/moddable-version.mjs'
import { manifestUsesWebRtc, prepareWebRtcSolution } from './lib/webrtc-solution.mjs'

const args = process.argv.slice(2)

try {
  assertNoCustomBuildOutput(args)
} catch (error) {
  console.error(`[stack-chan] ${error.message}`)
  process.exit(1)
}

ensureBuildOutputDirectory()
let subprocessEnvironment = process.env
const platformIndex = args.indexOf('-p')
const platformArgument = platformIndex >= 0 ? (args[platformIndex + 1] ?? '') : ''
const platformName = platformArgument.split(/[/:\\]/).at(-1)
const manifest = args.find((arg) => arg.endsWith('.json'))
const isLocalTtsTrial = manifest && path.basename(manifest) === 'manifest_local_tts_trial.json'
let versionSdkconfig, wrapperManifest
const isCoreS3 = ['m5stack_cores3', 'm5stackchan_cores3'].includes(platformName)
let usesWebRtc = false
try {
  usesWebRtc = Boolean(manifest) && isCoreS3 && manifestUsesWebRtc(manifest, platformName)
  const solutionDirectory = usesWebRtc ? prepareWebRtcSolution() : undefined
  if (solutionDirectory) subprocessEnvironment = { ...subprocessEnvironment, ESP_WEBRTC_SOLUTION: solutionDirectory }
  if (manifest && isCoreS3) {
    const modeArgs = args.filter((arg) => ['-d', '-dn', '-dl', '-dx', '-i'].includes(arg))
    const mode = modeArgs.some((arg) => arg !== '-i') ? 'debug' : modeArgs.includes('-i') ? 'instrument' : 'release'
    prepareCoreS3IdfDependencies({
      outputDirectory: buildOutputDirectory,
      platformName,
      applicationName: hostApplicationName,
      mode,
      realtime: usesWebRtc,
      solutionDirectory,
      localTtsRoots:
        manifest?.split(/[\\/]/).at(-1) === 'manifest_local_tts_trial.json'
          ? { kome: process.env.STACKCHAN_KOME_ROOT, mame: process.env.STACKCHAN_MAME_ROOT }
          : undefined,
    })
  }
} catch (error) {
  console.error(`[stack-chan] CoreS3 build dependencies could not be prepared: ${error.message}`)
  process.exit(1)
}
if (targetsM5StackChanCoreS3(args)) {
  try {
    versionSdkconfig = prepareCoreS3VersionSdkconfig({
      realtime: usesWebRtc,
      manifestPath: manifest,
    })
    subprocessEnvironment = { ...subprocessEnvironment, SDKCONFIGPATH: versionSdkconfig.directory }
    if (isLocalTtsTrial) {
      if (
        args[args.indexOf('-t') + 1] !== 'build' ||
        args.some((arg) => ['-d', '-dn', '-dl', '-dx', '-i'].includes(arg))
      ) {
        throw new Error('Local TTS trial supports release build only')
      }
      wrapperManifest = prepareBundleManifest(
        { name: 'local-tts-trial', manifestPath: path.resolve(manifest) },
        versionSdkconfig.directory,
        buildOutputDirectory,
      )
      args[args.indexOf(manifest)] = wrapperManifest
    }
  } catch (error) {
    console.error(`[stack-chan] CoreS3 firmware version could not be prepared: ${error.message}`)
    process.exit(1)
  }
}
let result
try {
  result = spawnSync('mcconfig', [...moddableOutputArguments(), ...args], {
    env: subprocessEnvironment,
    stdio: 'inherit',
  })
  if (isLocalTtsTrial && result.status === 0) {
    const project = path.join(
      buildOutputDirectory,
      'tmp/esp32',
      platformName,
      'release',
      hostApplicationName,
      'xsProj-esp32s3',
    )
    assertLocalTtsTrialSdkconfig(versionSdkconfig.filePath, path.join(project, 'sdkconfig'))
    assertLocalTtsTrialModelLink(path.join(project, 'build/xs_esp32.map'))
    const actualVersion = readFirmwareVersion(path.join(project, 'build/xs_esp32.bin'))
    if (actualVersion !== versionSdkconfig.version)
      throw new Error('Local TTS trial app descriptor mismatch: ' + actualVersion)
  }
} catch (error) {
  console.error('[stack-chan] Local TTS trial verification failed: ' + error.message)
  result = { status: 1 }
} finally {
  if (wrapperManifest) rmSync(wrapperManifest, { force: true })
}

if (result.error) {
  console.error(`[stack-chan] mcconfigを実行できませんでした: ${result.error.message}`)
  process.exit(1)
}

process.exit(result.status ?? 1)

function targetsM5StackChanCoreS3(values) {
  const platformIndex = values.indexOf('-p')
  return platformIndex >= 0 && values[platformIndex + 1]?.toLowerCase().includes('m5stackchan_cores3')
}
