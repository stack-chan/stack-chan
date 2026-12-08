export type EphemeralId = { identifier: Uint8Array; flagMask: number }
export type FindHubCrypto = {
  sha256(input: Uint8Array): Uint8Array
  hmac(key: Uint8Array, input: Uint8Array): Uint8Array
  aesEncrypt(key: Uint8Array, input: Uint8Array): Uint8Array
  aesDecrypt(key: Uint8Array, input: Uint8Array): Uint8Array
  ecdh(privateKey: Uint8Array, publicKey: Uint8Array): Uint8Array
  eid(eik: Uint8Array, clock: number): EphemeralId
}
export type BeaconState = { eik: Uint8Array; protection: boolean; skipRingAuth: boolean }
export type PrivateAddress = { address: Uint8Array; addressSince: number }
export type RandomBytes = (length: number) => Uint8Array
export type FindHubPreference = {
  get(domain: string, key: string): unknown
  set(domain: string, key: string, value: string | number | boolean): void
  delete(domain: string, key: string): void
}
