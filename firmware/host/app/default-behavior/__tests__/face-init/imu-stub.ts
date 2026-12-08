export type MotionType = 'shake' | 'fallenForward' | 'fallenBackward' | 'fallenLeft' | 'fallenRight' | 'upsideDown'
export type IMUInputEvent = { type: MotionType; timestamp: number }
export default class IMU {
  onEvent?: (event: IMUInputEvent) => void
  subscribe(_listener: (event: IMUInputEvent) => void): () => void {
    return () => {}
  }
  start(): void {}
  stop(): void {}
  close(): void {}
}
