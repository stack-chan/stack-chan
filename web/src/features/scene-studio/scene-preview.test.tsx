import { act, fireEvent, render, screen } from '@testing-library/react'
import { createRef, useSyncExternalStore } from 'react'
import { beforeEach, describe, expect, it, vi } from 'vitest'

import { I18nProvider } from '@/app/i18n-provider'
import { useSimulatorEngine } from '@/features/simulator/use-simulator-engine'
import { buildJavaScriptMod, type ModBuildResult } from '@/services/mod-builder/mod-build-service'

import { type Draft, indexTimeline, sample } from './model'
import { ScenePreview } from './scene-preview'

vi.mock('@/features/simulator/use-simulator-engine', () => ({ useSimulatorEngine: vi.fn() }))
vi.mock('@/services/mod-builder/mod-build-service', () => ({ buildJavaScriptMod: vi.fn() }))

type Simulator = ReturnType<typeof useSimulatorEngine>
type SimulatorOptions = NonNullable<Parameters<typeof useSimulatorEngine>[0]>

const archive = new Uint8Array([0, 0, 0, 8, 0x58, 0x53, 0x5f, 0x41])
const buildResult: ModBuildResult = { archive, xsVersion: [1, 0], elapsedMs: 100 }

function openPreview() {
  let options: SimulatorOptions = {}
  let modState: Simulator['modState'] = { result: { status: 'empty' } }
  const listeners = new Set<() => void>()
  const subscribe = (listener: () => void) => {
    listeners.add(listener)
    return () => listeners.delete(listener)
  }
  const getModState = () => modState
  vi.mocked(useSimulatorEngine).mockImplementation((nextOptions) => {
    options = nextOptions ?? {}
    return {
      viewportRef: createRef(),
      screenRef: createRef(),
      operation: { status: 'idle' },
      modState: useSyncExternalStore(subscribe, getModState),
      cameraStatus: { status: 'idle' },
      logs: [],
      clearLogs: vi.fn(),
      installMod: vi.fn(async () => {}),
      restart: vi.fn(async () => {}),
      clearMod: vi.fn(async () => {}),
      connectCamera: vi.fn(async () => {}),
      pushButton: vi.fn(),
      pushGesture: vi.fn(),
    }
  })
  const onPosition = vi.fn()
  const onPlaying = vi.fn()
  let draft: Draft = sample
  function cursorAt(positionMs: number) {
    return { positionMs, frame: indexTimeline(draft).at(positionMs).frame }
  }
  let cursor = cursorAt(0)
  function view() {
    return (
      <I18nProvider>
        <ScenePreview draft={draft} cursor={cursor} onPosition={onPosition} onPlaying={onPlaying} disabled={false} />
      </I18nProvider>
    )
  }
  const { container, rerender } = render(view())
  return {
    element: container.querySelector('[data-scene-preview]'),
    get options() {
      return options
    },
    onPosition,
    onPlaying,
    edit: () => {
      draft = { ...draft }
      cursor = cursorAt(cursor.positionMs)
      rerender(view())
    },
    seek: (positionMs: number) => {
      cursor = cursorAt(positionMs)
      rerender(view())
    },
    install: (name: string) => {
      act(() => {
        modState = { result: { status: 'installed', name } }
        listeners.forEach((listener) => listener())
      })
    },
  }
}

async function play() {
  await act(async () => fireEvent.click(screen.getByRole('button', { name: 'ビルドして再生' })))
}

function runMarker(archiveName: string) {
  return '[scene-studio:' + archiveName.replace(/^scene-studio-|\.xsa$/g, '') + ']'
}

