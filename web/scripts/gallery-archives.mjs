import { readFileSync, writeFileSync } from 'node:fs'
import { dirname, join } from 'node:path'
import { checkModHostApi, STACKCHAN_HOST_API_VERSION } from '../../firmware/ports/moddable/host/app/mod-host-api.js'
import { profileFor } from '../editor/capabilities.mjs'
import { isXsArchive, xsArchiveVersion } from '../editor/mod-builder.mjs'
import { isXsVersionCompatible } from '../editor/xs-compatibility.mjs'
import { parseModDefinition } from '../mod-gallery/mod-definition.mjs'
import { gallerySourceFiles } from './gallery-samples.mjs'

const XS_PARTITION_BYTES = 256 * 1024

export function galleryArchivePlans(webDist) {
  const catalog = JSON.parse(readFileSync(join(webDist, 'mod-gallery/catalog.json'), 'utf8'))
  const sources = gallerySourceFiles()
  return catalog.definitions.flatMap((path) => {
    const slug = /^samples\/([^/]+)\/stackchan-mod\.json$/.exec(path)?.[1]
    if (!slug || slug === 'image-avatar-lite') return []

    const definitionPath = join(webDist, 'mod-gallery', path)
    const definition = JSON.parse(readFileSync(definitionPath, 'utf8'))
    const { type, source, targets } = parseModDefinition(definition)
    if (type !== 'text') return []

    const manifest = sources.get(`${slug}/${source.path}`)
    if (!manifest) throw new Error(`${slug}: missing firmware example for ${source.path}`)

    const target = 'm5stackchan-cores3'
    if (!targets.includes(target) || targets.some((item) => item !== target && item !== 'simulator')) {
      throw new Error(`${slug}: unsupported Gallery build targets: ${targets.join(', ')}`)
    }
    return [{ slug, manifest, definitionPath, definition, target, targets }]
  })
}

export function validateGalleryArchive({ slug, targets }, archive) {
  if (archive?.byteLength > XS_PARTITION_BYTES) {
    throw new Error(`${slug}: archive size ${archive.byteLength} bytes exceeds the ${XS_PARTITION_BYTES}-byte xs partition`)
  }
  if (!isXsArchive(archive)) throw new Error(`${slug}: invalid XS archive`)
  const version = xsArchiveVersion(archive)
  for (const target of targets) {
    if (!isXsVersionCompatible(version, profileFor(target).xsArchiveVersionRange)) {
      throw new Error(`${slug}: incompatible XS version ${version?.join('.') ?? 'missing'} for ${target}`)
    }
  }
  if (!checkModHostApi(archive, STACKCHAN_HOST_API_VERSION).compatible) {
    throw new Error(`${slug}: archive must use Host API ${STACKCHAN_HOST_API_VERSION}`)
  }
}

export function stageGalleryArchive({ slug, definitionPath, definition, target }, archive) {
  const path = `${slug}.xsa`
  writeFileSync(join(dirname(definitionPath), path), archive)
  const published = { ...definition, artifacts: [{ format: 'xsa', path, target }] }
  writeFileSync(definitionPath, `${JSON.stringify(published, null, 2)}\n`)
}
