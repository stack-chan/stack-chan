import type { ModFeature, ModScope } from 'mod-kit'
import { type AsyncResult, ok, type Result } from 'stackchan-result'
import Timer from 'timer'
import type { ModOperationError } from '../../../modules/util/mod-operation-error.js'

const CAMERA_PREVIEW_DURATION_MS = 5000
const CAMERA_PREVIEW_STOP_DELAY_MS = 120
// Capture at the GC0308's native QQVGA size. The preview renderer scales this
// to 200x120; requesting 200 pixels wide selects the larger 240x176 mode and
// increases both the contiguous DMA requirement and frame overflow pressure.
const CAMERA_PREVIEW_CAPTURE_WIDTH = 160
const CAMERA_PREVIEW_CAPTURE_HEIGHT = 120

export type CameraPreviewImageType = 'rgb565be' | 'rgb565le'

export type CameraPreviewCapturedFrame = {
  close?(): void
}

export type CameraPreviewPreparedFrame = {
  width: number
  height: number
  imageType: string
}

type CameraPreviewOptions = { width: number; height: number; imageType: CameraPreviewImageType }

type CameraPreviewSession<TFrame> = {
  capture(options: CameraPreviewOptions): AsyncResult<TFrame | undefined, ModOperationError>
  close(): AsyncResult<void, ModOperationError>
}

export type CameraPreviewCameraPort<TFrame extends CameraPreviewCapturedFrame = CameraPreviewCapturedFrame> = {
  open(options: CameraPreviewOptions): AsyncResult<CameraPreviewSession<TFrame>, ModOperationError>
}

export type CameraPreviewTimerHandle = unknown

export type CameraPreviewTimer = Readonly<{
  set(callback: () => void, interval: number): CameraPreviewTimerHandle
  clear(handle: CameraPreviewTimerHandle): void
}>

export type CameraPreviewFeatureDeps<
  TFrame extends CameraPreviewCapturedFrame = CameraPreviewCapturedFrame,
  TPrepared extends CameraPreviewPreparedFrame = CameraPreviewPreparedFrame,
  TDialog = unknown,
> = Readonly<{
  camera?: CameraPreviewCameraPort<TFrame>
  captureImageType: CameraPreviewImageType
  prepareFrame(frame: TFrame): TPrepared
  createDialog(
    preview: TPrepared,
    options: {
      onRender: (mode: string) => void
      onDismiss: () => void
    },
  ): TDialog
  setMain(content: TDialog, options?: { onClose?: () => void }): () => void
  closeDrawer(): void
  showBalloon(text: string): void
  hideBalloon(): void
  hideBalloonLater(delayMs: number): void
  localize(key: string): string
  addDrawerButton(button: { key: string; label: string; icon: 'camera'; callback: () => Promise<void> }): void
  timer?: CameraPreviewTimer
  log?: (message: string) => void
}>

export type CameraPreviewFeatureError = {
  readonly feature: 'camera-preview'
  readonly reason: string
}

function errorMessage(error: unknown): string {
  if (error && typeof error === 'object' && 'message' in error) {
    return String((error as { message: unknown }).message)
  }
  return String(error)
}

export function installCameraPreviewFeature<
  TFrame extends CameraPreviewCapturedFrame,
  TPrepared extends CameraPreviewPreparedFrame,
  TDialog,