describe('Scene Studio WASM preview', () => {
  beforeEach(() => {
    vi.mocked(buildJavaScriptMod).mockReset().mockResolvedValue(buildResult)
  })

  it('requires both the matching installed archive and its execution trace, then waits for actual release', async () => {
    const preview = openPreview()
    expect(preview.options.sceneStudio).toMatchObject({ positionMs: 0, frame: { object: { width: 92 } } })
    preview.seek(2000)
    expect(preview.options.sceneStudio).toMatchObject({
      positionMs: 2000,
      frame: { effect: 'thinking', effectStartedMs: 2000 },
    })
    expect(buildJavaScriptMod).not.toHaveBeenCalled()
    await play()
    const installed = preview.options.initialMod
    expect(installed?.bytes).toBe(archive)
    expect(preview.options.persistence).toBe('session')
    expect(preview.options.sceneStudio?.frame).toBeUndefined()
    expect(preview.element).toHaveAttribute('data-preview-status', 'loading')

    const name = installed?.name ?? ''
    const marker = runMarker(name)
    preview.install('older.xsa')
    act(() => preview.options.onTrace?.('[scene-studio:older] started'))
    expect(preview.element).toHaveAttribute('data-preview-status', 'loading')
    act(() => preview.options.onTrace?.('[main] app behaviors ready' + marker + ' started'))
    expect(preview.element).toHaveAttribute('data-preview-status', 'loading')

    preview.install(name)
    expect(preview.element).toHaveAttribute('data-preview-status', 'playing')
    expect(preview.element).toHaveAttribute('data-preview-archive', name)
    expect(preview.onPlaying).toHaveBeenLastCalledWith(true)
    act(() => preview.options.onTrace?.('[scene-studio:older] finished'))
    expect(preview.element).toHaveAttribute('data-preview-status', 'playing')

    act(() => preview.options.onTrace?.(marker + ' started' + marker + ' finished'))
    expect(preview.element).toHaveAttribute('data-preview-status', 'finished')
    expect(preview.onPosition).toHaveBeenLastCalledWith(sample.durationMs)
    expect(preview.onPlaying).toHaveBeenLastCalledWith(false)
    expect(preview.options.sceneStudio?.frame).toBeUndefined()

    preview.seek(2000)
    expect(preview.element).toHaveAttribute('data-preview-status', 'idle')
    expect(preview.options.initialMod).toBe(installed)
    expect(preview.options.sceneStudio?.frame).toMatchObject({ effect: 'thinking', effectStartedMs: 2000 })
    expect(preview.onPosition).toHaveBeenLastCalledWith(null)
    preview.edit()
    expect(preview.element).toHaveAttribute('data-preview-status', 'idle')
    expect(preview.element).not.toHaveAttribute('data-preview-archive')
    expect(preview.onPosition).toHaveBeenLastCalledWith(null)
    expect(buildJavaScriptMod).toHaveBeenCalledTimes(1)
  })

  it('interrupts active MOD playback on seek and restores the requested pose', async () => {
    const preview = openPreview()
    await play()
    const name = preview.options.initialMod?.name ?? ''
    preview.install(name)
    act(() => preview.options.onTrace?.(runMarker(name) + ' started'))
    expect(preview.element).toHaveAttribute('data-preview-status', 'playing')

    preview.seek(2250)
    expect(preview.options.initialMod).toBeUndefined()
    expect(preview.options.sceneStudio).toMatchObject({
      positionMs: 2250,
      frame: { effect: 'thinking', effectStartedMs: 2000 },
    })
    expect(preview.onPlaying).toHaveBeenLastCalledWith(false)
    act(() => preview.options.onTrace?.(runMarker(name) + ' finished'))
    expect(preview.element).toHaveAttribute('data-preview-status', 'idle')
    expect(buildJavaScriptMod).toHaveBeenCalledTimes(1)
  })

  it('reports an idle Host scrub failure and accepts a new cursor position without building', () => {
    const preview = openPreview()
    act(() => preview.options.onTrace?.('[scene-studio] scrub failed: output-failed'))
    const alert = screen.getByRole('alert')
    expect(alert).toHaveTextContent('目盛りを動かしてもう一度試してください。')
    expect(alert).toHaveTextContent('output-failed')
    expect(preview.element).toHaveAttribute('data-preview-status', 'error')

    preview.seek(2000)
    expect(screen.queryByRole('alert')).toBeNull()
    expect(preview.element).toHaveAttribute('data-preview-status', 'idle')
    expect(buildJavaScriptMod).not.toHaveBeenCalled()
  })

  it('shows how to recover from an incompatible simulator WASM build', () => {
    const preview = openPreview()
    act(() => {
      preview.options.onError?.(
        new Error('Scene Studio に対応したシミュレーターが必要です。WASM のビルド成果物を更新してください。')
      )
    })
    expect(screen.getByRole('alert')).toHaveTextContent('WASM のビルド成果物を更新してください。')
    expect(screen.getByRole('button', { name: 'ビルドして再生' })).toBeEnabled()
  })

  it('cancels a superseded build and discards its late completion after a committed edit', async () => {
    let completeBuild!: (result: ModBuildResult) => void
    vi.mocked(buildJavaScriptMod).mockReturnValueOnce(new Promise((resolve) => (completeBuild = resolve)))
    const preview = openPreview()
    await play()
    expect(preview.element).toHaveAttribute('data-preview-status', 'building')
    const signal = vi.mocked(buildJavaScriptMod).mock.calls[0][0].signal
    preview.edit()
    expect(signal?.aborted).toBe(true)

    await act(async () => completeBuild(buildResult))
    expect(preview.element).toHaveAttribute('data-preview-status', 'idle')
    expect(preview.options.initialMod).toBeUndefined()
    expect(buildJavaScriptMod).toHaveBeenCalledTimes(1)
  })

  it('offers a retry when the current MOD never starts', async () => {
    vi.useFakeTimers()
    try {
      const preview = openPreview()
      await play()
      preview.install(preview.options.initialMod?.name ?? '')
      act(() => vi.advanceTimersByTime(30_001))
      expect(screen.getByRole('alert')).toHaveTextContent('MOD の実行開始を確認できませんでした。')
      expect(preview.options.initialMod).toBeUndefined()

      await play()
      const name = preview.options.initialMod?.name ?? ''
      preview.install(name)
      act(() => preview.options.onTrace?.(runMarker(name) + ' started'))
      expect(preview.element).toHaveAttribute('data-preview-status', 'playing')
      fireEvent.click(screen.getByRole('button', { name: '停止' }))
      expect(preview.options.initialMod).toBeUndefined()
      expect(preview.element).toHaveAttribute('data-preview-status', 'idle')
      expect(preview.onPosition).toHaveBeenLastCalledWith(null)
      act(() => preview.options.onTrace?.(runMarker(name) + ' finished'))
      expect(preview.element).toHaveAttribute('data-preview-status', 'idle')
    } finally {
      vi.useRealTimers()
    }
  })
})
