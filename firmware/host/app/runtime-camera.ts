import type { ModCameraFrame, RobotCamera } from 'camera'
import type { VoiceSignal } from 'stackchan/voice/contracts'
import { type AsyncResult, err, ok } from 'stackchan-result'
import type { CameraSession, ModCameraCapability, ModOperationError } from './capabilities.js'

function traceMessage(message: string): void {
  ;(globalThis as typeof globalThis & { trace?: (message: string) => void }).trace?.(message)
}

type ManagedTouchPanel = {
  start(): void
  stop(): void
}

export type RuntimeCameraConstructorParam = {
  camera?: RobotCamera
  touchPanel?: ManagedTouchPanel
}

export type RuntimeCameraCapability = ModCameraCapability & {
  openScoped(
    options: Parameters<RobotCamera['start']>[0],
    signal: VoiceSignal,
    releaseDevice?: boolean,
  ): ReturnType<ModCameraCapability['open']>
}

export class StackchanRuntimeCamera {
  #device?: RobotCamera
  #touchPanel?: ManagedTouchPanel
  #touchPanelPaused = false
  #session?: CameraSession
  #closing?: Promise<void>
  #cancelStart?: () => void
  #cancelingStart?: ReturnType<CameraSession['close']>
  readonly camera?: RuntimeCameraCapability

  constructor(params: RuntimeCameraConstructorParam, isContextClosed = () => false) {
    this.#device = params.camera
    this.#touchPanel = params.touchPanel
    const device = this.#device
    if (device && device.available !== false) {
      this.camera = {
        open: (options) => this.#open(device, isContextClosed, options),
        openScoped: (options, signal, releaseDevice) =>
          this.#open(device, isContextClosed, options, signal, releaseDevice),
      }
    }
  }

  async #open(
    device: RobotCamera,
    isContextClosed: () => boolean,
    options?: Parameters<RobotCamera['start']>[0],
    signal?: VoiceSignal,
    releaseDevice = false,
  ): AsyncResult<CameraSession, ModOperationError> {
    const closed = () => this.#closing !== undefined || isContextClosed() || signal?.aborted
    if (!closed() && this.#cancelingStart) await this.#cancelingStart
    if (closed()) return err({ code: 'context-closed', message: 'Stack-chan context is closed' })
    if (this.#session) return err({ code: 'camera-busy', message: 'Camera already has an open session' })

    let startCanceled = false
    let resolveCanceled!: () => void
    const canceled = new Promise<void>((resolve) => {
      resolveCanceled = resolve
    })
    const cancel = () => {
      if (startCanceled) return
      startCanceled = true
      resolveCanceled()
      this.#cancelingStart = Promise.resolve().then(() => session.close())
    }
    const started = Promise.resolve().then(async () => {
      if (startCanceled) return
      this.#pauseTouchPanel()
      traceMessage('[runtime-camera] start begin\n')
      await device.start(options, releaseDevice ? 'on-demand' : undefined)
      traceMessage('[runtime-camera] start done\n')
    })
    const startup = Promise.race([started, canceled]).finally(() => {
      signal?.removeEventListener('abort', cancel)
      this.#cancelStart = undefined
    })
    let closing: AsyncResult<void, ModOperationError> | undefined
    const captures = new Set<ReturnType<CameraSession['capture']>>()
    const session: CameraSession = {
      capture: (captureOptions) => {
        if (closing || closed()) {
          return Promise.resolve(err({ code: 'lifecycle-failed', message: 'Camera session is closed' }))
        }
        let capture: ReturnType<CameraSession['capture']> | undefined
        capture = (async (): ReturnType<CameraSession['capture']> => {
          await Promise.resolve()
          try {
            traceMessage('[runtime-camera] capture begin\n')
            const frame = await device.capture(captureOptions)
            traceMessage(`[runtime-camera] capture done frame=${frame ? 'yes' : 'no'}\n`)
            if (closing || closed()) {
              frame?.close?.()
              return err<ModOperationError>({ code: 'camera-failed', message: 'Camera session closed during capture' })
            }
            if (!frame) return ok(undefined)

            let released = false
            const release = () => {
              if (released) return
              released = true
              frame.close?.()
            }
            return ok<ModCameraFrame>({
              ...frame,
              ...(frame.close ? { close: release } : {}),
              [Symbol.dispose]: release,
            })
          } catch (cause) {
            return cameraFailure(cause)
          } finally {
            if (capture) captures.delete(capture)
          }
        })()
        captures.add(capture)
        return capture
      },
      close: () =>
        (closing ??= (async () => {
          try {
            if (!startCanceled || releaseDevice) {
              if (releaseDevice) await started.catch(() => {})
              else await startup
              await Promise.all([...captures])
            }
            traceMessage('[runtime-camera] stop begin\n')
            if (releaseDevice && device.close) await device.close()
            else await device.stop()
            traceMessage('[runtime-camera] stop camera done\n')
            return ok(undefined)
          } catch (cause) {
            return cameraFailure(cause)
          } finally {
            if (startCanceled) await startup.catch(() => {})
            this.#resumeTouchPanel()
            this.#session = undefined
            this.#cancelingStart = undefined
          }
        })()),
      async [Symbol.asyncDispose]() {
        const closed = await this.close()
        if (!closed.ok) throw Object.assign(new Error(closed.error.message), { code: closed.error.code })
      },
    }
    this.#session = session
    this.#cancelStart = cancel
    signal?.addEventListener('abort', cancel)
    try {
      await startup
    } catch (cause) {
      await session.close()
      return cameraFailure(cause)
    }
    if (closed()) {
      await session.close()
      return err({ code: 'context-closed', message: 'Stack-chan context is closed' })
    }
    return ok(session)
  }

  cancelPendingStart(): void {
    if (this.#cancelStart) void this.close().catch(() => {})
  }

  close(): Promise<void> {
    this.#closing ??= Promise.resolve().then(async () => {
      try {
        this.#cancelStart?.()
        const result = await this.#session?.close()
        if (result?.ok === false) throw new Error(result.error.message)
      } finally {
        await this.#device?.close?.()
        traceMessage('[runtime-camera] close done\n')
      }
    })
    return this.#closing
  }

  #pauseTouchPanel(): void {
    if (!this.#touchPanel || this.#touchPanelPaused) return
    this.#touchPanel.stop()
    this.#touchPanelPaused = true
  }

  #resumeTouchPanel(): void {
    if (!this.#touchPanel || !this.#touchPanelPaused) return
    this.#touchPanelPaused = false
    try {
      this.#touchPanel.start()
    } catch (error) {
      traceMessage(`[runtime-camera] touch panel restart error ${errorMessage(error)}\n`)
    }
  }
}

function errorMessage(error: unknown): string {
  if (error && typeof error === 'object' && 'message' in error) {
    return String((error as { message: unknown }).message)
  }
  return String(error)
}

function cameraFailure(cause: unknown) {
  return err<ModOperationError>({ code: 'camera-failed', message: errorMessage(cause) })
}
