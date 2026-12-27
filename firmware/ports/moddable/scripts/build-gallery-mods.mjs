import { execFileSync } from 'node:child_process'
import { readFileSync, rmSync } from 'node:fs'
import { basename, dirname } from 'node:path'
import { fileURLToPath } from 'node:url'

import {
  galleryArchivePlans,
  stageGalleryArchive,
  validateGalleryArchive,
} from '../../../../web/scripts/gallery-archives.mjs'
import { buildOutputDirectory } from './lib/build-output.mjs'
import { resolveModArchivePath } from './lib/mod-flash.mjs'

const firmware = fileURLToPath(new URL('../', import.meta.url))
const webDist = fileURLToPath(new URL('../../../../web/dist/', import.meta.url))
const mode = 'release'
const builds = galleryArchivePlans(webDist).map((plan) => {
  const projectName = basename(dirname(plan.manifest))
  const archivePath = resolveModArchivePath({ outputDirectory: buildOutputDirectory, mode, projectName })
  rmSync(archivePath, { force: true })
  execFileSync(
    process.execPath,
    ['scripts/firmware.mjs', 'mod:build', '--device=m5stackchan_cores3', `--mode=${mode}`, plan.manifest],
    { cwd: firmware, stdio: 'inherit' },
  )
  const archive = readFileSync(archivePath)
  validateGalleryArchive(plan, archive)
  return { plan, archive }
})

for (const { plan, archive } of builds) stageGalleryArchive(plan, archive)
console.log(`Staged ${builds.length} Gallery MOD archives`)
