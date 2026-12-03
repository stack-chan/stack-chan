export const STACKCHAN_HOST_API_VERSION = 5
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
