import { useCallback, useEffect, useLayoutEffect, useRef, useState } from 'react'

import { useI18n } from '@/app/i18n-provider'
import { type OperationState } from '@/features/operations/operation-state'
import type { ScenePreviewFrame } from '@/features/scene-studio/model'
import { useLogBuffer } from '@/hooks/use-log-buffer'
import { toAppError } from '@/lib/errors/app-error'
import {
  type CameraStatus,
  type InstalledMod,
  type SimulatorGesture,
  type SimulatorModStorage,
  type SimulatorModResult,
  type SimulatorReady,
  type SimulatorStatusCode,
  SimulatorEngine,
} from '@/services/simulator/simulator-engine.mjs'
import { createMemoryModStorage, createModStorage } from '../../../simulator/mod-storage.mjs'

type ModState = {
  result: SimulatorModResult
  installedMod?: InstalledMod | null
}

type SimulatorEngineOptions = {
  initialMod?: {
    name: string
    bytes: Uint8Array
  }
  persistence?: 'persistent' | 'session'
  clearModFrame?: boolean
  sceneStudio?: { frame: ScenePreviewFrame | undefined; positionMs: number; neckMotion?: boolean }
  runtimeBaseUrl?: string
  onTrace?: (message: string) => void
  onReady?: (ready: SimulatorReady) => void
  onError?: (error: unknown) => void
}

const SIMULATOR_STATUS_MESSAGES: Record<SimulatorStatusCode, string> = {
  'wasm-loading': 'WASMを読み込み中',
  'wasm-load-failed': 'WASMを読み込めませんでした',
  'firmware-startup-failed': 'ファームウェアの起動に失敗しました',
  'firmware-ready-timeout': 'ファームウェアの起動準備がタイムアウトしました',
  'firmware-ready': '準備完了',
}

