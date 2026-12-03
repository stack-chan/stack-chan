export const STACKCHAN_HOST_API_VERSION: number
export const EXACT_MOD_HOST_API_VERSION: number
export const MOD_HOST_API_RESOURCE: string
export function decodeModHostApiVersion(bytes: Uint8Array): number | undefined
export function isModHostApiCompatible(host: number, archive: number | undefined): boolean
