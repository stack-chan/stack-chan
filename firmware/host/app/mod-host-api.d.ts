export const STACKCHAN_HOST_API_VERSION: number
export const EXACT_MOD_HOST_API_VERSION: number
export const MOD_HOST_API_RESOURCE: string
export function decodeModHostApiVersion(bytes: Uint8Array): number | undefined
export function isModHostApiCompatible(host: number, archive: number | undefined): boolean
export type ArchiveModHostApi = { status: 'declared'; version: number } | { status: 'legacy' | 'invalid' }
export function archiveModHostApiVersion(bytes: Uint8Array): ArchiveModHostApi
export function checkModHostApi(
  bytes: Uint8Array,
  hostApiVersion: number,
): {
  compatible: boolean
  archive: ArchiveModHostApi
}
