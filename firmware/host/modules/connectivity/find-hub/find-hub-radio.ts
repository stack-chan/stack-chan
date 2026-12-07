export type Characteristic = { name: string; handle: number; notify?: number }

export type Advertising = {
  advertisingData: {
    flags: number
    serviceDataUUID16?: { uuid: ArrayBuffer; data: Uint8Array }
    txPowerLevel?: number
  }
  interval?: { min: number; max: number }
}

export type RadioEvents = {
  onReady(): void
  onConnected(event: { connection: number }): void
  onAuthenticated(): void
  onDisconnected(): void
  onCharacteristicRead(characteristic: Characteristic): ArrayBuffer | undefined
  onCharacteristicNotifyEnabled(characteristic: Characteristic): void
  onCharacteristicNotifyDisabled(characteristic: Characteristic): void
  onCharacteristicWriteRequest(characteristic: Characteristic, value: ArrayBuffer): ArrayBuffer | number
  onCharacteristicWritten(characteristic: Characteristic, value: ArrayBuffer): void
}

export type FindHubRadio = {
  readonly localAddress: ArrayBuffer
  readonly writeAuthorizationEnabled?: boolean
  securityParameters: { bonding: boolean; encryption: boolean; mitm: boolean }
  startAdvertising(options: Advertising): void
  startPrivateAdvertising?(options: Advertising, address: ArrayBuffer): void
  stopAdvertising(): void
  disconnect(): void
  notifyValue(characteristic: Characteristic, bytes: ArrayBuffer): void
  close(): void
}
