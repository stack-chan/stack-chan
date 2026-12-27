import { MOD_HOST_API_RESOURCE, STACKCHAN_HOST_API_VERSION } from 'mod-host-api'

function archive(version?: number): ArrayBuffer {
  const marker = version === undefined ? '' : String(version)
  const byteLength = marker ? 45 + MOD_HOST_API_RESOURCE.length + marker.length : 20
  const buffer = new ArrayBuffer(byteLength)
  const bytes = new Uint8Array(buffer)
  const view = new DataView(buffer)
  view.setUint32(0, byteLength)
  view.setUint32(4, 0x58535f41) // XS_A
  view.setUint32(8, 12)
  view.setUint32(12, 0x56455253) // VERS
  bytes[16] = 1
  if (marker) {
    const pathSize = 9 + MOD_HOST_API_RESOURCE.length
    view.setUint32(20, byteLength - 20)
    view.setUint32(24, 0x52535243) // RSRC
    view.setUint32(28, pathSize)
    view.setUint32(32, 0x50415448) // PATH
    for (let index = 0; index < MOD_HOST_API_RESOURCE.length; index++) {
      bytes[36 + index] = MOD_HOST_API_RESOURCE.charCodeAt(index)
    }
    const dataOffset = 28 + pathSize
    view.setUint32(dataOffset, 8 + marker.length)
    view.setUint32(dataOffset + 4, 0x44415441) // DATA
    for (let index = 0; index < marker.length; index++) bytes[dataOffset + 8 + index] = marker.charCodeAt(index)
  }
  return buffer
}

export default Object.freeze({
  list: () => ['a-legacy.xsa', 'b-current.xsa'],
  read: (name: string, _maximumBytes: number) =>
    archive(name === 'b-current.xsa' ? STACKCHAN_HOST_API_VERSION : undefined),
  xsVersionRange: () => [1, 0, 1, 0] as const,
})
