import { existsSync, readFileSync, statSync } from 'node:fs'
import path from 'node:path'
import { buildOutputDirectory } from './build-output.mjs'
import { prepareGitDependency } from './git-dependency.mjs'

export const webRtcSolutionRevision = 'c8650846b512e6e1375e5f78c1c41619b8d645eb'
export const webRtcComponents = ['esp_webrtc', 'esp_peer', 'media_lib_utils', 'webrtc_utils', 'av_render']
const repository = 'https://github.com/espressif/esp-webrtc-solution.git'

/** Examines local includes for the public capability, leaving SDK manifests to mcconfig. */
export function manifestUsesWebRtc(manifestPath, platformName) {
  for (const { manifest } of localManifests(manifestPath, platformName)) {
    if (manifest.modules?.realtimeConversation) return true
  }
  return false
}

export function* localManifests(manifestPath, platformName) {
  const visited = new Set()
  function* visit(filename) {
    if (statSync(filename).isDirectory()) filename = path.join(filename, 'manifest.json')
    if (visited.has(filename)) return
    visited.add(filename)
    const manifest = JSON.parse(readFileSync(filename, 'utf8'))
    const platform = manifest.platforms?.[`esp32/${platformName}`]
    yield { filename, manifest, platform }
    for (const include of [manifest.include, platform?.include].flat()) {
      if (typeof include === 'string' && !include.includes('$('))
        yield* visit(path.resolve(path.dirname(filename), include))
    }
  }
  yield* visit(path.resolve(manifestPath))
}

/** Keeps external sources in this workspace; never modifies the Moddable SDK. */
export function prepareWebRtcSolution({
  solutionDirectory = process.env.ESP_WEBRTC_SOLUTION,
  outputDirectory = buildOutputDirectory,
} = {}) {
  if (solutionDirectory) return validateSolution(path.resolve(solutionDirectory))
  const directory = path.join(outputDirectory, 'dependencies', 'esp-webrtc-solution')
  prepareGitDependency(directory, repository, webRtcSolutionRevision)
  return validateSolution(directory)
}

function validateSolution(directory) {
  for (const name of webRtcComponents)
    if (!existsSync(path.join(directory, 'components', name, 'CMakeLists.txt')))
      throw new Error(`Missing WebRTC component: ${name} (${directory})`)
  return directory
}
