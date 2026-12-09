export type CameraImageType = 'rgb565le' | 'rgb565be' | 'yuv422' | 'jpeg'

export type CameraFrame = {
  width: number
  height: number
  imageType: CameraImageType
  buffer: ArrayBuffer
  close?: () => void
}

export type ModCameraFrame = CameraFrame & Disposable

export type CameraCaptureOptions = {
  width?: number
  height?: number
  imageType?: CameraImageType
}

export interface RobotCamera {
  readonly available?: boolean
  start(options?: CameraCaptureOptions, mode?: 'on-demand'): Promise<void> | void
  stop(): Promise<void> | void
  close?(): Promise<void> | void
  capture(options?: CameraCaptureOptions): Promise<CameraFrame | undefined>
}
