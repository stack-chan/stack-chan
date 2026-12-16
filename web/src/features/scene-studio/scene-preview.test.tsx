import { act, fireEvent, render, screen } from '@testing-library/react'
import { createRef, useSyncExternalStore } from 'react'
import { beforeEach, describe, expect, it, vi } from 'vitest'

import { I18nProvider } from '@/app/i18n-provider'
import { useSimulatorEngine } from '@/features/simulator/use-simulator-engine'
import { buildJavaScriptMod, type ModBuildResult } from '@/services/mod-builder/mod-build-service'

import { type Draft, indexTimeline, previewMod, sample } from './model'
import { ScenePreview, type ScenePreviewController } from './scene-preview'
import { createScenePlayback } from './use-scene-playback'

vi.mock('@/features/simulator/use-simulator-engine', () => ({ useSimulatorEngine: vi.fn() }))
vi.mock('@/services/mod-builder/mod-build-service', () => ({ buildJavaScriptMod: vi.fn() }))

type Simulator = ReturnType<typeof useSimulatorEngine>
type SimulatorOptions = NonNullable<Parameters<typeof useSimulatorEngine>[0]>

const archive = new Uint8Array([0, 0, 0, 8, 0x58, 0x53, 0x5f, 0x41])
const buildResult: ModBuildResult = { archive, xsVersion: [1, 0], elapsedMs: 100 }

