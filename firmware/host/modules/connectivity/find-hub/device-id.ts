type DeviceIdPorts = {
  getMacAddress(): unknown
  sha256(input: Uint8Array): Uint8Array
  randomBytes(length: number): Uint8Array
  preference: {
    get(domain: string, key: string): unknown
    set(domain: string, key: string, value: string): void
  }
  domain: string
}

function uuid(bytes: Uint8Array): string {
  if (bytes.length < 16) throw new Error('Find Hub device ID requires 16 bytes')
  const value = bytes.slice(0, 16)
  value[6] = (value[6] & 0x0f) | 0x40
  value[8] = (value[8] & 0x3f) | 0x80
  const hex = Array.from(value, (byte) => byte.toString(16).padStart(2, '0')).join('')
  return [hex.slice(0, 8), hex.slice(8, 12), hex.slice(12, 16), hex.slice(16, 20), hex.slice(20)].join('-')
}

export function deriveFindHubDeviceId({
  getMacAddress,
  sha256,
  randomBytes,
  preference,
  domain,
}: DeviceIdPorts): string {
  let mac: unknown
  try {
    mac = getMacAddress()
  } catch {
    mac = undefined
  }
  const key = 'device-id-v1'
  if (typeof mac === 'string' && /^(?:[\da-f]{12}|[\da-f]{2}(?::[\da-f]{2}){5})$/i.test(mac)) {
    const normalized = mac.replaceAll(':', '').toLowerCase()
    if (normalized !== '000000000000' && normalized !== 'ffffffffffff') {
      const input = Uint8Array.from(`stackchan:find-hub:device-id:v1:${normalized}`, (character) =>
        character.charCodeAt(0),
      )
      const derived = uuid(sha256(input))
      if (preference.get(domain, key) !== derived) {
        try {
          preference.set(domain, key, derived)
        } catch {}
      }
      return derived
    }
  }
  const saved = preference.get(domain, key)
  if (typeof saved === 'string' && /^[\da-f]{8}-[\da-f]{4}-4[\da-f]{3}-[89ab][\da-f]{3}-[\da-f]{12}$/.test(saved))
    return saved
  const id = uuid(randomBytes(16))
  preference.set(domain, key, id)
  return id
}
