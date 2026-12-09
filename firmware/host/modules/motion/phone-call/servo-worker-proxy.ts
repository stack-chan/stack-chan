import { type M5StackChanServoDriverProps, PY32ServoPower } from 'm5stackchan-servo-driver'
import type { MotionCompletion, MotionDriver } from 'motion-controller'
import Worker from 'worker'

export type ServoCommand =
  | 'setTorque'
  | 'applyRotation'
  | 'getRotation'
  | 'readYaw'
  | 'readYawSpeed'
  | 'readPitch'
  | 'applyPitch'
  | 'acquireYawPWM'
  | 'prepareYawPWM'
  | 'restoreYawPWM'
  | 'writeYawPWM'

export type ServoRequest =
  | { kind: 'attach'; options: M5StackChanServoDriverProps }
  | { kind: 'request'; id: number; command: ServoCommand; args: unknown[] }
  | { kind: 'renew'; receivedAt: number }
  | { kind: 'power-result'; id: number; enabled: boolean }

export type ServoReply =
  | { kind: 'reply'; id: number; result?: unknown; error?: string }
  | { kind: 'power'; id: number; enabled: boolean }

export function createServoWorker(options: M5StackChanServoDriverProps = {}): MotionDriver {
  const power =
    options.servoPower?.type === 'none'
      ? undefined
      : new PY32ServoPower(options.servoPower?.pin ?? 0, options.servoPower?.address)
  const workerOptions = {
    static: 192 * 1024,
    chunk: { initial: 64 * 1024, incremental: 8192 },
    heap: { initial: 2048, incremental: 256 },
    stack: 1024,
    nativeStack: 16384,
    core: 1,
    priority: 21,
  }
  let worker: Worker | undefined
  let nextId = 0
  const pending = new Map<number, (reply: Extract<ServoReply, { kind: 'reply' }>) => void>()

  function request(
    command: ServoCommand,
    args: unknown[],
    complete: (reply: Extract<ServoReply, { kind: 'reply' }>) => void,
  ) {
    const id = ++nextId
    if (!worker) return complete({ kind: 'reply', id, error: 'Servo worker unavailable' })
    pending.set(id, complete)
    try {
      worker.postMessage({ kind: 'request', id, command, args } satisfies ServoRequest)
    } catch (error) {
      pending.delete(id)
      complete({ kind: 'reply', id, error: String(error) })
    }
  }

  function complete(command: ServoCommand, args: unknown[], done?: MotionCompletion) {
    request(command, args, (reply) => done?.(reply.error ? new Error(reply.error) : undefined))
  }

  function sample<T>(command: ServoCommand, done: (result: T) => void) {
    request(command, [], (reply) => done((reply.error ? { success: false, reason: reply.error } : reply.result) as T))
  }

  return {
    onAttached() {
      worker = new Worker('stackchan/servo-worker', workerOptions)
      worker.onmessage = (reply: ServoReply) => {
        if (reply.kind === 'reply') {
          const done = pending.get(reply.id)
          pending.delete(reply.id)
          done?.(reply)
        } else {
          let enabled = false
          try {
            enabled = power?.setEnabled(reply.enabled) ?? false
          } catch (error) {
            trace(`[servo-worker] power request failed: ${String(error)}\n`)
          }
          worker?.postMessage({ kind: 'power-result', id: reply.id, enabled } satisfies ServoRequest)
        }
      }
      power?.setEnabled(true)
      worker.postMessage({ kind: 'attach', options } satisfies ServoRequest)
    },
    onDetached() {
      const current = worker
      worker = undefined
      try {
        power?.setEnabled(false)
      } finally {
        current?.terminate()
        for (const [id, done] of pending) done({ kind: 'reply', id, error: 'Servo detached' })
        pending.clear()
      }
    },
    setTorque(value, done) {
      complete('setTorque', [value], done)
    },
    applyRotation(rotation, seconds, done) {
      complete('applyRotation', [rotation, seconds], done)
    },
    getRotation: (done) => sample('getRotation', done),
    readYaw: (done) => sample('readYaw', done),
    readYawSpeed: (done) => sample('readYawSpeed', done),
    readPitch: (done) => sample('readPitch', done),
    applyPitch(pitch, seconds, done) {
      complete('applyPitch', [pitch, seconds], done)
    },
    acquireYawPWM: (done) => complete('acquireYawPWM', [], done),
    prepareYawPWM: (done) => complete('prepareYawPWM', [], done),
    restoreYawPWM: (done) => complete('restoreYawPWM', [], done),
    writeYawPWM(velocity, done) {
      complete('writeYawPWM', [velocity], done)
    },
    renewYawPWM(receivedAt) {
      worker?.postMessage({ kind: 'renew', receivedAt } satisfies ServoRequest)
    },
  }
}