function openPreview(preparedDraft?: Draft | null) {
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
  const playback = createScenePlayback()
  const controllerRef = createRef<ScenePreviewController>()
  let draft: Draft = sample
  function cursorAt(positionMs: number) {
    return { positionMs, frame: indexTimeline(draft).at(positionMs).frame }
  }
  let cursor = cursorAt(0)
  function commitForPlay() {
    if (!preparedDraft) return null
    draft = preparedDraft
    cursor = cursorAt(draft.cues[0].atMs)
    rerender(view())
    return draft
  }
  function view() {
    return (
      <I18nProvider>
        <ScenePreview
          draft={draft}
          cursor={cursor}
          playback={playback}
          disabled={false}
          onPreparePlay={preparedDraft !== undefined ? commitForPlay : undefined}
          controllerRef={controllerRef}
        />
      </I18nProvider>
    )
  }
  const { container, rerender } = render(view())
  return {
    element: container.querySelector('[data-scene-preview]'),
    get controller() {
      const controller = controllerRef.current
      if (!controller) throw new Error('Scene preview is not mounted')
      return controller
    },
    get options() {
      return options
    },
    playback,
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
    expect(preview.controller.getStatus()).toMatchObject({ phase: 'loading', canPlay: false, canStop: true })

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
    expect(preview.controller.getStatus()).toMatchObject({ phase: 'playing', archiveName: name })
    expect(preview.playback.getSnapshot()).toMatchObject({ playing: true })
    act(() => preview.options.onTrace?.('[scene-studio:older] finished'))
    expect(preview.element).toHaveAttribute('data-preview-status', 'playing')

    act(() => preview.options.onTrace?.(marker + ' started' + marker + ' finished'))
    expect(preview.element).toHaveAttribute('data-preview-status', 'finished')
    expect(preview.controller.getStatus()).toMatchObject({ phase: 'finished', canPlay: true, canStop: false })
    expect(preview.playback.getSnapshot()).toMatchObject({ positionMs: sample.durationMs })
    expect(preview.playback.getSnapshot()).toMatchObject({ playing: false })
    expect(preview.options.sceneStudio?.frame).toBeUndefined()

    preview.seek(2000)
    expect(preview.element).toHaveAttribute('data-preview-status', 'idle')
    expect(preview.element).not.toHaveAttribute('data-preview-archive')
    expect(preview.options.initialMod).toBe(installed)
    expect(preview.options.sceneStudio?.frame).toMatchObject({ effect: 'thinking', effectStartedMs: 2000 })
    expect(preview.playback.getSnapshot()).toMatchObject({ positionMs: null })
    preview.edit()
    expect(preview.element).toHaveAttribute('data-preview-status', 'idle')
    expect(preview.element).not.toHaveAttribute('data-preview-archive')
    expect(preview.playback.getSnapshot()).toMatchObject({ positionMs: null })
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
    expect(preview.playback.getSnapshot()).toEqual({ positionMs: null, playing: false })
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

  it('shares transport guards with the controls and cancels a build before React renders', async () => {
    let completeBuild!: (result: ModBuildResult) => void
    vi.mocked(buildJavaScriptMod).mockReturnValueOnce(new Promise((resolve) => (completeBuild = resolve)))
    const preview = openPreview()

    act(() => {
      const controller = preview.controller
      expect(controller.stop()).toBe(false)
      expect(controller.play()).toBe(true)
      expect(controller.getStatus()).toMatchObject({ phase: 'building', canPlay: false, canStop: true })
      expect(controller.play()).toBe(false)
      expect(controller.stop()).toBe(true)
      expect(controller.getStatus()).toMatchObject({ phase: 'idle', canPlay: true, canStop: false })
    })

    expect(vi.mocked(buildJavaScriptMod).mock.calls[0][0].signal?.aborted).toBe(true)
    await act(async () => completeBuild(buildResult))
    expect(preview.element).toHaveAttribute('data-preview-status', 'idle')
    expect(preview.options.initialMod).toBeUndefined()
    expect(buildJavaScriptMod).toHaveBeenCalledTimes(1)
  })

  it.each(['draft', 'cursor'] as const)(
    'invalidates completed playback on a %s update before React renders',
    async (kind) => {
      const preview = openPreview()
      await play()
      const installed = preview.options.initialMod
      const name = installed?.name ?? ''
      const marker = runMarker(name)
      preview.install(name)
      act(() => preview.options.onTrace?.(marker + ' started' + marker + ' finished'))
      expect(preview.controller.getStatus()).toMatchObject({ phase: 'finished', archiveName: name })

      act(() => {
        preview.controller.invalidate(kind)
        expect(preview.controller.getStatus()).toMatchObject({ phase: 'idle', archiveName: undefined })
        expect(preview.playback.getSnapshot()).toEqual({ positionMs: null, playing: false })
      })

      expect(preview.element).not.toHaveAttribute('data-preview-archive')
      expect(preview.options.initialMod).toBe(installed)
      expect(preview.options.sceneStudio?.frame).toBeDefined()
      expect(buildJavaScriptMod).toHaveBeenCalledTimes(1)
    }
  )

  it('builds the committed pending draft and keeps that run through the edit commit', async () => {
    const edited: Draft = { ...sample, durationMs: 7000, cues: sample.cues.slice(1) }
    const preview = openPreview(edited)
    await play()
    const build = vi.mocked(buildJavaScriptMod).mock.calls[0][0]
    const name = preview.options.initialMod?.name ?? ''
    const token = name.replace(/^scene-studio-|\.xsa$/g, '')
    expect(build.source).toBe(previewMod(edited, token))
    expect(build.signal?.aborted).toBe(false)
    preview.install(name)
    act(() => preview.options.onTrace?.(runMarker(name) + ' started'))
    expect(preview.element).toHaveAttribute('data-preview-status', 'playing')
    preview.seek(2000)
    expect(build.signal?.aborted).toBe(true)
  })

  it('keeps a prepared run when the editor only normalizes the time at the same key', async () => {
    const preview = openPreview(sample)
    await play()
    const build = vi.mocked(buildJavaScriptMod).mock.calls[0][0]
    expect(build.signal?.aborted).toBe(false)
    expect(preview.element).toHaveAttribute('data-preview-status', 'loading')
    preview.seek(2000)
    expect(build.signal?.aborted).toBe(true)
  })

  it('publishes the clock only after Host playback starts and stops ticking on release', async () => {
    vi.useFakeTimers()
    try {
      const preview = openPreview()
      await play()
      expect(preview.playback.getSnapshot()).toEqual({ positionMs: null, playing: false })
      const name = preview.options.initialMod?.name ?? ''
      preview.install(name)
      act(() => preview.options.onTrace?.(runMarker(name) + ' started'))
      act(() => vi.advanceTimersToNextFrame())
      expect(preview.playback.getSnapshot().positionMs).toBeGreaterThan(0)
      act(() => preview.options.onTrace?.(runMarker(name) + ' finished'))
      act(() => vi.advanceTimersToNextFrame())
      expect(preview.playback.getSnapshot()).toEqual({ positionMs: sample.durationMs, playing: false })
    } finally {
      vi.useRealTimers()
    }
  })

  it('keeps an invalid pending edit from starting a build', async () => {
    const preview = openPreview(null)
    await play()
    expect(buildJavaScriptMod).not.toHaveBeenCalled()
    expect(preview.element).toHaveAttribute('data-preview-status', 'idle')
  })

  it('offers a retry when the current MOD never starts', async () => {
    vi.useFakeTimers()
    try {
      const preview = openPreview()
      await play()
      preview.install(preview.options.initialMod?.name ?? '')
      act(() => vi.advanceTimersByTime(30_001))
      expect(screen.getByRole('alert')).toHaveTextContent('MOD の実行開始を確認できませんでした。')
      expect(preview.controller.getStatus()).toMatchObject({
        phase: 'error',
        error: 'MOD の実行開始を確認できませんでした。',
        canPlay: true,
        canStop: false,
      })
      expect(preview.options.initialMod).toBeUndefined()

      act(() => {
        preview.controller.invalidate('draft')
        expect(preview.controller.getStatus()).toMatchObject({ phase: 'idle', error: undefined })
      })
      await play()
      const name = preview.options.initialMod?.name ?? ''
      preview.install(name)
      act(() => preview.options.onTrace?.(runMarker(name) + ' started'))
      expect(preview.element).toHaveAttribute('data-preview-status', 'playing')
      fireEvent.click(screen.getByRole('button', { name: '停止' }))
      expect(preview.options.initialMod).toBeUndefined()
      expect(preview.element).toHaveAttribute('data-preview-status', 'idle')
      expect(preview.playback.getSnapshot()).toMatchObject({ positionMs: null })
      act(() => preview.options.onTrace?.(runMarker(name) + ' finished'))
      expect(preview.element).toHaveAttribute('data-preview-status', 'idle')
    } finally {
      vi.useRealTimers()
    }
  })
})