>(
  deps: CameraPreviewFeatureDeps<TFrame, TPrepared, TDialog>,
  scope: ModScope,
): Result<void, CameraPreviewFeatureError> {
  const { camera } = deps
  if (!camera) return ok(undefined)

  const timer: CameraPreviewTimer = deps.timer ?? {
    set: (callback, interval) => Timer.set(callback, interval),
    clear: (handle) => Timer.clear(handle as ReturnType<typeof Timer.set>),
  }
  const log = deps.log ?? ((message: string) => trace(message))

  let disposed = false
  let activePreview: Promise<void> | undefined
  let closePreviewScreen: (() => void) | undefined
  let cameraStopTimer: CameraPreviewTimerHandle | undefined
  let resolvePaintDelay: (() => void) | undefined

  const finishPaintDelay = (): void => {
    if (cameraStopTimer !== undefined) {
      timer.clear(cameraStopTimer)
      cameraStopTimer = undefined
    }
    const resolve = resolvePaintDelay
    resolvePaintDelay = undefined
    resolve?.()
  }

  const stopCameraAfterPreviewPaint = async (session: CameraPreviewSession<TFrame>): Promise<void> => {
    if (!disposed) {
      await new Promise<void>((resolve) => {
        resolvePaintDelay = resolve
        cameraStopTimer = timer.set(() => {
          cameraStopTimer = undefined
          finishPaintDelay()
        }, CAMERA_PREVIEW_STOP_DELAY_MS)
      })
    }
    try {
      log('[CameraPreview] camera stop begin\n')
      const closed = await session.close()
      if (closed.ok === false) throw new Error(closed.error.message)
      log('[CameraPreview] camera stop done\n')
    } catch (error) {
      log(`[CameraPreview] stop error ${errorMessage(error)}\n`)
    }
  }

  const runCameraPreview = async (): Promise<void> => {
    if (disposed) return
    let frame: TFrame | undefined
    let session: CameraPreviewSession<TFrame> | undefined
    try {
      deps.showBalloon('starting camera...')
      const options = {
        width: CAMERA_PREVIEW_CAPTURE_WIDTH,
        height: CAMERA_PREVIEW_CAPTURE_HEIGHT,
        imageType: deps.captureImageType,
      }
      const opened = await camera.open(options)
      if (opened.ok === false) throw new Error(opened.error.message)
      session = opened.value
      if (disposed) return
      const captured = await session.capture(options)
      if (captured.ok === false) throw new Error(captured.error.message)
      frame = captured.value
      if (disposed) return
      if (!frame) {
        log('[CameraPreview] capture returned no frame\n')
        deps.showBalloon('camera unavailable')
        return
      }
      const previewFrame = deps.prepareFrame(frame)
      let screenClosed = false
      let restoreTimer: CameraPreviewTimerHandle
      let closeScreen: (() => void) | undefined
      const dismiss = () => {
        if (disposed || screenClosed || !closeScreen) return
        closeScreen()
        deps.hideBalloon()
      }
      closeScreen = deps.setMain(
        deps.createDialog(previewFrame, {
          onRender: (mode) => {
            log(`[CameraPreview] render mode=${mode}\n`)
          },
          onDismiss: dismiss,
        }),
        {
          onClose() {
            screenClosed = true
            if (closePreviewScreen === closeScreen) closePreviewScreen = undefined
            if (restoreTimer !== undefined) timer.clear(restoreTimer)
          },
        },
      )
      log(
        `[CameraPreview] rendered ${previewFrame.width}x${previewFrame.height} ${previewFrame.imageType} via Piu Port\n`,
      )
      if (screenClosed) return
      if (disposed) {
        closeScreen()
        return
      }
      closePreviewScreen = closeScreen
      deps.closeDrawer()
      if (!screenClosed) restoreTimer = timer.set(dismiss, CAMERA_PREVIEW_DURATION_MS)
    } catch (error) {
      log(`[CameraPreview] error ${errorMessage(error)}\n`)
      if (!disposed) {
        try {
          deps.showBalloon('camera error')
        } catch (balloonError) {
          log(`[CameraPreview] error balloon failed ${errorMessage(balloonError)}\n`)
        }
      }
    } finally {
      try {
        if (frame) {
          log('[CameraPreview] frame close begin\n')
          frame.close?.()
          log('[CameraPreview] frame close done\n')
        }
      } catch (error) {
        log(`[CameraPreview] frame close error ${errorMessage(error)}\n`)
      } finally {
        if (session) await stopCameraAfterPreviewPaint(session)
      }
      if (!disposed) deps.hideBalloonLater(1200)
    }
  }

  deps.addDrawerButton({
    key: 'cameraPreview',
    label: deps.localize('drawer.camera'),
    icon: 'camera',
    async callback() {
      if (disposed || activePreview) return
      activePreview = Promise.resolve().then(runCameraPreview)
      try {
        await activePreview
      } finally {
        activePreview = undefined
      }
    },
  })

  scope.own(async () => {
    disposed = true
    try {
      closePreviewScreen?.()
    } finally {
      finishPaintDelay()
      await activePreview
    }
  })

  return ok(undefined)
}

export function createCameraPreviewFeature<
  TDeps,
  TFrame extends CameraPreviewCapturedFrame = CameraPreviewCapturedFrame,
  TPrepared extends CameraPreviewPreparedFrame = CameraPreviewPreparedFrame,
  TDialog = unknown,
>(
  selectDeps: (deps: TDeps) => CameraPreviewFeatureDeps<TFrame, TPrepared, TDialog>,
): ModFeature<TDeps, CameraPreviewFeatureError> {
  return (deps, scope) => installCameraPreviewFeature(selectDeps(deps), scope)
}
