import { render, screen } from '@testing-library/react'
import { beforeEach, describe, expect, it, vi } from 'vitest'

import { I18nProvider } from '@/app/i18n-provider'

import { useSimulatorEngine } from './use-simulator-engine'

const engine = vi.hoisted(() => ({
  construct: vi.fn(),
  start: vi.fn(async () => {}),
  dispose: vi.fn(),
  setSceneStudioFrame: vi.fn(),
  setSceneStudioFraming: vi.fn(),
}))

vi.mock('@/services/simulator/simulator-engine.mjs', () => ({
  SimulatorEngine: class {
    constructor(options: unknown) {
      engine.construct(options)
    }
    start = engine.start
    dispose = engine.dispose
    setSceneStudioFrame = engine.setSceneStudioFrame
    setSceneStudioFraming = engine.setSceneStudioFraming
  },
}))

describe('useSimulatorEngine', () => {
  beforeEach(() => vi.clearAllMocks())

  it('reports WebGL construction failure and allows the next archive to bootstrap a fresh engine', async () => {
    const error = new Error('Error creating WebGL context.')
    engine.construct.mockImplementationOnce(() => {
      throw error
    })
    const onError = vi.fn()
    function Harness({ initialMod }: { initialMod?: { name: string; bytes: Uint8Array } }) {
      const simulator = useSimulatorEngine({ initialMod, persistence: 'session', onError })
      return (
        <>
          <canvas ref={simulator.viewportRef} />
          <canvas ref={simulator.screenRef} />
          {simulator.operation.status === 'error' && <p role="alert">{simulator.operation.error.message}</p>}
        </>
      )
    }
    function view(initialMod?: Parameters<typeof Harness>[0]['initialMod']) {
      return (
        <I18nProvider>
          <Harness initialMod={initialMod} />
        </I18nProvider>
      )
    }

    const { rerender } = render(view())
    expect(screen.getByRole('alert')).toHaveTextContent(error.message)
    expect(onError).toHaveBeenCalledWith(error)

    rerender(view({ name: 'scene.xsa', bytes: new Uint8Array([0, 0, 0, 8, 0x58, 0x53, 0x5f, 0x41]) }))
    await vi.waitFor(() => expect(engine.start).toHaveBeenCalledOnce())
  })

  it('updates the cursor on the existing Studio engine and starts the replacement archive without a scrub frame', async () => {
    type Options = NonNullable<Parameters<typeof useSimulatorEngine>[0]>
    const frame = { effect: null, effectStartedMs: 0 }

    function Harness(options: Options) {
      const simulator = useSimulatorEngine(options)
      return (
        <>
          <canvas ref={simulator.viewportRef} />
          <canvas ref={simulator.screenRef} />
        </>
      )
    }
    function view(options: Options) {
      return (
        <I18nProvider>
          <Harness {...options} />
        </I18nProvider>
      )
    }

    const { rerender } = render(view({ persistence: 'session', sceneStudio: { frame, positionMs: 2500 } }))
    expect(engine.construct).toHaveBeenCalledWith(expect.objectContaining({ sceneStudio: true }))
    expect(engine.setSceneStudioFrame).toHaveBeenLastCalledWith(frame, 2500)
    expect(engine.setSceneStudioFraming).toHaveBeenLastCalledWith(false)

    rerender(view({ persistence: 'session', sceneStudio: { frame, positionMs: 3200, neckMotion: true } }))
    expect(engine.setSceneStudioFrame).toHaveBeenLastCalledWith(frame, 3200)
    expect(engine.setSceneStudioFraming).toHaveBeenLastCalledWith(true)
    expect(engine.construct).toHaveBeenCalledOnce()
    expect(engine.dispose).not.toHaveBeenCalled()

    const archive = { name: 'scene.xsa', bytes: new Uint8Array([0, 0, 0, 8, 0x58, 0x53, 0x5f, 0x41]) }
    engine.setSceneStudioFrame.mockClear()
    rerender(
      view({
        persistence: 'session',
        initialMod: archive,
        sceneStudio: { frame: undefined, positionMs: 0, neckMotion: true },
      })
    )
    await vi.waitFor(() => expect(engine.start).toHaveBeenCalledTimes(2))
    expect(engine.dispose).toHaveBeenCalledOnce()
    expect(engine.setSceneStudioFrame).toHaveBeenCalledExactlyOnceWith(undefined, 0)
    expect(engine.setSceneStudioFraming).toHaveBeenLastCalledWith(true)

    rerender(view({ persistence: 'session', initialMod: archive, sceneStudio: { frame: undefined, positionMs: 0 } }))
    expect(engine.setSceneStudioFraming).toHaveBeenLastCalledWith(false)
    expect(engine.construct).toHaveBeenCalledTimes(2)

    engine.setSceneStudioFraming.mockClear()
    rerender(view({ persistence: 'persistent', sceneStudio: { frame, positionMs: 3200 } }))
    expect(engine.construct).toHaveBeenLastCalledWith(expect.objectContaining({ sceneStudio: false }))
    expect(engine.setSceneStudioFrame).toHaveBeenCalledOnce()
    expect(engine.setSceneStudioFraming).not.toHaveBeenCalled()
  })
})
