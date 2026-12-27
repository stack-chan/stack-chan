import Net from 'net'
import { getNetworkConnection } from 'network-manager'
import { NetworkConnectionState } from 'network-state'

export function networkReady() {
  return getNetworkConnection()?.state === NetworkConnectionState.CONNECTED
}

// Like the Linux SDK, offer the existing connection without asking for credentials.
// secure describes the pairing prompt, not the access point's security.
export function currentNetworks() {
  if (!networkReady()) return []
  let ssid
  try {
    ssid = Net.get('SSID')
  } catch {}
  return [{ ssid: ssid || 'Use current connection', rssi: -40, secure: false }]
}
