import { act, fireEvent, render, screen } from '@testing-library/react'
import { createRef } from 'react'
import { beforeEach, describe, expect, it, vi } from 'vitest'

import { I18nProvider } from '@/app/i18n-provider'
import { useSimulatorEngine } from '@/features/simulator/use-simulator-engine'
import { buildJavaScriptMod, type ModBuildResult } from '@/services/mod-builder/mod-build-service'

import { type Draft, sample } from './model'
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
  vi.mocked(useSimulatorEngine).mockImplementation((nextOptions) => {
    options = nextOptions ?? {}
    return {
      viewportRef: createRef(),
      screenRef: createRef(),
      operation: { status: 'idle' },
      modState,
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
  function view(draft: Draft) {
    return (
      <I18nProvider>
        <ScenePreview draft={draft} onPosition={onPosition} onPlaying={onPlaying} disabled={false} />
      </I18nProvider>
    )
  }
  const { container, rerender } = render(view(sample))
  return {
    element: container.querySelector('[data-scene-preview]'),
    get options() {
      return options
    },
    onPosition,
    onPlaying,
    edit: () => rerender(view({ ...sample })),
    install: (name: string) => {
      modState = { result: { status: 'installed', name } }
      rerender(view(sample))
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
    await play()
    const installed = preview.options.initialMod
    expect(installed?.bytes).toBe(archive)
    expect(preview.options.persistence).toBe('session')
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
    preview.edit()
    expect(preview.element).toHaveAttribute('data-preview-status', 'idle')
    expect(preview.element).not.toHaveAttribute('data-preview-archive')
    expect(preview.onPosition).toHaveBeenLastCalledWith(0)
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
      expect(preview.onPosition).toHaveBeenLastCalledWith(0)
      act(() => preview.options.onTrace?.(runMarker(name) + ' finished'))
      expect(preview.element).toHaveAttribute('data-preview-status', 'idle')
    } finally {
      vi.useRealTimers()
    }
  })
})
