export const STACKCHAN_HOST_API_VERSION = 9
export const EXACT_MOD_HOST_API_VERSION = 5
export const MOD_HOST_API_RESOURCE = 'stackchan-host-api.txt'

/** @param {Uint8Array} bytes */
export function decodeModHostApiVersion(bytes) {
  if (bytes.length === 0 || bytes.length > 5 || bytes[0] === 48) return undefined
  let version = 0
  for (const byte of bytes) {
    if (byte < 48 || byte > 57) return undefined
    version = version * 10 + byte - 48
  }
  return version
}

/** @param {number} host @param {number | undefined} archive */
export function isModHostApiCompatible(host, archive) {
  return (host < EXACT_MOD_HOST_API_VERSION && archive === undefined) || host === archive
}

const resourceName = MOD_HOST_API_RESOURCE
const atom = (name) => [...name].reduce((number, char) => (number * 256 + char.charCodeAt(0)) >>> 0, 0)
const XS_A = atom('XS_A')
const RSRC = atom('RSRC')
const PATH = atom('PATH')
const DATA = atom('DATA')

/**
 * Reads the generation from a regular XS archive resource. The XS VERS atom
 * still describes the bytecode version and is checked separately.
 * @param {Uint8Array} bytes
 * @returns {{status: 'declared', version: number} | {status: 'legacy' | 'invalid'}}
 */
export function archiveModHostApiVersion(bytes) {
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength)
  const invalid = { status: 'invalid' }
  if (view.byteLength < 8 || view.getUint32(0) !== view.byteLength || view.getUint32(4) !== XS_A) return invalid

  function readAtom(offset, limit) {
    if (limit - offset < 8) return undefined
    const size = view.getUint32(offset)
    if (size < 8 || size > limit - offset) return undefined
    return { type: view.getUint32(offset + 4), start: offset + 8, end: offset + size }
  }

  let version
  let hasResources = false
  for (let offset = 8; offset < bytes.length; ) {
    const section = readAtom(offset, bytes.length)
    if (!section) return invalid
    if (section.type === RSRC) {
      if (hasResources) return invalid
      hasResources = true
      for (let resource = section.start; resource < section.end; ) {
        const name = readAtom(resource, section.end)
        if (name?.type !== PATH) return invalid
        const data = readAtom(name.end, section.end)
        if (data?.type !== DATA) return invalid
        let marker = name.end - name.start > resourceName.length && bytes[name.start + resourceName.length] === 0
        for (let index = 0; marker && index < resourceName.length; index++) {
          marker = resourceName.charCodeAt(index) === bytes[name.start + index]
        }
        if (marker) {
          if (version !== undefined) return invalid
          version = decodeModHostApiVersion(bytes.subarray(data.start, data.end))
          if (version === undefined) return invalid
        }
        resource = data.end
      }
    }
    offset = section.end
  }
  return version === undefined ? { status: 'legacy' } : { status: 'declared', version }
}

/** @param {Uint8Array} bytes @param {number} hostApiVersion */
export function checkModHostApi(bytes, hostApiVersion) {
  const marker = archiveModHostApiVersion(bytes)
  if (marker.status === 'invalid') return { compatible: false, archive: marker }
  const version = marker.status === 'declared' ? marker.version : undefined
  return { compatible: isModHostApiCompatible(hostApiVersion, version), archive: marker }
}
