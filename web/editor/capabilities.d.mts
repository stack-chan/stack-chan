export const CAPABILITIES: Readonly<{
  FACE: 'face'
  SCENE: 'scene'
  CAMERA: 'camera'
  SPEECH: 'audio.speech'
  SINGING: 'audio.singing'
  TONE: 'audio.tone'
  MEDIA: 'audio.media'
  VOLUME: 'audio.volume'
  MOTION: 'motion'
  LIGHTING: 'lighting'
  BUTTONS: 'input.buttons'
  IMU: 'input.imu'
  HEAD_TOUCH: 'input.headTouch'
  DRAWER: 'ui.drawer'
  APPROVAL: 'ui.approval'
  NETWORK: 'connectivity.network'
  LOCAL_PEER: 'connectivity.localPeer'
  USB_AUDIO: 'audio.usb'
  REMOTE_CONVERSATION: 'conversation.remote'
}>

export type Capability = (typeof CAPABILITIES)[keyof typeof CAPABILITIES]
export const CAPABILITY_HOST_API_VERSIONS: Readonly<Partial<Record<Capability, number>>>
export const DEFAULT_IMU_MOTION: 'shake'

export type DeviceProfile = {
  label: string
  status: 'supported' | 'experimental'
  deviceInstall: boolean
  xsArchiveVersion: readonly number[] | null
  xsArchiveVersionRange: readonly [number, number, number, number] | null
  firmwareVersionPrefixes: readonly string[]
  chipPatterns: readonly string[]
  entrypoints: readonly ('mod' | 'miniapp')[]
  imuMotions?: readonly string[]
  capabilities: readonly Capability[]
}

export const DEVICE_PROFILES: Readonly<Record<'m5stackchan-cores3' | 'simulator' | 'portable', DeviceProfile>>

export const BLOCK_CAPABILITIES: Readonly<Record<string, readonly Capability[]>>

export type DeploymentCompatibilityOptions = {
  chip?: string
  xsVersion?: readonly number[] | null
  firmwareVersion?: string
  hostApiVersion?: number
  entrypoints?: readonly ('mod' | 'miniapp')[]
  requirements?: readonly string[]
  requireFirmware?: boolean
  requireArchive?: boolean
}

export type DeploymentDiagnostic = {
  code: string
  message: string
}

export type DeploymentCompatibility = {
  compatible: boolean
  profile: DeviceProfile
  diagnostics: DeploymentDiagnostic[]
}

export function profileFor(target: string): DeviceProfile
export function requirementsForBlockTypes(blockTypes: readonly string[]): Capability[]
export function unsupportedRequirements(target: string, requirements: readonly Capability[]): Capability[]
export function toolboxForTarget<T>(toolbox: T, target: string): T
export function inspectDeploymentCompatibility(
  target: string,
  options?: DeploymentCompatibilityOptions
): DeploymentCompatibility
