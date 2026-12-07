import type { AsyncResult, Result } from 'stackchan-result'
import type { ModOperationError } from '../../util/mod-operation-error.js'

export type FindHubRadioState =
  | 'off'
  | 'starting'
  | 'local-test'
  | 'discoverable'
  | 'waiting-owner'
  | 'beaconing'
  | 'connected'
  | 'fault'
export type FindHubRingSource = 'none' | 'beacon' | 'dult' | 'motion' | 'local'
export type FindHubSnapshot = Readonly<{
  deviceId: string
  radioState: FindHubRadioState
  registered: boolean
  provisioned: boolean
  separated: boolean
  ownerRecordLocked: boolean
  cryptoSelfTestPassed: boolean
  ringing: FindHubRingSource
  identifyActive: boolean
  recoveryActive: boolean
  statusText: string
}>
export type FindHubOpenOptions = Readonly<{ autoResume?: boolean }>
export type FindHubSession = Readonly<{
  readonly deviceId: string
  getSnapshot(): FindHubSnapshot
  subscribe(listener: (snapshot: FindHubSnapshot) => void): () => void
  enableRadio(): Result<FindHubSnapshot, ModOperationError>
  disableRadio(): Result<FindHubSnapshot, ModOperationError>
  allowIdentify(): Result<FindHubSnapshot, ModOperationError>
  allowKeyRecovery(): Result<FindHubSnapshot, ModOperationError>
  eraseOwner(): Result<FindHubSnapshot, ModOperationError>
  stopSound(): Result<FindHubSnapshot, ModOperationError>
  close(): Result<void, ModOperationError>
  [Symbol.dispose](): void
}>
export type FindHubHostPorts = Readonly<{
  startTone?: (hz: number, durationMs: number) => Promise<void>
  sampleAccelerometer?: () => { x: number; y: number; z: number } | undefined
  motionReady?: () => boolean
}>
export type FindHubCapability = Readonly<{
  readonly deviceId: string
  open(options?: FindHubOpenOptions, hostPorts?: FindHubHostPorts): AsyncResult<FindHubSession, ModOperationError>
}>
export type ModFindHubCapability = Readonly<{
  readonly deviceId: string
  open(options?: FindHubOpenOptions): AsyncResult<FindHubSession, ModOperationError>
}>