export function useSimulatorEngine({
  initialMod,
  persistence = 'persistent',
  clearModFrame = false,
  sceneStudio,
  runtimeBaseUrl = new URL('../simulator/', document.baseURI).href,
  onTrace,
  onReady,
  onError,
}: SimulatorEngineOptions = {}) {
  const { t } = useI18n()
  const viewportRef = useRef<HTMLCanvasElement>(null)
  const screenRef = useRef<HTMLCanvasElement>(null)
  const engineRef = useRef<SimulatorEngine | null>(null)
  const studioSession = persistence === 'session' && sceneStudio !== undefined
  const studioFrame = sceneStudio?.frame
  const studioPositionMs = sceneStudio?.positionMs ?? 0
  const studioNeckMotion = sceneStudio?.neckMotion ?? false
  const callbacksRef = useRef({ initialMod, onTrace, onReady, onError, t })
  const studioCursorRef = useRef({ frame: studioFrame, positionMs: studioPositionMs, neckMotion: studioNeckMotion })
  const [operation, setOperation] = useState<OperationState>({ status: 'idle' })
  const [modState, setModState] = useState<ModState>({ result: { status: 'empty' } })
  const [cameraStatus, setCameraStatus] = useState<CameraStatus>({ status: 'idle' })
  const { entries, append, clear } = useLogBuffer(120)

  useLayoutEffect(() => {
    const previousMod = callbacksRef.current.initialMod
    const modChanged = previousMod?.name !== initialMod?.name || previousMod?.bytes !== initialMod?.bytes
    if (clearModFrame && previousMod && modChanged) engineRef.current?.clearScreen()

    const previousCursor = studioCursorRef.current
    studioCursorRef.current = { frame: studioFrame, positionMs: studioPositionMs, neckMotion: studioNeckMotion }
    if (previousCursor.frame !== studioFrame || previousCursor.positionMs !== studioPositionMs) {
      if (studioSession && !modChanged) engineRef.current?.setSceneStudioFrame(studioFrame, studioPositionMs)
    }
    if (studioSession && !modChanged && previousCursor.neckMotion !== studioNeckMotion) {
      engineRef.current?.setSceneStudioFraming(studioNeckMotion)
    }
    callbacksRef.current = { initialMod, onTrace, onReady, onError, t }
  }, [
    clearModFrame,
    initialMod,
    onError,
    onReady,
    onTrace,
    studioFrame,
    studioNeckMotion,
    studioPositionMs,
    studioSession,
    t,
  ])

  useEffect(() => {
    const viewport = viewportRef.current
    const screen = screenRef.current
    if (!viewport || !screen) return
    let active = true
    const isActive = () => {
      const currentMod = callbacksRef.current.initialMod
      return active && currentMod?.name === initialMod?.name && currentMod?.bytes === initialMod?.bytes
    }
    const reportStartError = (error: unknown) => {
      if (!isActive()) return
      setOperation({ status: 'error', error: toAppError(error, 'simulator.start') })
      callbacksRef.current.onError?.(error)
    }
    const modStorage = (
      persistence === 'session' ? createMemoryModStorage() : createModStorage()
    ) as SimulatorModStorage
    const options: ConstructorParameters<typeof SimulatorEngine>[0] = {
      viewport,
      screen,
      modStorage,
      runtimeBaseUrl,
      sceneStudio: studioSession,
      onStatus: (status) => {
        if (!isActive()) return
        const message = callbacksRef.current.t(SIMULATOR_STATUS_MESSAGES[status.code])
        if (status.status === 'pending') {
          setOperation({ status: 'pending', message })
        } else if (status.status === 'success') {
          setOperation({ status: 'success', result: undefined, message })
        } else {
          setOperation({ status: 'error', error: toAppError(message, 'simulator') })
        }
      },
      onTrace: (message) => {
        if (!isActive()) return
        append(message, message.startsWith('[err]') ? 'error' : 'trace', 'simulator')
        callbacksRef.current.onTrace?.(message)
      },
      onModStatus: (result, installedMod) => {
        if (isActive()) setModState({ result, installedMod })
      },
      onCameraStatus: (status) => {
        if (isActive()) setCameraStatus(status)
      },
      onReady: (ready) => {
        if (isActive()) callbacksRef.current.onReady?.(ready)
      },
      onError: (error) => {
        if (isActive()) callbacksRef.current.onError?.(error)
      },
    }
    let engine: SimulatorEngine
    try {
      engine = new SimulatorEngine(options)
    } catch (error) {
      reportStartError(error)
      return
    }
    engineRef.current = engine
    if (studioSession) {
      const { frame, positionMs, neckMotion } = studioCursorRef.current
      engine.setSceneStudioFraming(neckMotion)
      engine.setSceneStudioFrame(frame, positionMs)
    }
    void (async () => {
      if (initialMod) await modStorage.saveInstalledMod(initialMod)
      if (isActive()) await engine.start()
    })().catch(reportStartError)
    return () => {
      active = false
      if (engineRef.current === engine) engineRef.current = null
      engine.dispose()
    }
  }, [append, initialMod?.bytes, initialMod?.name, persistence, runtimeBaseUrl, studioSession])

  const run = useCallback(async (action: (engine: SimulatorEngine) => Promise<void>) => {
    const engine = engineRef.current
    if (!engine) return
    try {
      await action(engine)
    } catch (error) {
      setOperation({ status: 'error', error: toAppError(error, 'simulator.action') })
    }
  }, [])

  return {
    viewportRef,
    screenRef,
    operation,
    modState,
    cameraStatus,
    logs: entries,
    clearLogs: clear,
    installMod: (file: File) => run((engine) => engine.installMod(file)),
    restart: () => run((engine) => engine.restart()),
    clearMod: () => run((engine) => engine.clearMod()),
    connectCamera: () => run((engine) => engine.connectCamera()),
    pushButton: (name: 'a' | 'b' | 'c') => engineRef.current?.pushButton(name),
    pushGesture: (name: SimulatorGesture) => engineRef.current?.pushGesture(name),
  }
}
